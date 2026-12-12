// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_JNI_AUDIO_DECODER_H
#define CHIAKI_JNI_AUDIO_DECODER_H

#include <jni.h>

#include <chiaki/thread.h>
#include <chiaki/log.h>
#include <chiaki/audioreceiver.h>

typedef void (*AndroidChiakiAudioDecoderSettingsCallback)(uint32_t channels, uint32_t rate, void *user);
typedef void (*AndroidChiakiAudioDecoderFrameCallback)(int16_t *buf, size_t samples_count, void *user);

// Cola red -> decoder de audio. Los frames Opus de la PS4 son de 10 ms:
// 16 entradas = 160 ms de margen, de sobra para absorber un tirón del codec.
#define AUDIO_QUEUE_DEPTH 16

typedef struct android_chiaki_audio_pending_frame_t
{
	uint8_t *data;
	size_t size;
} AndroidChiakiAudioPendingFrame;

typedef struct android_chiaki_audio_decoder_t
{
	ChiakiLog *log;
	ChiakiAudioHeader audio_header;

	ChiakiMutex codec_mutex;
	struct AMediaCodec *codec;
	uint64_t timestamp_cur;
	ChiakiThread output_thread;

	// El frame_cb de audio lo llama la lib desde el hilo de recepción
	// (takion), el mismo que lee el vídeo y manda los ACK. Si ahí se espera al
	// codec (hasta 10 ms por frame), se retrasa todo el stream. Igual que en
	// el vídeo, el callback solo copia a esta cola y el feed_thread alimenta
	// al codec.
	ChiakiMutex queue_mutex;
	ChiakiCond queue_cond;
	ChiakiThread feed_thread;
	AndroidChiakiAudioPendingFrame queue[AUDIO_QUEUE_DEPTH];
	int queue_head;
	int queue_count;
	bool queue_shutdown;
	uint64_t queue_dropped;

	AndroidChiakiAudioDecoderSettingsCallback settings_cb;
	AndroidChiakiAudioDecoderFrameCallback frame_cb;
	void *cb_user;
} AndroidChiakiAudioDecoder;

ChiakiErrorCode android_chiaki_audio_decoder_init(AndroidChiakiAudioDecoder *decoder, ChiakiLog *log);
void android_chiaki_audio_decoder_fini(AndroidChiakiAudioDecoder *decoder);
void android_chiaki_audio_decoder_get_sink(AndroidChiakiAudioDecoder *decoder, ChiakiAudioSink *sink);

static inline void android_chiaki_audio_decoder_set_cb(AndroidChiakiAudioDecoder *decoder, AndroidChiakiAudioDecoderSettingsCallback settings_cb, AndroidChiakiAudioDecoderFrameCallback frame_cb, void *user)
{
	decoder->settings_cb = settings_cb;
	decoder->frame_cb = frame_cb;
	decoder->cb_user = user;
}

#endif