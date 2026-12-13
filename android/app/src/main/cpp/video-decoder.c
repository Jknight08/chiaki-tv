// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "video-decoder.h"

#include <jni.h>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <android/native_window_jni.h>

#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/system_properties.h>

#include <chiaki/time.h>

#define INPUT_BUFFER_TIMEOUT_MS 10

static void *android_chiaki_video_decoder_output_thread_func(void *user);
static void *android_chiaki_video_decoder_feed_thread_func(void *user);
static bool android_chiaki_video_decoder_feed_frame(AndroidChiakiVideoDecoder *decoder, uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered);

ChiakiErrorCode android_chiaki_video_decoder_init(AndroidChiakiVideoDecoder *decoder, ChiakiLog *log, int32_t target_width, int32_t target_height, ChiakiCodec codec)
{
	decoder->log = log;
	decoder->codec = NULL;
	decoder->timestamp_cur = 0;
	decoder->target_width = target_width;
	decoder->target_height = target_height;
	decoder->target_codec = codec;
	decoder->shutdown_output = false;

	// Detectar SoC. En Amlogic el decoder descarta frames cuando el PTS
	// indica que llegan tarde (pipeline profundo ~1 s) y eso produce
	// microcortes periódicos. En MTK ocurre lo contrario: necesita el reloj
	// real. Se elige la estrategia según el hardware.
	{
		char hw[PROP_VALUE_MAX] = {0};
		char board[PROP_VALUE_MAX] = {0};
		__system_property_get("ro.hardware", hw);
		__system_property_get("ro.board.platform", board);
		decoder->synthetic_pts = strstr(hw, "amlogic") != NULL
			|| strstr(board, "amlogic") != NULL
			|| strstr(board, "t6d") != NULL;
		decoder->frame_seq = 0;
		decoder->next_render_ns = 0;

		// Pacer Amlogic, ajustable sin recompilar (adb shell setprop ...):
		//   debug.chiaki.pacer_lead_us   adelanto de un frame que llega tarde
		//   debug.chiaki.pacer_max_ahead vsyncs que puede acumular (antes 3)
		//   debug.chiaki.pacer_drain_frames frames seguidos con un vsync de
		//                                retraso de más antes de recortarlo
		//                                (0 = no recortar nunca)
		//
		// Por defecto: 16666 us (1 vsync entero), 3 y 0.
		// Medido en el T6D (2026-12-12, 6 rondas de 2 s cada una):
		//   lead 8333  -> 36-47 fps, out_burst 30-90: el frame llega tarde
		//                 al vsync del compositor, no se libera el buffer y
		//                 el codec entra en rafagas.
		//   lead 12500 -> 58-59.5 fps con algun 50 ms; 16666 es mas estable.
		//   lead 16666 -> 59.94 fps, 0/126 perdidos, out_burst 1-2, en las 6.
		//   drain 60   -> alguna ronda de 58.5 fps; con 0, 59.94 constante.
		// El margen de un vsync entero es obligatorio: no bajarlo sin medir.
		char prop[PROP_VALUE_MAX] = {0};
		decoder->pacer_lead_ns = 16666666LL;
		if(__system_property_get("debug.chiaki.pacer_lead_us", prop) > 0)
		{
			long v = strtol(prop, NULL, 10);
			if(v >= 1000 && v <= 50000)
				decoder->pacer_lead_ns = (int64_t)v * 1000LL;
		}
		decoder->pacer_max_ahead = 3;
		memset(prop, 0, sizeof(prop));
		if(__system_property_get("debug.chiaki.pacer_max_ahead", prop) > 0)
		{
			long v = strtol(prop, NULL, 10);
			if(v >= 1 && v <= 6)
				decoder->pacer_max_ahead = (int)v;
		}
		decoder->pacer_drain_frames = 0;
		memset(prop, 0, sizeof(prop));
		if(__system_property_get("debug.chiaki.pacer_drain_frames", prop) > 0)
		{
			long v = strtol(prop, NULL, 10);
			if(v >= 0 && v <= 600)
				decoder->pacer_drain_frames = (int)v;
		}
		decoder->pacer_ahead_streak = 0;
		decoder->metrics_pacer_resets = 0;
		decoder->metrics_pacer_drains = 0;
		if(decoder->synthetic_pts)
			CHIAKI_LOGI(log, "Amlogic pacer: lead %lld us, max ahead %d vsync, drain after %d frames",
				(long long)(decoder->pacer_lead_ns / 1000), decoder->pacer_max_ahead, decoder->pacer_drain_frames);
		CHIAKI_LOGI(log, "Video decoder SoC: hw=%s board=%s synthetic_pts=%d",
			hw, board, decoder->synthetic_pts ? 1 : 0);
	}

	memset(decoder->enqueue_time_us, 0, sizeof(decoder->enqueue_time_us));
	decoder->metrics_window_start_us = chiaki_time_now_monotonic_us();
	decoder->metrics_frames_submitted = 0;
	decoder->metrics_frames_decoded = 0;
	decoder->metrics_outputs_total = 0;
	decoder->metrics_outputs_no_render = 0;
	decoder->metrics_input_failures = 0;
	decoder->metrics_decode_latency_sum_us = 0;
	decoder->metrics_decode_latency_max_us = 0;
	decoder->metrics_network_frames_lost = 0;
	decoder->metrics_network_frames_recovered = 0;
	decoder->metrics_output_format_changes = 0;
	decoder->last_out_us = 0;
	decoder->metrics_out_burst = 0;
	decoder->metrics_out_stall = 0;
	decoder->csd_size = 0;
	ChiakiErrorCode metrics_err = chiaki_mutex_init(&decoder->metrics_mutex, false);
	if(metrics_err != CHIAKI_ERR_SUCCESS)
		return metrics_err;

	// El mutex del codec es recursivo porque set_surface(NULL) lo toma y a su
	// vez llama a kill_decoder(), que lo vuelve a tomar.
	ChiakiErrorCode codec_err = chiaki_mutex_init(&decoder->codec_mutex, true);
	if(codec_err != CHIAKI_ERR_SUCCESS)
		return codec_err;

	// Cola red -> decoder.
	decoder->queue_head = 0;
	decoder->queue_count = 0;
	decoder->queue_shutdown = false;
	decoder->metrics_frames_dropped = 0;
	memset(decoder->queue, 0, sizeof(decoder->queue));
	ChiakiErrorCode queue_err = chiaki_mutex_init(&decoder->queue_mutex, false);
	if(queue_err != CHIAKI_ERR_SUCCESS)
		return queue_err;
	queue_err = chiaki_cond_init(&decoder->queue_cond);
	if(queue_err != CHIAKI_ERR_SUCCESS)
		return queue_err;
	queue_err = chiaki_thread_create(&decoder->feed_thread, android_chiaki_video_decoder_feed_thread_func, decoder);
	if(queue_err != CHIAKI_ERR_SUCCESS)
	{
		CHIAKI_LOGE(log, "Failed to create feed thread for video decoder");
		return queue_err;
	}
	chiaki_thread_set_name(&decoder->feed_thread, "ChiakiVideoFeed");

	return CHIAKI_ERR_SUCCESS;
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
	}
	else
	{
		CHIAKI_LOGE(decoder->log, "Failed to get input buffer for shutting down Video Decoder!");
		AMediaCodec_stop(decoder->codec);
	}

	// El output thread toma codec_mutex en su rama de status < 0, asi que
	// hacer join con el mutex tomado bloquea a los dos hilos. Se suelta
	// antes del join y se vuelve a tomar para destruir el codec (en ambas
	// ramas, no solo en la de EOS).
	chiaki_mutex_unlock(&decoder->codec_mutex);
	chiaki_thread_join(&decoder->output_thread, NULL);
	chiaki_mutex_lock(&decoder->codec_mutex);

	// Aqui ya no hay ningun hilo tocando el codec.
	AMediaCodec_delete(decoder->codec);
	decoder->codec = NULL;
	decoder->shutdown_output = false;
	// Al recrear el codec, el primer gap no debe contar como paron.
	decoder->last_out_us = 0;
	// La ANativeWindow se adquiria en set_surface y no se liberaba nunca:
	// se fugaba una referencia en cada ciclo de superficie (Home / ajustes).
	if(decoder->window)
	{
		ANativeWindow_release(decoder->window);
		decoder->window = NULL;
	}
	chiaki_mutex_unlock(&decoder->codec_mutex);
}

void android_chiaki_video_decoder_fini(AndroidChiakiVideoDecoder *decoder)
{
	// Parar primero el hilo que alimenta al codec: si no, podría estar dentro
	// de AMediaCodec_* mientras se destruye.
	chiaki_mutex_lock(&decoder->queue_mutex);
	decoder->queue_shutdown = true;
	chiaki_cond_signal(&decoder->queue_cond);
	chiaki_mutex_unlock(&decoder->queue_mutex);
	chiaki_thread_join(&decoder->feed_thread, NULL);

	chiaki_mutex_lock(&decoder->queue_mutex);
	for(int i=0; i<FRAME_QUEUE_DEPTH; i++)
	{
		free(decoder->queue[i].data);
		decoder->queue[i].data = NULL;
	}
	decoder->queue_count = 0;
	chiaki_mutex_unlock(&decoder->queue_mutex);
	chiaki_cond_fini(&decoder->queue_cond);
	chiaki_mutex_fini(&decoder->queue_mutex);

	if(decoder->codec)
		kill_decoder(decoder);
	chiaki_mutex_fini(&decoder->codec_mutex);
	chiaki_mutex_fini(&decoder->metrics_mutex);
}

bool android_chiaki_video_decoder_set_surface(AndroidChiakiVideoDecoder *decoder, JNIEnv *env, jobject surface)
{
	bool created = false;

	chiaki_mutex_lock(&decoder->codec_mutex);

	if(!surface)
	{
		if(decoder->codec)
		{
			// kill_decoder() suelta codec_mutex antes de hacer join del output
			// thread (ese hilo toma el mismo mutex). Si mantenemos aqui la
			// referencia, el join se bloquea contra nosotros: deadlock al
			// perder la superficie (Home / ajustes del TV).
			chiaki_mutex_unlock(&decoder->codec_mutex);
			kill_decoder(decoder);
			CHIAKI_LOGI(decoder->log, "Decoder shut down after surface was removed");
			return false;
		}
		goto beach;
	}

	if(decoder->codec)
	{
#if __ANDROID_API__ >= 23
		CHIAKI_LOGI(decoder->log, "Video decoder already initialized, swapping surface");
		ANativeWindow *new_window = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
		AMediaCodec_setOutputSurface(decoder->codec, new_window);
		if(decoder->window)
			ANativeWindow_release(decoder->window);
		decoder->window = new_window;
#else
		CHIAKI_LOGE(decoder->log, "Video Decoder already initialized");
#endif
		goto beach;
	}

	decoder->window = ANativeWindow_fromSurface(env, surface);

	// Amlogic: el codec asigna buffers de 1920x1088 aunque el stream sea 720p
	// (2.3x más ancho de banda en la GPU/compositor). Fijar la geometría de la
	// ventana al tamaño real evita ese desperdicio.
	if(decoder->synthetic_pts && decoder->window)
		ANativeWindow_setBuffersGeometry(decoder->window, decoder->target_width, decoder->target_height, 0);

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
	// TV (MT5867): sin estas pistas el codec MTK asume un ritmo bajo (~30 fps) y
	// descarta frames internamente para "ir en tiempo real". Declarar 60 fps de
	// operación le dice que debe producir todos los frames que recibe.
	// En Amlogic se dejan FUERA: su codec ya deduce el ritmo del stream y con
	// "operating-rate" aplica su propio temporizador, que descarta frames.
	if(!decoder->synthetic_pts)
	{
		AMediaFormat_setInt32(format, "frame-rate", 60);
		AMediaFormat_setInt32(format, "operating-rate", 60);
	}
	else
	{
		// C5 (opt-in): acotar el tamaño de buffer al real. El codec de Amlogic
		// reserva 1920x1088 aunque el stream sea 720p. Va detrás de una
		// propiedad para poder probarlo en el TV sin recompilar y sin riesgo
		// por defecto:
		//   adb shell setprop debug.chiaki.maxgeometry 1
		// (desactivar con 0). Verificar que siguen saliendo frames.
		char geo[PROP_VALUE_MAX] = {0};
		__system_property_get("debug.chiaki.maxgeometry", geo);
		if(geo[0] == '1')
		{
			AMediaFormat_setInt32(format, "max-width", decoder->target_width);
			AMediaFormat_setInt32(format, "max-height", decoder->target_height);
			CHIAKI_LOGI(decoder->log, "max-width/height %dx%d requested (debug.chiaki.maxgeometry=1)",
				(int)decoder->target_width, (int)decoder->target_height);
		}
	}
	// TV (MT5867): reservar un buffer de entrada grande. A 30 Mbps un I-frame
	// puede pasar de 200 KB; si no cabe, el frame se parte en varios buffers con
	// el MISMO PTS (memcpy + esperas extra) y eso provoca huecos de 33 ms.
	AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 2 * 1024 * 1024);
	// NOTA TV (MT5867): "low-latency", "priority"=realtime y operating-rate alto
	// EMPEORAN el frame pacing en este SoC (medido: 59 fps -> 50 fps en Tekken 7).
	// El decoder MTK ignora el hint de low-latency y al marcar el codec como
	// "tiempo real" retrasa/descarta frames. Se dejan FUERA. Con PTS monotónico
	// + frame-rate=60 ya se consiguen 300/300 frames decodificados.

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

	// C6: al recrear el codec tras perder la superficie, reinyectar la
	// cabecera SPS/PPS guardada. En la primera conexion csd_size es 0 (la
	// cabecera llega despues por el camino normal de video_sample).
	{
		uint8_t csd_local[512];
		size_t csd_len;
		chiaki_mutex_lock(&decoder->queue_mutex);
		csd_len = decoder->csd_size;
		if(csd_len)
			memcpy(csd_local, decoder->csd, csd_len);
		chiaki_mutex_unlock(&decoder->queue_mutex);

		if(csd_len)
		{
			ssize_t csd_index = AMediaCodec_dequeueInputBuffer(decoder->codec, 10000);
			if(csd_index >= 0)
			{
				size_t csd_buf_size = 0;
				uint8_t *csd_buf = AMediaCodec_getInputBuffer(decoder->codec, (size_t)csd_index, &csd_buf_size);
				if(csd_buf && csd_buf_size >= csd_len)
				{
					memcpy(csd_buf, csd_local, csd_len);
					uint64_t csd_pts = decoder->synthetic_pts
						? decoder->frame_seq++ * 16666ULL
						: chiaki_time_now_monotonic_us();
					AMediaCodec_queueInputBuffer(decoder->codec, (size_t)csd_index, 0, csd_len, csd_pts, 0);
					CHIAKI_LOGI(decoder->log, "Re-injected video header (%zu B) into recreated decoder", csd_len);
				}
			}
		}
	}
	created = true;

	goto beach;

error_codec:
	AMediaCodec_delete(decoder->codec);
	decoder->codec = NULL;

error_surface:
	ANativeWindow_release(decoder->window);
	decoder->window = NULL;

beach:
	chiaki_mutex_unlock(&decoder->codec_mutex);
	return created;
}

bool android_chiaki_video_decoder_video_sample(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user)
{
	AndroidChiakiVideoDecoder *decoder = user;
	if(!decoder)
		return false;

	chiaki_mutex_lock(&decoder->metrics_mutex);
	decoder->metrics_frames_submitted++;
	chiaki_mutex_unlock(&decoder->metrics_mutex);

	// Este callback corre en el hilo de recepción (takion): aquí NO se puede
	// esperar al codec. Solo se copia el frame a la cola y se vuelve, para que
	// los ACK salgan a tiempo y la consola no nos vea como congestionados
	// (con el bloqueo anterior la PS4 llegaba a reportar rtt≈900 ms y congelaba
	// la imagen en escenas complejas).
	if(buf_size == 0)
		return true;

	// C6: guardar SPS/PPS. La lib entrega la cabecera del stream como un frame
	// normal (videoreceiver.c:152-153) al conectar y al cambiar de perfil. Se
	// reinyecta en el codec si la superficie se pierde y se recrea.
	if(buf_size >= 5 && buf_size <= sizeof(decoder->csd)
		&& buf[0] == 0 && buf[1] == 0 && buf[2] == 0 && buf[3] == 1
		&& (buf[4] & 0x1f) == 7)
	{
		chiaki_mutex_lock(&decoder->queue_mutex);
		memcpy(decoder->csd, buf, buf_size);
		decoder->csd_size = buf_size;
		chiaki_mutex_unlock(&decoder->queue_mutex);
		CHIAKI_LOGI(decoder->log, "Stored video header (SPS/PPS) %zu B", buf_size);
	}

	uint8_t *copy = malloc(buf_size);
	if(!copy)
	{
		chiaki_mutex_lock(&decoder->queue_mutex);
		decoder->metrics_frames_dropped++;
		chiaki_mutex_unlock(&decoder->queue_mutex);
		return false;
	}
	memcpy(copy, buf, buf_size);

	bool dropped = false;
	chiaki_mutex_lock(&decoder->queue_mutex);
	if(decoder->queue_count == FRAME_QUEUE_DEPTH)
	{
		// Cola llena: se descarta el frame más antiguo. Se avisa al llamador
		// (return false) para que pida un IDR y no queden artefactos.
		int old_idx = decoder->queue_head;
		free(decoder->queue[old_idx].data);
		decoder->queue[old_idx].data = NULL;
		decoder->queue_head = (decoder->queue_head + 1) % FRAME_QUEUE_DEPTH;
		decoder->queue_count--;
		decoder->metrics_frames_dropped++;
		dropped = true;
	}
	int idx = (decoder->queue_head + decoder->queue_count) % FRAME_QUEUE_DEPTH;
	decoder->queue[idx].data = copy;
	decoder->queue[idx].size = buf_size;
	decoder->queue[idx].frames_lost = frames_lost;
	decoder->queue[idx].frame_recovered = frame_recovered;
	decoder->queue_count++;
	chiaki_cond_signal(&decoder->queue_cond);
	chiaki_mutex_unlock(&decoder->queue_mutex);

	return !dropped;
}

static void *android_chiaki_video_decoder_feed_thread_func(void *user)
{
	AndroidChiakiVideoDecoder *decoder = user;

	// Aquí sí conviene prioridad: es el hilo que mantiene al codec alimentado.
	// Sin root puede fallar: se registra para saberlo en vez de suponerlo.
	if(setpriority(PRIO_PROCESS, gettid(), -8) != 0)
		CHIAKI_LOGW(decoder->log, "Video feed thread: setpriority(-8) failed");

	while(1)
	{
		chiaki_mutex_lock(&decoder->queue_mutex);
		while(decoder->queue_count == 0 && !decoder->queue_shutdown)
			chiaki_cond_wait(&decoder->queue_cond, &decoder->queue_mutex);
		if(decoder->queue_count == 0 && decoder->queue_shutdown)
		{
			chiaki_mutex_unlock(&decoder->queue_mutex);
			break;
		}
		AndroidChiakiPendingFrame frame = decoder->queue[decoder->queue_head];
		decoder->queue[decoder->queue_head].data = NULL;
		decoder->queue_head = (decoder->queue_head + 1) % FRAME_QUEUE_DEPTH;
		decoder->queue_count--;
		chiaki_mutex_unlock(&decoder->queue_mutex);

		android_chiaki_video_decoder_feed_frame(decoder, frame.data, frame.size, frame.frames_lost, frame.frame_recovered);
		free(frame.data);
	}
	return NULL;
}

static bool android_chiaki_video_decoder_feed_frame(AndroidChiakiVideoDecoder *decoder, uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered)
{
	bool r = true;
	chiaki_mutex_lock(&decoder->codec_mutex);

	if(!decoder->codec)
	{
		// TV: al pausar la actividad (ajustes del televisor) la superficie
		// desaparece y el decoder se libera, pero la sesión sigue viva a
		// propósito. Sin límite esto escribiría ~60 errores/segundo en logcat.
		static uint64_t last_surface_gone_log_us = 0;
		uint64_t now_us = chiaki_time_now_monotonic_us();
		if(now_us - last_surface_gone_log_us >= 2000000)
		{
			last_surface_gone_log_us = now_us;
			CHIAKI_LOGI(decoder->log, "Video data received while surface is gone (session kept alive)");
		}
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

	// PTS: en MTK debe ser el reloj monotónico real (con +1 µs descartaba la
	// mitad de los frames). En Amlogic, en cambio, el reloj real hace que el
	// decoder retenga frames y los suelte en ráfagas, perdiendo ~10 fps en
	// SurfaceFlinger; ahí se usa tiempo de media (secuencia * 16666 µs).
	uint64_t frame_pts;
	if(decoder->synthetic_pts)
		frame_pts = decoder->frame_seq * 16666ULL;
	else
		frame_pts = chiaki_time_now_monotonic_us();
	decoder->timestamp_cur = frame_pts;
	uint64_t metrics_slot = decoder->synthetic_pts ? decoder->frame_seq : frame_pts;
	decoder->frame_seq++;

	while(buf_size > 0)
	{
		ssize_t codec_buf_index = AMediaCodec_dequeueInputBuffer(decoder->codec, INPUT_BUFFER_TIMEOUT_MS * 1000);
		if(codec_buf_index < 0)
		{
			chiaki_mutex_lock(&decoder->metrics_mutex);
			decoder->metrics_input_failures++;
			chiaki_mutex_unlock(&decoder->metrics_mutex);
			CHIAKI_LOGE(decoder->log, "Failed to get input buffer");
			r = false;
			goto beach;
		}

		size_t codec_buf_size;
		uint8_t *codec_buf = AMediaCodec_getInputBuffer(decoder->codec, (size_t)codec_buf_index, &codec_buf_size);
		size_t codec_sample_size = buf_size;
		if(codec_sample_size > codec_buf_size)
		{
			// Diagnóstico TV: si esto aparece, el codec parte el frame y le asigna
			// el mismo PTS a cada trozo, lo que descoloca el frame pacing.
			static int split_logs = 0;
			if(split_logs < 5)
			{
				CHIAKI_LOGI(decoder->log, "Sample split: frame %zu B > input buffer %zu B", buf_size, codec_buf_size);
				split_logs++;
			}
			codec_sample_size = codec_buf_size;
		}
		memcpy(codec_buf, buf, codec_sample_size);
		uint64_t pts = frame_pts;
		decoder->enqueue_time_us[metrics_slot % METRICS_INFLIGHT_WINDOW] = chiaki_time_now_monotonic_us();
		media_status_t r = AMediaCodec_queueInputBuffer(decoder->codec, (size_t)codec_buf_index, 0, codec_sample_size, frame_pts, 0);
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

	// Subir la prioridad de este hilo (solo este tid). Sin permiso falla:
	// se registra en vez de fallar en silencio.
	if(setpriority(PRIO_PROCESS, gettid(), -10) != 0)
		CHIAKI_LOGW(decoder->log, "Video output thread: setpriority(-10) failed");

	while(1)
	{
		AMediaCodecBufferInfo info;
		ssize_t status = AMediaCodec_dequeueOutputBuffer(decoder->codec, &info, -1);
		if(status >= 0)
		{
			uint64_t now_us = chiaki_time_now_monotonic_us();

			// C4: medir el espaciado real entre salidas del codec. Si out_burst
			// ~= fps, el decoder entrega en rafagas y el compositor descarta el
			// sobrante (hipotesis 1 del diagnostico). Si out_stall es alto, el
			// codec se queda sin trabajo o la red llega a tirones.
			if(decoder->last_out_us != 0)
			{
				uint64_t gap_us = now_us - decoder->last_out_us;
				if(gap_us < 8000)
					decoder->metrics_out_burst++;
				else if(gap_us > 25000)
					decoder->metrics_out_stall++;
			}
			decoder->last_out_us = now_us;

			uint64_t pts = (uint64_t)info.presentationTimeUs;
			uint64_t metrics_slot = decoder->synthetic_pts ? (pts / 16666ULL) : pts;

			if(info.size != 0 && decoder->synthetic_pts)
			{
				// Amlogic: el decoder entrega en ráfagas y el compositor
				// descarta 1 de cada 3 frames. Se asigna a cada frame su
				// propio vsync para que se presenten todos.
				//
				// Latencia:
				//  - un frame que llega tarde se programa a now + pacer_lead
				//    (medio vsync por defecto; antes un vsync entero siempre);
				//  - tras una ráfaga los frames se apilan por delante y, como
				//    luego siguen llegando a 60 fps, ese retraso extra no se
				//    recuperaba nunca (hasta ~50 ms). Si dura pacer_drain_frames
				//    seguidos, se recorta una vez: cuesta un frame justo después
				//    de un corte de red, a cambio de no arrastrar el retraso.
				const int64_t vsync_ns = 16666666LL;
				int64_t now_ns = (int64_t)now_us * 1000LL;
				if(decoder->next_render_ns < now_ns)
					decoder->next_render_ns = now_ns + decoder->pacer_lead_ns;
				if(decoder->next_render_ns > now_ns + (int64_t)decoder->pacer_max_ahead * vsync_ns)
				{
					decoder->next_render_ns = now_ns + decoder->pacer_lead_ns;
					decoder->pacer_ahead_streak = 0;
					decoder->metrics_pacer_resets++;
				}
				else if(decoder->pacer_drain_frames > 0)
				{
					// "Un vsync de más" = más allá de lo que da el adelanto normal.
					int64_t ahead_ns = decoder->next_render_ns - now_ns;
					if(ahead_ns > decoder->pacer_lead_ns + vsync_ns + 2000000LL)
					{
						if(++decoder->pacer_ahead_streak >= decoder->pacer_drain_frames)
						{
							decoder->next_render_ns -= vsync_ns;
							decoder->pacer_ahead_streak = 0;
							decoder->metrics_pacer_drains++;
						}
					}
					else
						decoder->pacer_ahead_streak = 0;
				}
				AMediaCodec_releaseOutputBufferAtTime(decoder->codec, (size_t)status, decoder->next_render_ns);
				decoder->next_render_ns += vsync_ns;
			}
			else
				AMediaCodec_releaseOutputBuffer(decoder->codec, (size_t)status, info.size != 0);
			if(info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)
			{
				CHIAKI_LOGI(decoder->log, "AMediaCodec reported EOS");
				break;
			}

			chiaki_mutex_lock(&decoder->metrics_mutex);
			decoder->metrics_outputs_total++;
			if(info.size == 0)
				decoder->metrics_outputs_no_render++;
			uint64_t enqueue_us = decoder->enqueue_time_us[metrics_slot % METRICS_INFLIGHT_WINDOW];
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
				uint64_t submitted = decoder->metrics_frames_submitted;
				uint64_t outputs = decoder->metrics_outputs_total;
				uint64_t no_render = decoder->metrics_outputs_no_render;
				uint64_t input_fail = decoder->metrics_input_failures;
				uint64_t avg_us = frames ? decoder->metrics_decode_latency_sum_us / frames : 0;
				chiaki_mutex_lock(&decoder->queue_mutex);
				uint64_t queue_dropped = decoder->metrics_frames_dropped;
				int queue_depth = decoder->queue_count;
				decoder->metrics_frames_dropped = 0;
				chiaki_mutex_unlock(&decoder->queue_mutex);
				CHIAKI_LOGI(decoder->log,
					"ChiakiMetrics video submitted_frames=%llu outputs_total=%llu decoded_frames=%llu no_render=%llu input_fail=%llu decode_latency_avg_us=%llu decode_latency_max_us=%llu "
					"network_frames_lost=%llu network_frames_recovered=%llu output_format_changes=%llu queue_dropped=%llu queue_depth=%d out_burst=%llu out_stall=%llu pacer_resets=%llu pacer_drains=%llu",
					(unsigned long long)submitted,
					(unsigned long long)outputs,
					(unsigned long long)frames,
					(unsigned long long)no_render,
					(unsigned long long)input_fail,
					(unsigned long long)avg_us,
					(unsigned long long)decoder->metrics_decode_latency_max_us,
					(unsigned long long)decoder->metrics_network_frames_lost,
					(unsigned long long)decoder->metrics_network_frames_recovered,
					(unsigned long long)decoder->metrics_output_format_changes,
					(unsigned long long)queue_dropped,
					queue_depth,
					(unsigned long long)decoder->metrics_out_burst,
					(unsigned long long)decoder->metrics_out_stall,
					(unsigned long long)decoder->metrics_pacer_resets,
					(unsigned long long)decoder->metrics_pacer_drains);

				decoder->metrics_window_start_us = now_us;
				decoder->metrics_frames_submitted = 0;
				decoder->metrics_frames_decoded = 0;
				decoder->metrics_outputs_total = 0;
				decoder->metrics_outputs_no_render = 0;
				decoder->metrics_input_failures = 0;
				decoder->metrics_decode_latency_sum_us = 0;
				decoder->metrics_decode_latency_max_us = 0;
				decoder->metrics_network_frames_lost = 0;
				decoder->metrics_network_frames_recovered = 0;
				decoder->metrics_output_format_changes = 0;
				decoder->metrics_out_burst = 0;
				decoder->metrics_out_stall = 0;
				decoder->metrics_pacer_resets = 0;
				decoder->metrics_pacer_drains = 0;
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

				// Diagnóstico: qué resolución está entregando realmente la consola
				// (si el perfil adaptativo baja, aquí se ve en vez de adivinar).
				chiaki_mutex_lock(&decoder->codec_mutex);
				if(decoder->codec)
				{
					AMediaFormat *out_format = AMediaCodec_getOutputFormat(decoder->codec);
					if(out_format)
					{
						int32_t w = 0, h = 0, crop_l = 0, crop_t = 0, crop_r = 0, crop_b = 0;
						AMediaFormat_getInt32(out_format, AMEDIAFORMAT_KEY_WIDTH, &w);
						AMediaFormat_getInt32(out_format, AMEDIAFORMAT_KEY_HEIGHT, &h);
						AMediaFormat_getInt32(out_format, "crop-left", &crop_l);
						AMediaFormat_getInt32(out_format, "crop-top", &crop_t);
						AMediaFormat_getInt32(out_format, "crop-right", &crop_r);
						AMediaFormat_getInt32(out_format, "crop-bottom", &crop_b);
						CHIAKI_LOGI(decoder->log, "Decoder output format: %dx%d crop %d,%d-%d,%d",
							(int)w, (int)h, (int)crop_l, (int)crop_t, (int)crop_r, (int)crop_b);
						AMediaFormat_delete(out_format);
					}
				}
				chiaki_mutex_unlock(&decoder->codec_mutex);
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
