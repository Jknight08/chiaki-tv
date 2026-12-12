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
// Cola de frames entre el hilo de red y el hilo que alimenta al codec.
// 8 frames ≈ 133 ms de margen: absorbe las ráfagas del receptor sin bloquear
// el hilo de red (que es quien manda los ACK a la consola).
#define FRAME_QUEUE_DEPTH 8

typedef struct android_chiaki_pending_frame_t
{
	uint8_t *data;
	size_t size;
	int32_t frames_lost;
	bool frame_recovered;
} AndroidChiakiPendingFrame;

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

	// --- Desacople red -> decoder ---
	// video_sample() corre en el hilo de recepción (takion). Si ahí se espera
	// a que el codec tenga un buffer de entrada, se retrasan los ACK, la PS4
	// mide un RTT enorme y congela el vídeo. Por eso video_sample solo copia
	// el frame a esta cola y vuelve; el feed_thread hace el trabajo sucio.
	ChiakiMutex queue_mutex;
	ChiakiCond queue_cond;
	ChiakiThread feed_thread;
	AndroidChiakiPendingFrame queue[FRAME_QUEUE_DEPTH];
	int queue_head;
	int queue_count;
	bool queue_shutdown;
	uint64_t metrics_frames_dropped;           // descartados por cola llena

	// Amlogic (T6D y similares): su decoder retiene frames y los suelta en
	// ráfagas si el PTS es el reloj real, lo que hace que SurfaceFlinger
	// descarte frames (caídas periódicas a ~50 fps). En esos SoC se usa un
	// PTS de tiempo de media (frame_seq * 16666 us) que nunca "caduca".
	bool synthetic_pts;
	uint64_t frame_seq;
	// SPS/PPS (cabecera del stream) tal como llegó por video_sample. Se
	// reinyecta en el codec cuando se recrea (Home / ajustes del TV): si no,
	// el decoder nuevo recibe P-frames sin referencias y la imagen queda negra
	// hasta que la consola manda un IDR por casualidad.
	uint8_t csd[512];
	size_t csd_size;
	// Pacing de salida (Amlogic): el decoder entrega frames en ráfagas y el
	// compositor descarta el sobrante. Se asigna a cada frame un vsync
	// distinto para que se presenten todos (60 fps estables).
	int64_t next_render_ns;
	// Ajustes del pacer (leídos de propiedades debug.* al iniciar, ver .c):
	//  pacer_lead_ns: con cuánto adelanto se programa un frame que llega tarde.
	//  pacer_max_ahead: cuántos vsyncs por delante puede acumular el pacer.
	int64_t pacer_lead_ns;
	int pacer_max_ahead;
	//  pacer_drain_frames: frames seguidos con un vsync de más antes de recortarlo (0 = nunca).
	int pacer_drain_frames;
	int pacer_ahead_streak;
	uint64_t metrics_pacer_resets;             // reajustes por superar pacer_max_ahead
	uint64_t metrics_pacer_drains;             // recortes de retraso acumulado

	// --- Instrumentación Fase 1 (paso 2, sin efecto en el pipeline real) ---
	ChiakiMutex metrics_mutex;
	// hora (monotonic us) en que se encoló cada timestamp_cur, indexado por
	// (timestamp % METRICS_INFLIGHT_WINDOW). Escrito en video_sample (bajo
	// codec_mutex), leído en el output thread para calcular latencia real
	// input->output del decoder.
	uint64_t enqueue_time_us[METRICS_INFLIGHT_WINDOW];
	uint64_t metrics_window_start_us;
	uint64_t metrics_frames_submitted;         // frames entregados por el receiver a este decoder
	uint64_t metrics_frames_decoded;
	uint64_t metrics_outputs_total;            // buffers de salida >=0 devueltos por el codec
	uint64_t metrics_outputs_no_render;        // salidas con info.size==0 (no se presentan)
	uint64_t metrics_input_failures;           // veces que dequeueInputBuffer fallo/timeout
	uint64_t metrics_decode_latency_sum_us;
	uint64_t metrics_decode_latency_max_us;
	uint64_t metrics_network_frames_lost;      // suma de frames_lost recibido en el callback de red
	uint64_t metrics_network_frames_recovered; // cuenta de veces que frame_recovered==true
	uint64_t metrics_output_format_changes;    // AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED visto
	// Cadencia real de las salidas del codec: distingue "frames espaciados"
	// de "rachorras" (varios buffers <8 ms) seguidas de parones (>25 ms).
	uint64_t last_out_us;
	uint64_t metrics_out_burst;                // salidas a <8 ms de la anterior
	uint64_t metrics_out_stall;                // salidas a >25 ms de la anterior
} AndroidChiakiVideoDecoder;

ChiakiErrorCode android_chiaki_video_decoder_init(AndroidChiakiVideoDecoder *decoder, ChiakiLog *log, int32_t target_width, int32_t target_height, ChiakiCodec codec);
void android_chiaki_video_decoder_fini(AndroidChiakiVideoDecoder *decoder);
/**
 * @return true si el codec se ha creado ahora (la superficie se acaba de
 * recuperar). El llamador lo usa para pedir un IDR a la consola.
 */
bool android_chiaki_video_decoder_set_surface(AndroidChiakiVideoDecoder *decoder, JNIEnv *env, jobject surface);
bool android_chiaki_video_decoder_video_sample(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user);

#endif