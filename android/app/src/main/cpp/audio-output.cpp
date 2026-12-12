// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "audio-output.h"

#include "circular-buf.hpp"

#include <chiaki/log.h>
#include <chiaki/thread.h>
#include <chiaki/time.h>

#include <oboe/Oboe.h>

#include <atomic>

// Cada cuánto se vuelca el resumen ChiakiMetrics de audio a logcat.
#define AUDIO_METRICS_LOG_INTERVAL_US (5 * 1000 * 1000)

#define BUFFER_CHUNK_SIZE 1024
// Reduced from 32 -> 16 chunks (32KB -> 16KB max headroom, ~170ms -> ~85ms worst case) to cut
// audio latency ceiling. If logcat shows "Audio Output Buffer Overflow!" on your device/network,
// raise this back up in steps of 4 until the warning disappears.
#define BUFFER_CHUNKS_COUNT 16

// Jitter buffer de audio. Antes la salida reproducía en cuanto había un solo
// chunk: el búfer vivía casi vacío, cualquier variación de la red lo vaciaba
// (underflow = microcorte audible) y tras la ráfaga se llenaba de golpe
// (overflow = audio tirado). Ahora:
//  - tras arrancar o tras vaciarse, se espera a tener AUDIO_PREBUFFER_MS antes
//    de volver a sonar (un único silencio corto en vez de muchos cortes);
//  - si el búfer pasa de AUDIO_MAX_LATENCY_MS se descarta lo más antiguo hasta
//    volver al objetivo, para que la latencia de audio no crezca tras una
//    ráfaga de red y el sonido no se desincronice de la imagen.
#define AUDIO_PREBUFFER_MS 20
#define AUDIO_MAX_LATENCY_MS 60

using AudioBuffer = CircularBuffer<BUFFER_CHUNKS_COUNT, BUFFER_CHUNK_SIZE>;

class AudioOutput;

class AudioOutputCallback: public oboe::AudioStreamCallback
{
private:
	AudioOutput *audio_output;

public:
	AudioOutputCallback(AudioOutput *audio_output) : audio_output(audio_output) {}
	oboe::DataCallbackResult onAudioReady(oboe::AudioStream *stream, void *audioData, int32_t numFrames) override;
	void onErrorBeforeClose(oboe::AudioStream *stream, oboe::Result error) override;
	void onErrorAfterClose(oboe::AudioStream *stream, oboe::Result error) override;
};

struct AudioOutput
{
	ChiakiLog *log;
	oboe::ManagedStream stream;
	AudioOutputCallback stream_callback;
	AudioBuffer buf;

	// Bytes en el búfer (push - pop). Lo escribe el hilo del decoder de audio
	// y el callback de Oboe: atómico.
	std::atomic<int64_t> buffered_bytes{0};
	size_t prebuffer_bytes = 0;
	size_t max_latency_bytes = 0;
	bool primed = false; // solo lo toca el callback de Oboe
	uint64_t metrics_rebuffer_count = 0;
	uint64_t metrics_trimmed_bytes = 0;

	// --- Instrumentación Fase 1 (paso 2, no altera el pipeline de audio) ---
	uint64_t metrics_window_start_us = 0;
	uint64_t metrics_underflow_count = 0; // veces que buf.Pop entregó menos de lo pedido
	uint64_t metrics_overflow_count = 0;  // veces que buf.Push no entró completo (frame descartado)
	int32_t metrics_last_xrun_count = 0;  // último valor leído de stream->getXRunCount()

	AudioOutput() : stream_callback(this) {}
};

extern "C" void *android_chiaki_audio_output_new(ChiakiLog *log)
{
	auto r = new AudioOutput();
	r->log = log;
	return r;
}

extern "C" void android_chiaki_audio_output_free(void *audio_output)
{
	if(!audio_output)
		return;
	auto ao = reinterpret_cast<AudioOutput *>(audio_output);
	ao->stream = nullptr;
	delete ao;
}

extern "C" void android_chiaki_audio_output_settings(uint32_t channels, uint32_t rate, void *audio_output)
{
	auto ao = reinterpret_cast<AudioOutput *>(audio_output);

	oboe::AudioStreamBuilder builder;
	builder.setPerformanceMode(oboe::PerformanceMode::LowLatency)
		->setSharingMode(oboe::SharingMode::Exclusive)
		->setFormat(oboe::AudioFormat::I16)
		->setChannelCount(channels)
		->setSampleRate(rate)
		->setCallback(&ao->stream_callback);

	auto result = builder.openManagedStream(ao->stream);
	if(result == oboe::Result::OK)
		CHIAKI_LOGI(ao->log, "Audio Output opened Oboe stream");
	else
		CHIAKI_LOGE(ao->log, "Audio Output failed to open Oboe stream: %s", oboe::convertToText(result));

	result = ao->stream->start();
	if(result == oboe::Result::OK)
		CHIAKI_LOGI(ao->log, "Audio Output started Oboe stream");
	else
		CHIAKI_LOGE(ao->log, "Audio Output failed to start Oboe stream: %s", oboe::convertToText(result));

	size_t bytes_per_ms = (size_t)rate * channels * sizeof(int16_t) / 1000;
	ao->prebuffer_bytes = bytes_per_ms * AUDIO_PREBUFFER_MS;
	ao->max_latency_bytes = bytes_per_ms * AUDIO_MAX_LATENCY_MS;
	// Nunca por encima de lo que cabe en el ring (16 KB): dejar dos chunks libres.
	size_t cap = (BUFFER_CHUNKS_COUNT - 2) * BUFFER_CHUNK_SIZE;
	if(ao->max_latency_bytes > cap)
		ao->max_latency_bytes = cap;
	if(ao->prebuffer_bytes > ao->max_latency_bytes / 2)
		ao->prebuffer_bytes = ao->max_latency_bytes / 2;
	CHIAKI_LOGI(ao->log, "Audio jitter buffer: prebuffer %zu B, max %zu B", ao->prebuffer_bytes, ao->max_latency_bytes);

	ao->metrics_window_start_us = chiaki_time_now_monotonic_us();
	ao->metrics_rebuffer_count = 0;
	ao->metrics_trimmed_bytes = 0;
	ao->metrics_underflow_count = 0;
	ao->metrics_overflow_count = 0;
	ao->metrics_last_xrun_count = 0;
}

extern "C" void android_chiaki_audio_output_frame(int16_t *buf, size_t samples_count, void *audio_output)
{
	auto ao = reinterpret_cast<AudioOutput *>(audio_output);

	size_t buf_size = samples_count * sizeof(int16_t);
	size_t pushed = ao->buf.Push(reinterpret_cast<uint8_t *>(buf), buf_size);
	ao->buffered_bytes.fetch_add((int64_t)pushed, std::memory_order_release);
	if(pushed < buf_size)
	{
		ao->metrics_overflow_count++;
		CHIAKI_LOGW(ao->log, "Audio Output Buffer Overflow!");
	}
}

oboe::DataCallbackResult AudioOutputCallback::onAudioReady(oboe::AudioStream *stream, void *audio_data, int32_t num_frames)
{
	if(stream->getFormat() != oboe::AudioFormat::I16)
	{
		CHIAKI_LOGE(audio_output->log, "Oboe stream has invalid format in callback");
		return oboe::DataCallbackResult::Stop;
	}

	int32_t bytes_per_frame = stream->getBytesPerFrame();
	size_t buf_size_requested = static_cast<size_t>(bytes_per_frame * num_frames);
	auto buf = reinterpret_cast<uint8_t *>(audio_data);

	// El hilo del callback de audio lo crea Oboe con prioridad alta; no se toca.
	int64_t level = audio_output->buffered_bytes.load(std::memory_order_acquire);

	// Tope de latencia: tirar lo más antiguo hasta volver al punto medio.
	if(audio_output->max_latency_bytes && level > (int64_t)audio_output->max_latency_bytes)
	{
		size_t target = (audio_output->prebuffer_bytes + audio_output->max_latency_bytes) / 2;
		size_t excess = (size_t)level - target;
		excess -= excess % (size_t)bytes_per_frame; // no partir un frame de audio
		uint8_t scratch[512];
		size_t dropped = 0;
		while(dropped < excess)
		{
			size_t chunk = excess - dropped;
			if(chunk > sizeof(scratch))
				chunk = sizeof(scratch);
			size_t got = audio_output->buf.Pop(scratch, chunk);
			dropped += got;
			if(got < chunk)
				break;
		}
		audio_output->buffered_bytes.fetch_sub((int64_t)dropped, std::memory_order_release);
		audio_output->metrics_trimmed_bytes += dropped;
		level -= (int64_t)dropped;
	}

	size_t buf_size_delivered = 0;
	if(!audio_output->primed && level >= (int64_t)audio_output->prebuffer_bytes)
		audio_output->primed = true;
	if(audio_output->primed)
	{
		buf_size_delivered = audio_output->buf.Pop(buf, buf_size_requested);
		audio_output->buffered_bytes.fetch_sub((int64_t)buf_size_delivered, std::memory_order_release);
	}

	if(buf_size_delivered < buf_size_requested)
	{
		if(audio_output->primed)
		{
			// Se vació a mitad de reproducción: corte real. Volver a acumular
			// el colchón antes de sonar otra vez.
			audio_output->metrics_underflow_count++;
			audio_output->metrics_rebuffer_count++;
			audio_output->primed = false;
			CHIAKI_LOGV(audio_output->log, "Audio Output Buffer Underflow!");
		}
		memset(buf + buf_size_delivered, 0, buf_size_requested - buf_size_delivered);
	}

	uint64_t now_us = chiaki_time_now_monotonic_us();
	if(now_us - audio_output->metrics_window_start_us >= AUDIO_METRICS_LOG_INTERVAL_US)
	{
		// getXRunCount() es acumulativo (total desde que se abrió el stream),
		// no reseteable por Oboe: reportamos el delta contra la última lectura.
		int32_t xrun_total = stream->getXRunCount().value();
		int32_t xrun_delta = xrun_total - audio_output->metrics_last_xrun_count;
		if(xrun_delta < 0)
			xrun_delta = 0; // stream reabierto o contador reseteado por el driver

		CHIAKI_LOGI(audio_output->log,
			"ChiakiMetrics audio underflow=%llu overflow=%llu oboe_xrun_delta=%d rebuffer=%llu trimmed_bytes=%llu level_bytes=%lld",
			(unsigned long long)audio_output->metrics_underflow_count,
			(unsigned long long)audio_output->metrics_overflow_count,
			xrun_delta,
			(unsigned long long)audio_output->metrics_rebuffer_count,
			(unsigned long long)audio_output->metrics_trimmed_bytes,
			(long long)level);

		audio_output->metrics_window_start_us = now_us;
		audio_output->metrics_underflow_count = 0;
		audio_output->metrics_overflow_count = 0;
		audio_output->metrics_rebuffer_count = 0;
		audio_output->metrics_trimmed_bytes = 0;
		audio_output->metrics_last_xrun_count = xrun_total;
	}

	return oboe::DataCallbackResult::Continue;
}

void AudioOutputCallback::onErrorBeforeClose(oboe::AudioStream *stream, oboe::Result error)
{
	CHIAKI_LOGE(audio_output->log, "Oboe reported error before close: %s", oboe::convertToText(error));
}

void AudioOutputCallback::onErrorAfterClose(oboe::AudioStream *stream, oboe::Result error)
{
	CHIAKI_LOGE(audio_output->log, "Oboe reported error after close: %s", oboe::convertToText(error));
}
