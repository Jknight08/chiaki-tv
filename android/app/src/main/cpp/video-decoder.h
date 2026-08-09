// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_JNI_VIDEO_DECODER_H
#define CHIAKI_JNI_VIDEO_DECODER_H

#include <jni.h>

#include <chiaki/thread.h>
#include <chiaki/log.h>

typedef struct AMediaCodec AMediaCodec;
typedef struct ANativeWindow ANativeWindow;

// Tamaño de la ventana circular de timestamps en vuelo. Alcanza y sobra: el
// codec típicamente tiene <16 input buffers, nunca vamos a tener más de
// METRICS_INFLIGHT_WINDOW frames encolados sin salir todavía.
#define METRICS_INFLIGHT_WINDOW 64
// Cada cuánto se vuelca el resumen ChiakiMetrics a logcat (no loguear por frame).
#define METRICS_LOG_INTERVAL_US (5 * 1000 * 1000)

typedef struct android_chiaki_video_decoder_t
{
	ChiakiLog *log;
	ChiakiMutex codec_mutex;
	AMediaCodec *codec;
	ANativeWindow *window;
	uint64_t timestamp_cur;
	ChiakiThread output_thread;
	bool shutdown_output;
	int32_t target_width;
	int32_t target_height;
	ChiakiCodec target_codec;

	// --- Instrumentación Fase 1 (paso 2, sin efecto en el pipeline real) ---
	ChiakiMutex metrics_mutex;
	// hora (monotonic us) en que se encoló cada timestamp_cur, indexado por
	// (timestamp % METRICS_INFLIGHT_WINDOW). Escrito en video_sample (bajo
	// codec_mutex), leído en el output thread para calcular latencia real
	// input->output del decoder.
	uint64_t enqueue_time_us[METRICS_INFLIGHT_WINDOW];
	uint64_t metrics_window_start_us;
	uint64_t metrics_frames_decoded;
	uint64_t metrics_decode_latency_sum_us;
	uint64_t metrics_decode_latency_max_us;
	uint64_t metrics_network_frames_lost;      // suma de frames_lost recibido en el callback de red
	uint64_t metrics_network_frames_recovered; // cuenta de veces que frame_recovered==true
	uint64_t metrics_output_format_changes;    // AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED visto
} AndroidChiakiVideoDecoder;

ChiakiErrorCode android_chiaki_video_decoder_init(AndroidChiakiVideoDecoder *decoder, ChiakiLog *log, int32_t target_width, int32_t target_height, ChiakiCodec codec);
void android_chiaki_video_decoder_fini(AndroidChiakiVideoDecoder *decoder);
void android_chiaki_video_decoder_set_surface(AndroidChiakiVideoDecoder *decoder, JNIEnv *env, jobject surface);
bool android_chiaki_video_decoder_video_sample(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user);

#endif