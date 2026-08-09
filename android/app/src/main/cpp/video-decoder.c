// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "video-decoder.h"

#include <jni.h>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <android/native_window_jni.h>

#include <string.h>
#include <unistd.h>
#include <sys/resource.h>

#include <chiaki/time.h>

#define INPUT_BUFFER_TIMEOUT_MS 10

static void *android_chiaki_video_decoder_output_thread_func(void *user);

ChiakiErrorCode android_chiaki_video_decoder_init(AndroidChiakiVideoDecoder *decoder, ChiakiLog *log, int32_t target_width, int32_t target_height, ChiakiCodec codec)
{
	decoder->log = log;
	decoder->codec = NULL;
	decoder->timestamp_cur = 0;
	decoder->target_width = target_width;
	decoder->target_height = target_height;
	decoder->target_codec = codec;
	decoder->shutdown_output = false;

	memset(decoder->enqueue_time_us, 0, sizeof(decoder->enqueue_time_us));
	decoder->metrics_window_start_us = chiaki_time_now_monotonic_us();
	decoder->metrics_frames_decoded = 0;
	decoder->metrics_decode_latency_sum_us = 0;
	decoder->metrics_decode_latency_max_us = 0;
	decoder->metrics_network_frames_lost = 0;
	decoder->metrics_network_frames_recovered = 0;
	decoder->metrics_output_format_changes = 0;
	ChiakiErrorCode metrics_err = chiaki_mutex_init(&decoder->metrics_mutex, false);
	if(metrics_err != CHIAKI_ERR_SUCCESS)
		return metrics_err;

	return chiaki_mutex_init(&decoder->codec_mutex, false);
}

static void kill_decoder(AndroidChiakiVideoDecoder *decoder)
{
	chiaki_mutex_lock(&decoder->codec_mutex);
	decoder->shutdown_output = true;
	ssize_t codec_buf_index = AMediaCodec_dequeueInputBuffer(decoder->codec, 1000);
	if(codec_buf_index >= 0)
	{
		CHIAKI_LOGI(decoder->log, "Video Decoder sending EOS buffer");
		AMediaCodec_queueInputBuffer(decoder->codec, (size_t)codec_buf_index, 0, 0, decoder->timestamp_cur++, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
		AMediaCodec_stop(decoder->codec);
		chiaki_mutex_unlock(&decoder->codec_mutex);
		chiaki_thread_join(&decoder->output_thread, NULL);
	}
	else
	{
		CHIAKI_LOGE(decoder->log, "Failed to get input buffer for shutting down Video Decoder!");
		AMediaCodec_stop(decoder->codec);
		chiaki_mutex_unlock(&decoder->codec_mutex);
	}
	AMediaCodec_delete(decoder->codec);
	decoder->codec = NULL;
	decoder->shutdown_output = false;
}

void android_chiaki_video_decoder_fini(AndroidChiakiVideoDecoder *decoder)
{
	if(decoder->codec)
		kill_decoder(decoder);
	chiaki_mutex_fini(&decoder->codec_mutex);
	chiaki_mutex_fini(&decoder->metrics_mutex);
}

void android_chiaki_video_decoder_set_surface(AndroidChiakiVideoDecoder *decoder, JNIEnv *env, jobject surface)
{
	chiaki_mutex_lock(&decoder->codec_mutex);

	if(!surface)
	{
		if(decoder->codec)
		{
			kill_decoder(decoder);
			CHIAKI_LOGI(decoder->log, "Decoder shut down after surface was removed");
		}
		return;
	}

	if(decoder->codec)
	{
#if __ANDROID_API__ >= 23
		CHIAKI_LOGI(decoder->log, "Video decoder already initialized, swapping surface");
		ANativeWindow *new_window = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
		AMediaCodec_setOutputSurface(decoder->codec, new_window);
		ANativeWindow_release(decoder->window);
		decoder->window = new_window;
#else
		CHIAKI_LOGE(decoder->log, "Video Decoder already initialized");
#endif
		goto beach;
	}

	decoder->window = ANativeWindow_fromSurface(env, surface);

	const char *mime = chiaki_codec_is_h265(decoder->target_codec) ? "video/hevc" : "video/avc";
	CHIAKI_LOGI(decoder->log, "Initializing decoder with mime %s", mime);

	decoder->codec = AMediaCodec_createDecoderByType(mime);
	if(!decoder->codec)
	{
		CHIAKI_LOGE(decoder->log, "Failed to create AMediaCodec for mime type %s", mime);
		goto error_surface;
	}

	AMediaFormat *format = AMediaFormat_new();
	AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, decoder->target_width);
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, decoder->target_height);
	// Reduce internal decoder pipeline buffering/reordering on devices+codecs that support it
	// (Android 11 / API 30+). NOTE: AMEDIAFORMAT_KEY_LOW_LATENCY is an extern const char*
	// (weakly linked via __INTRODUCED_IN), not a preprocessor macro, so #ifdef can't gate it
	// at compile time. Using the literal key string directly is equivalent and always safe:
	// AMediaFormat/MediaCodec silently ignore keys they don't recognize on older API levels.
	AMediaFormat_setInt32(format, "low-latency", 1);

	media_status_t r = AMediaCodec_configure(decoder->codec, format, decoder->window, NULL, 0);
	if(r != AMEDIA_OK)
	{
		CHIAKI_LOGE(decoder->log, "AMediaCodec_configure() failed: %d", (int)r);
		AMediaFormat_delete(format);
		goto error_codec;
	}

	r = AMediaCodec_start(decoder->codec);
	AMediaFormat_delete(format);
	if(r != AMEDIA_OK)
	{
		CHIAKI_LOGE(decoder->log, "AMediaCodec_start() failed: %d", (int)r);
		goto error_codec;
	}

	ChiakiErrorCode err = chiaki_thread_create(&decoder->output_thread, android_chiaki_video_decoder_output_thread_func, decoder);
	if(err != CHIAKI_ERR_SUCCESS)
	{
		CHIAKI_LOGE(decoder->log, "Failed to create output thread for AMediaCodec");
		goto error_codec;
	}

	goto beach;

error_codec:
	AMediaCodec_delete(decoder->codec);
	decoder->codec = NULL;

error_surface:
	ANativeWindow_release(decoder->window);
	decoder->window = NULL;

beach:
	chiaki_mutex_unlock(&decoder->codec_mutex);
}

bool android_chiaki_video_decoder_video_sample(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user)
{
	bool r = true;
	AndroidChiakiVideoDecoder *decoder = user;
	if(!decoder)
		return false;
	chiaki_mutex_lock(&decoder->codec_mutex);

	if(!decoder->codec)
	{
		CHIAKI_LOGE(decoder->log, "Received video data, but decoder is not initialized!");
		goto beach;
	}

	if(frames_lost > 0 || frame_recovered)
	{
		chiaki_mutex_lock(&decoder->metrics_mutex);
		if(frames_lost > 0)
			decoder->metrics_network_frames_lost += (uint64_t)frames_lost;
		if(frame_recovered)
			decoder->metrics_network_frames_recovered++;
		chiaki_mutex_unlock(&decoder->metrics_mutex);
	}

	while(buf_size > 0)
	{
		ssize_t codec_buf_index = AMediaCodec_dequeueInputBuffer(decoder->codec, INPUT_BUFFER_TIMEOUT_MS * 1000);
		if(codec_buf_index < 0)
		{
			CHIAKI_LOGE(decoder->log, "Failed to get input buffer");
			r = false;
			goto beach;
		}

		size_t codec_buf_size;
		uint8_t *codec_buf = AMediaCodec_getInputBuffer(decoder->codec, (size_t)codec_buf_index, &codec_buf_size);
		size_t codec_sample_size = buf_size;
		if(codec_sample_size > codec_buf_size)
		{
			//CHIAKI_LOGD(decoder->log, "Sample is bigger than buffer, splitting");
			codec_sample_size = codec_buf_size;
		}
		memcpy(codec_buf, buf, codec_sample_size);
		uint64_t pts = decoder->timestamp_cur;
		decoder->enqueue_time_us[pts % METRICS_INFLIGHT_WINDOW] = chiaki_time_now_monotonic_us();
		media_status_t r = AMediaCodec_queueInputBuffer(decoder->codec, (size_t)codec_buf_index, 0, codec_sample_size, decoder->timestamp_cur++, 0); // timestamp just raised by 1 for maximum realtime
		if(r != AMEDIA_OK)
		{
			CHIAKI_LOGE(decoder->log, "AMediaCodec_queueInputBuffer() failed: %d", (int)r);
		}
		buf += codec_sample_size;
		buf_size -= codec_sample_size;

	}

beach:
	chiaki_mutex_unlock(&decoder->codec_mutex);
	return r;
}

static void *android_chiaki_video_decoder_output_thread_func(void *user)
{
	AndroidChiakiVideoDecoder *decoder = user;

	// Raise scheduling priority of this thread only (self, via tid). Best-effort: if the
	// process lacks permission to renice, this just fails silently and we keep default priority.
	setpriority(PRIO_PROCESS, gettid(), -10);

	while(1)
	{
		AMediaCodecBufferInfo info;
		ssize_t status = AMediaCodec_dequeueOutputBuffer(decoder->codec, &info, -1);
		if(status >= 0)
		{
			uint64_t now_us = chiaki_time_now_monotonic_us();
			uint64_t pts = (uint64_t)info.presentationTimeUs;

			AMediaCodec_releaseOutputBuffer(decoder->codec, (size_t)status, info.size != 0);
			if(info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)
			{
				CHIAKI_LOGI(decoder->log, "AMediaCodec reported EOS");
				break;
			}

			chiaki_mutex_lock(&decoder->metrics_mutex);
			uint64_t enqueue_us = decoder->enqueue_time_us[pts % METRICS_INFLIGHT_WINDOW];
			// enqueue_us==0 puede pasar en el primer frame o si el índice fue
			// pisado por otro frame en tránsito (ventana llena) — se descarta
			// esa muestra en vez de reportar una latencia inventada.
			if(enqueue_us != 0 && now_us >= enqueue_us)
			{
				uint64_t latency_us = now_us - enqueue_us;
				decoder->metrics_frames_decoded++;
				decoder->metrics_decode_latency_sum_us += latency_us;
				if(latency_us > decoder->metrics_decode_latency_max_us)
					decoder->metrics_decode_latency_max_us = latency_us;
			}

			if(now_us - decoder->metrics_window_start_us >= METRICS_LOG_INTERVAL_US)
			{
				uint64_t frames = decoder->metrics_frames_decoded;
				uint64_t avg_us = frames ? decoder->metrics_decode_latency_sum_us / frames : 0;
				CHIAKI_LOGI(decoder->log,
					"ChiakiMetrics video decoded_frames=%llu decode_latency_avg_us=%llu decode_latency_max_us=%llu "
					"network_frames_lost=%llu network_frames_recovered=%llu output_format_changes=%llu",
					(unsigned long long)frames,
					(unsigned long long)avg_us,
					(unsigned long long)decoder->metrics_decode_latency_max_us,
					(unsigned long long)decoder->metrics_network_frames_lost,
					(unsigned long long)decoder->metrics_network_frames_recovered,
					(unsigned long long)decoder->metrics_output_format_changes);

				decoder->metrics_window_start_us = now_us;
				decoder->metrics_frames_decoded = 0;
				decoder->metrics_decode_latency_sum_us = 0;
				decoder->metrics_decode_latency_max_us = 0;
				decoder->metrics_network_frames_lost = 0;
				decoder->metrics_network_frames_recovered = 0;
				decoder->metrics_output_format_changes = 0;
			}
			chiaki_mutex_unlock(&decoder->metrics_mutex);
		}
		else
		{
			if(status == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED)
			{
				chiaki_mutex_lock(&decoder->metrics_mutex);
				decoder->metrics_output_format_changes++;
				chiaki_mutex_unlock(&decoder->metrics_mutex);
			}
			chiaki_mutex_lock(&decoder->codec_mutex);
			bool shutdown = decoder->shutdown_output;
			chiaki_mutex_unlock(&decoder->codec_mutex);
			if(shutdown)
			{
				CHIAKI_LOGI(decoder->log, "Video Decoder Output Thread detected shutdown after reported error");
				break;
			}
		}
	}

	CHIAKI_LOGI(decoder->log, "Video Decoder Output Thread exiting");

	return NULL;
}