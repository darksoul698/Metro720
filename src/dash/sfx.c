#include "sfx.h"

#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "xsdk/audio.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/thread.h"

enum {
	FEED_WAIT_MS = 100,
	FEEDER_STACK_BYTES = 64 * 1024,
	VOICES = 6,
};

static const float RATE = (float)XSDK_AUDIO_RATE_HZ;
static const float TAU = 6.2831853f;
// Length of each sound, in seconds.
static const float LENGTH[SFX_COUNT] = { 0.07f, 0.22f, 0.16f, 0.20f, 0.18f, 0.60f, 0.50f, 0.20f };

// Sounds recorded from files: game:\sounds\NAME.wav, 16-bit PCM at 48 kHz, mono or stereo, kept as interleaved stereo
// floats. A sound with no file is made from tones instead.
static const char *const SAMPLE_NAMES[SFX_COUNT] = { "move", "tab", "select", "open", "back", "launch", "start", "list" };
static float *sample_data[SFX_COUNT];
// How much of each recorded sound is played, before the volume: the tab sound is held down to under half.
static const float SAMPLE_GAIN[SFX_COUNT] = { 1.0f, 0.45f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
static uint32_t sample_frames[SFX_COUNT];
enum { SAMPLE_MAX_BYTES = 4 * 1024 * 1024 };
// The volume: the percent, so 100 plays the sounds exactly as recorded.
static volatile float master = 0.7f;

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t le16(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

// Reads one sound's file unless it has been read; false if there is no usable file.
static bool load_sample(int id)
{
	if (sample_data[id])
		return true;
	char path[64];
	snprintf(path, sizeof path, "game:/sounds/%s.wav", SAMPLE_NAMES[id]);
	const int fd = open(path, O_RDONLY);
	if (fd < 0)
		return false;
	const off_t size = lseek(fd, 0, SEEK_END);
	(void)lseek(fd, 0, SEEK_SET);
	uint8_t *file = size > 44 && size <= SAMPLE_MAX_BYTES ? malloc((size_t)size) : NULL;
	if (!file || read(fd, file, (size_t)size) != size) {
		free(file);
		close(fd);
		return false;
	}
	close(fd);
	bool ok = false;
	if (memcmp(file, "RIFF", 4) == 0 && memcmp(file + 8, "WAVE", 4) == 0) {
		uint32_t channels = 0, rate = 0, bits = 0, format = 0;
		const uint8_t *pcm = NULL;
		uint32_t pcm_bytes = 0;
		for (size_t at = 12; at + 8 <= (size_t)size;) {
			const uint32_t length = le32(file + at + 4);
			const uint8_t *body = file + at + 8;
			if (memcmp(file + at, "fmt ", 4) == 0 && length >= 16 && at + 8 + 16 <= (size_t)size) {
				format = le16(body);
				channels = le16(body + 2);
				rate = le32(body + 4);
				bits = le16(body + 14);
			} else if (memcmp(file + at, "data", 4) == 0) {
				pcm = body;
				pcm_bytes = at + 8 + length > (size_t)size ? (uint32_t)((size_t)size - at - 8) : length;
				break;
			}
			// A damaged length must not wrap the place round and loop for ever.
			if (length > (size_t)size - at - 8)
				break;
			at += 8 + length + (length & 1);
		}
		if (format == 1 && bits == 16 && rate == XSDK_AUDIO_RATE_HZ && (channels == 1 || channels == 2) && pcm) {
			const uint32_t frames = pcm_bytes / (2 * channels);
			float *const data = malloc((size_t)frames * 2 * sizeof(float));
			if (data && frames) {
				for (uint32_t i = 0; i < frames; i++) {
					const int16_t l = (int16_t)le16(pcm + (size_t)i * 2 * channels);
					const int16_t r = channels == 2 ? (int16_t)le16(pcm + (size_t)i * 4 + 2) : l;
					data[2 * i] = (float)l / 32768.0f;
					data[2 * i + 1] = (float)r / 32768.0f;
				}
				sample_data[id] = data;
				sample_frames[id] = frames;
				ok = true;
			} else {
				free(data);
			}
		}
	}
	free(file);
	xsdk_log_write("dash: sound %s: %s", SAMPLE_NAMES[id], ok ? "from its file" : "no usable file, made from tones");
	return ok;
}

typedef struct {
	int id;
	uint32_t n;
	bool on;
	// The state of the noise's low-pass filter, for the sounds made of air.
	float lp;
	uint32_t seed;
} Voice;

// When each sound was asked for, in microseconds of the monotonic clock (low 32 bits, never 0), or 0 if it wasn't; and how
// long the feeder took to start the sounds, for sfx_stats.
static uint32_t now_us(void)
{
	struct timespec t;
	(void)clock_gettime(CLOCK_MONOTONIC, &t);
	return ((uint32_t)t.tv_sec * 1000000u + (uint32_t)(t.tv_nsec / 1000)) | 1u;
}

static volatile uint32_t lat_count;
static volatile float lat_sum_ms, lat_max_ms;

void sfx_stats(uint32_t *count, float *avg_ms, float *max_ms)
{
	const uint32_t n = lat_count;
	*count = n;
	*avg_ms = n ? lat_sum_ms / (float)n : 0.0f;
	*max_ms = lat_max_ms;
}

static Voice voices[VOICES];
static uint32_t pending[SFX_COUNT];
static HANDLE feeder;
static bool is_open;

// A soft "bubble": a sine whose pitch slides from `from` Hz to `to` Hz at `rate` a second, which fades at `decay` a second
// from the moment `start` seconds in. This is the pop of Steam's and the old Xbox dashboard's interface sounds.
static float blip(float t, float start, float from, float to, float rate, float decay)
{
	if (t < start)
		return 0.0f;
	const float u = t - start;
	const float rise = u < 0.003f ? u / 0.003f : 1.0f;
	const float phase = TAU * (to * u + (from - to) * (1.0f - expf(-rate * u)) / rate);
	return rise * expf(-u * decay) * (sinf(phase) + 0.18f * sinf(2.0f * phase));
}

// Soft air: noise through a one-pole low-pass whose opening is `open` (0 to 1).
static float air(Voice *v, float open)
{
	v->seed = v->seed * 1664525u + 1013904223u;
	const float noise = (float)(int32_t)v->seed / 2147483648.0f;
	v->lp += (0.02f + 0.30f * open) * (noise - v->lp);
	return v->lp;
}

// One sound at time t seconds, from -1 to 1. Everything is quiet and short, on purpose.
static float sound(Voice *v, float t)
{
	const float pi = 3.1415927f;
	switch (v->id) {
	case SFX_MOVE:
		// A tiny, dry pop.
		return 0.26f * blip(t, 0.0f, 1300.0f, 760.0f, 140.0f, 75.0f);
	case SFX_TAB: {
		// A soft whoosh: air that opens and closes.
		const float u = t / LENGTH[SFX_TAB];
		const float env = sinf(pi * u);
		return 2.0f * env * env * air(v, env);
	}
	case SFX_SELECT:
		// A rounded pop going up.
		return 0.30f * blip(t, 0.0f, 620.0f, 980.0f, 45.0f, 24.0f);
	case SFX_OPEN:
		return 0.28f * (blip(t, 0.0f, 560.0f, 840.0f, 50.0f, 22.0f) + 0.5f * blip(t, 0.04f, 840.0f, 1120.0f, 50.0f, 24.0f));
	case SFX_BACK:
		return 0.28f * blip(t, 0.0f, 900.0f, 480.0f, 38.0f, 22.0f);
	case SFX_LAUNCH: {
		// A smooth rising swell, with a bright pop at the top.
		const float u = t / LENGTH[SFX_LAUNCH];
		const float env = sinf(pi * (u < 1.0f ? u : 1.0f));
		const float swell = sinf(TAU * (260.0f * t + 0.5f * (700.0f / LENGTH[SFX_LAUNCH]) * t * t));
		return 0.20f * env * env * swell + 0.9f * env * env * air(v, u) + 0.26f * blip(t, 0.30f, 1100.0f, 1500.0f, 40.0f, 14.0f);
	}
	case SFX_LIST:
		return 0.24f * blip(t, 0.0f, 1000.0f, 620.0f, 60.0f, 28.0f);
	case SFX_START:
		// A soft rising pop, for when the dashboard starts and its tiles come in.
		return 0.26f * (blip(t, 0.0f, 420.0f, 640.0f, 40.0f, 9.0f) + 0.6f * blip(t, 0.08f, 640.0f, 960.0f, 40.0f, 9.0f));
	default:
		return 0.0f;
	}
}

static void fill(float *frame)
{
	volatile float *const out = frame;
	// Sounds asked for since the last frame take a free voice, or the oldest one's.
	for (int id = 0; id < SFX_COUNT; id++) {
		const uint32_t asked = __atomic_exchange_n(&pending[id], 0, __ATOMIC_RELAXED);
		if (!asked)
			continue;
		const float waited = (float)(uint32_t)(now_us() - asked) / 1000.0f;
		lat_sum_ms += waited;
		if (waited > lat_max_ms)
			lat_max_ms = waited;
		lat_count++;
		int slot = 0;
		for (int v = 0; v < VOICES; v++) {
			if (!voices[v].on) {
				slot = v;
				break;
			}
			if (voices[v].n > voices[slot].n)
				slot = v;
		}
		voices[slot] = (Voice){ .id = id, .n = 0, .on = true, .lp = 0.0f, .seed = 12345u + (uint32_t)id * 7919u };
	}
	for (uint32_t s = 0; s < XSDK_AUDIO_FRAME_SAMPLES; s++) {
		float left = 0.0f, right = 0.0f;
		for (int v = 0; v < VOICES; v++) {
			if (!voices[v].on)
				continue;
			const int id = voices[v].id;
			if (sample_data[id]) {
				if (voices[v].n >= sample_frames[id]) {
					voices[v].on = false;
					continue;
				}
				left += sample_data[id][2 * voices[v].n] * SAMPLE_GAIN[id];
				right += sample_data[id][2 * voices[v].n + 1] * SAMPLE_GAIN[id];
			} else {
				const float t = (float)voices[v].n / RATE;
				if (t >= LENGTH[id]) {
					voices[v].on = false;
					continue;
				}
				const float mono = sound(&voices[v], t);
				left += mono;
				right += mono;
			}
			voices[v].n++;
		}
		left *= master;
		right *= master;
		left = left > 0.95f ? 0.95f : left < -0.95f ? -0.95f : left;
		right = right > 0.95f ? 0.95f : right < -0.95f ? -0.95f : right;
		for (uint32_t c = 0; c < XSDK_AUDIO_CHANNELS; c++)
			out[c * XSDK_AUDIO_FRAME_SAMPLES + s] =
				c == XSDK_AUDIO_FRONT_LEFT ? left : c == XSDK_AUDIO_FRONT_RIGHT ? right : 0.0f;
	}
}

static uint32_t feed(void *context)
{
	(void)context;
	for (;;) {
		float *frame;
		const NTSTATUS status = xsdk_audio_next_frame(FEED_WAIT_MS, &frame);
		if (status == STATUS_IO_TIMEOUT)
			continue;
		if (status != STATUS_SUCCESS)
			return 0;
		fill(frame);
		xsdk_audio_queue_frame();
	}
}

void sfx_preload(void)
{
	for (int id = 0; id < SFX_COUNT; id++)
		(void)load_sample(id);
}

bool sfx_init(void)
{
	if (is_open)
		return true;
	for (int v = 0; v < VOICES; v++)
		voices[v].on = false;
	sfx_preload();
	// Three frames ahead, 16 ms, so a sound starts quickly after the button; the default is eight, 43 ms.
	NTSTATUS status = xsdk_audio_open(3);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("dash: xsdk_audio_open failed: 0x%08X", (unsigned)status);
		return false;
	}
	status = xsdk_thread_create(&feeder, FEEDER_STACK_BYTES, feed, NULL);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("dash: the sound feeder didn't start: 0x%08X", (unsigned)status);
		(void)xsdk_audio_close();
		return false;
	}
	is_open = true;
	return true;
}

void sfx_set_volume(int percent)
{
	percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	master = (float)percent / 100.0f;
}

void sfx_play(int id)
{
	if (is_open && id >= 0 && id < SFX_COUNT)
		__atomic_store_n(&pending[id], now_us(), __ATOMIC_RELAXED);
}

void sfx_close(void)
{
	if (!is_open)
		return;
	is_open = false;
	XsdkAudioStats stats;
	xsdk_audio_stats(&stats);
	xsdk_log_write("dash: sound: %u frames played, %u silent, fewest queued %u", (unsigned)stats.played,
		(unsigned)stats.silent, (unsigned)stats.fewest_queued);
	(void)xsdk_audio_close();
	static const int64_t JOIN_TIMEOUT = -50000000;
	(void)NtWaitForSingleObjectEx(feeder, USER_MODE, 0, &JOIN_TIMEOUT);
	(void)NtClose(feeder);
}
