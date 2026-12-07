// playtest: the video player's test program, on its own. It plays the video named in game:/play.txt (a path on the
// first line, the wanted language on the second). A pauses, the D-pad's left and right skip (held, faster), X turns
// subtitles on and off, Y opens the options, B goes back to the dashboard. What happened is written to
// game:/playtest.txt.

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <pthread.h>
#include <sys/times.h>

#include <libavutil/avutil.h>
#include <libavutil/log.h>
#include <libavutil/pixdesc.h>

#include "player.h"
#include "playtest_shaders.h"
#include "xsdk/audio.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/shader.h"
#include "xsdk/text.h"
#include "xsdk/texture.h"
#include "xsdk/thread.h"
#include "xsdk/xam.h"

#define DASHBOARD "hdd:/PeerPressure/Metrodash/Metrodash.xex"
#define EPISODE "hdd:/Downloads/The.Mentalist/The.Mentalist.s01.BDRip.720p.UA.Eng/The.Mentalist.s01e01.BDRip.720p.UA.Eng.mkv"

enum {
	SLOTS = 12,
	// The largest picture kept.
	WIDTH_MAX = 1920,
	HEIGHT_MAX = 1088,
	// One finished frame waits behind the one on screen, so that a late one doesn't show at once.
	BUFFERS = 3,
	SWAP_INTERVAL = 1,
	// A frame taking longer to draw than this is counted, in us.
	SLOW_DRAW_US = 12000,
	BEGIN_TIMEOUT_MS = 5000,
	// How long the bar stays after starting or a button, and a message, in ms.
	BAR_MS = 4000,
	MESSAGE_MS = 2500,
	// Skipping: a tap's step in seconds; held, after this long it repeats this often with longer steps; it goes there
	// this long after the last press.
	SKIP_S = 10,
	HOLD_MS = 500,
	REPEAT_MS = 200,
	SETTLE_MS = 300,
	// Left alone this long after the end or a failure, it goes back by itself.
	IDLE_MS = 120000,
	LOG_EVERY_MS = 10000,
	// Subtitles: the most characters across, and lines.
	SUB_COLUMNS = 56,
	SUB_LINES = 6,
};

static const uint32_t COLOUR_TEXT = 0xFFF2F2F2, COLOUR_DIM = 0xFF9AA4B2, COLOUR_ACCENT = 0xFF3FA9F5;
// From drawing a frame to its showing: two refreshes, with BUFFERS at 3.
static const double SHOWS_AFTER = (BUFFERS - 1) / 59.94;

static uint64_t now_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

// newlib's clock() asks for the process's times, which xsdk doesn't keep: the time since the start will do.
clock_t times(struct tms *out);
clock_t times(struct tms *out)
{
	const clock_t t = (clock_t)(now_us() / (1000000 / CLOCKS_PER_SEC));
	if (out)
		*out = (struct tms){ .tms_utime = t };
	return t;
}

// ---- FFmpeg's threads over the console's six hardware threads

// A thread starts on its creator's hardware thread; each new one is moved to the next of these. The player's own then
// move themselves, so FFmpeg's get one each.
static const uint8_t places[] = { 2, 4, 1, 3, 5, 0 };
static unsigned next_place;

typedef struct {
	void *(*run)(void *);
	void *argument;
	uint32_t place;
} Start;

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *argument);
int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *argument);

static void *started(void *pointer)
{
	const Start start = *(Start *)pointer;
	free(pointer);
	(void)xsdk_thread_move(start.place);
	return start.run(start.argument);
}

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *argument)
{
	Start *const start = malloc(sizeof *start);
	if (!start)
		return __real_pthread_create(thread, attributes, run, argument);
	*start = (Start){ run, argument, places[__atomic_fetch_add(&next_place, 1, __ATOMIC_RELAXED) % sizeof places] };
	const int result = __real_pthread_create(thread, attributes, started, start);
	if (result)
		free(start);
	return result;
}

// ---- the log

// Lines gather here and a thread of their own writes them out, as a write to the drive can take longer than a refresh.
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER, file_lock = PTHREAD_MUTEX_INITIALIZER;
static char log_waiting[8192];
static size_t log_length;
static int log_over;

static void note(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *format, ...)
{
	char text[400];
	va_list list;
	va_start(list, format);
	vsnprintf(text, sizeof text, format, list);
	va_end(list);
	xsdk_log_write("%s", text);
	const size_t length = strlen(text);
	pthread_mutex_lock(&log_lock);
	if (log_length + length + 1 <= sizeof log_waiting) {
		memcpy(log_waiting + log_length, text, length);
		log_length += length;
		log_waiting[log_length++] = '\n';
	}
	pthread_mutex_unlock(&log_lock);
}

static void log_write(void)
{
	static char writing[sizeof log_waiting];
	pthread_mutex_lock(&file_lock);
	pthread_mutex_lock(&log_lock);
	const size_t length = log_length;
	memcpy(writing, log_waiting, length);
	log_length = 0;
	pthread_mutex_unlock(&log_lock);
	FILE *const f = length ? fopen("game:/playtest.txt", "a") : NULL;
	if (f) {
		fwrite(writing, 1, length, f);
		fclose(f);
	}
	pthread_mutex_unlock(&file_lock);
}

static void *log_main(void *unused)
{
	(void)unused;
	while (!__atomic_load_n(&log_over, __ATOMIC_RELAXED)) {
		(void)xsdk_thread_sleep(500);
		log_write();
	}
	return NULL;
}

// The first few of FFmpeg's complaints go in the log.
static void ffmpeg_said(void *who, int level, const char *format, va_list list)
{
	(void)who;
	static unsigned told;
	if (level > AV_LOG_ERROR || __atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) >= 16)
		return;
	char text[160];
	vsnprintf(text, sizeof text, format, list);
	text[strcspn(text, "\n")] = 0;
	note("  ffmpeg: %s", text);
}

// ---- the pictures

typedef struct {
	XsdkTexture plane[3];
	// The picture's shape as it's shown, width over height.
	float shape;
	// The shader's levels and mix_of.
	float colour[8];
} Slot;

static Slot slots[SLOTS];
static volatile uint32_t *slot_memory[SLOTS];
// Where each plane starts in a slot's memory, and the room it has.
static uint32_t plane_at[3], plane_room[3];
// How long keeping a picture takes, in microseconds, written by the picture thread.
static uint32_t kept, keep_total_us, keep_most_us;

static bool slots_make(void)
{
	uint32_t total = 0;
	for (int i = 0; i < 3; i++) {
		XsdkTexture t;
		if (!NT_SUCCESS(xsdk_texture_init(&t, XSDK_FORMAT_R8, i ? WIDTH_MAX / 2 : WIDTH_MAX,
				i ? HEIGHT_MAX / 2 : HEIGHT_MAX, 1, false)))
			return false;
		plane_at[i] = total;
		plane_room[i] = (t.size_bytes + 4095) & ~4095u;
		total += plane_room[i];
	}
	for (int i = 0; i < SLOTS; i++) {
		slot_memory[i] = xsdk_gpu_alloc(total);
		if (!slot_memory[i])
			return false;
	}
	return true;
}

// The constants that turn a picture's levels into red, green and blue.
static void colour_of(const AVFrame *f, float out[8])
{
	const bool full = f->color_range == AVCOL_RANGE_JPEG || f->format == AV_PIX_FMT_YUVJ420P;
	const bool old = f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M ||
		(f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height < 720);
	const float stretch = full ? 1.0f : 255.0f / 224.0f;
	out[0] = full ? 0.0f : 16.0f / 255.0f;
	out[1] = 128.0f / 255.0f;
	out[2] = full ? 1.0f : 255.0f / 219.0f;
	// Colour sampled a quarter of a colour texel right, as it's stored level with the left of each pair of pixels.
	out[3] = f->chroma_location == AVCHROMA_LOC_CENTER ? 0.0f : 0.25f / (float)((f->width + 1) / 2);
	out[4] = (old ? 1.402f : 1.5748f) * stretch;
	out[5] = (old ? 0.344136f : 0.187324f) * stretch;
	out[6] = (old ? 0.714136f : 0.468124f) * stretch;
	out[7] = (old ? 1.772f : 1.8556f) * stretch;
}

static bool keep_picture(void *context, int index, const AVFrame *f, char *why, size_t why_bytes)
{
	(void)context;
	if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) {
		const char *const name = av_get_pix_fmt_name(f->format);
		snprintf(why, why_bytes, "This kind of picture isn't supported yet (%s).", name ? name : "unknown");
		return false;
	}
	if (f->width < 1 || f->height < 1 || f->width > WIDTH_MAX || f->height > HEIGHT_MAX) {
		snprintf(why, why_bytes, "The picture is too large (%dx%d).", f->width, f->height);
		return false;
	}
	const uint64_t began = now_us();
	Slot *const s = &slots[index];
	for (int i = 0; i < 3; i++) {
		const uint32_t width = i ? (uint32_t)(f->width + 1) / 2 : (uint32_t)f->width;
		const uint32_t height = i ? (uint32_t)(f->height + 1) / 2 : (uint32_t)f->height;
		XsdkTexture *const t = &s->plane[i];
		if (f->linesize[i] < 0 || !NT_SUCCESS(xsdk_texture_init(t, XSDK_FORMAT_R8, width, height, 1, false)) ||
			t->size_bytes > plane_room[i]) {
			snprintf(why, why_bytes, "The picture's layout isn't supported.");
			return false;
		}
		xsdk_texture_attach(t, slot_memory[index] + plane_at[i] / 4);
		xsdk_texture_upload(t, 0, f->data[i], (uint32_t)f->linesize[i]);
	}
	const AVRational aspect = f->sample_aspect_ratio;
	s->shape = (float)f->width / (float)f->height * (aspect.num > 0 && aspect.den > 0 ? (float)aspect.num / (float)aspect.den : 1.0f);
	colour_of(f, s->colour);
	const uint32_t took = (uint32_t)(now_us() - began);
	__atomic_store_n(&keep_total_us, keep_total_us + took, __ATOMIC_RELAXED);
	__atomic_store_n(&kept, kept + 1, __ATOMIC_RELAXED);
	if (took > keep_most_us)
		__atomic_store_n(&keep_most_us, took, __ATOMIC_RELAXED);
	return true;
}

// ---- drawing

static uint32_t screen_w, screen_h;
static XsdkShader vertex_shader, picture_shader;
static XsdkSamplerState sampler;
static XsdkBlendState opaque;
static volatile uint32_t *square_vertices, *square_indices;

static void write_gpu(volatile uint32_t *memory, const void *data, uint32_t size_bytes)
{
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, (const uint8_t *)data + i * 4, 4);
		memory[i] = word;
	}
	xsdk_gpu_invalidate(xsdk_gpu_address(memory), size_bytes);
}

static bool drawing_make(void)
{
	static const XsdkVertexElement layout[] = {
		{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
	};
	if (!NT_SUCCESS(xsdk_shader_load(&vertex_shader, screen_vert.container, screen_vert.container_bytes)) ||
		!NT_SUCCESS(xsdk_shader_load(&picture_shader, yuv_frag.container, yuv_frag.container_bytes)) ||
		!NT_SUCCESS(xsdk_shader_set_vertex_layout(&vertex_shader, layout, 1, (const uint32_t[]){ 8 })))
		return false;
	square_vertices = xsdk_gpu_alloc(32);
	square_indices = xsdk_gpu_alloc(12);
	if (!square_vertices || !square_indices)
		return false;
	static const float corners[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
	static const uint16_t indices[6] = { 0, 1, 2, 2, 1, 3 };
	write_gpu(square_vertices, corners, sizeof corners);
	write_gpu(square_indices, indices, sizeof indices);
	const XsdkSampler sample = { .mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_POINT,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP };
	xsdk_texture_sampler_state(&sampler, &sample);
	const XsdkBlend plain = { .color_source = XSDK_BLEND_ONE, .color_dest = XSDK_BLEND_ZERO, .color_op = XSDK_BLEND_OP_ADD,
		.alpha_source = XSDK_BLEND_ONE, .alpha_dest = XSDK_BLEND_ZERO, .alpha_op = XSDK_BLEND_OP_ADD,
		.write_mask = XSDK_WRITE_ALL };
	xsdk_gpu_blend_state(&opaque, &plain);
	return true;
}

// The picture as large as it goes in the screen, its shape kept.
static void draw_picture(const Slot *s)
{
	float width = (float)screen_w, height = width / s->shape;
	if (height > (float)screen_h) {
		height = (float)screen_h;
		width = height * s->shape;
	}
	const float place[8] = { (float)(int)(((float)screen_w - width) / 2), (float)(int)(((float)screen_h - height) / 2),
		(float)(int)(width + 0.5f), (float)(int)(height + 0.5f), (float)screen_w, (float)screen_h, 0, 0 };
	xsdk_gpu_set_shaders(&vertex_shader, &picture_shader);
	xsdk_built_shader_set_literals(&screen_vert);
	xsdk_built_shader_set_literals(&yuv_frag);
	xsdk_gpu_set_vertex_constants(SCREEN_VERT_PUSH, place, SCREEN_VERT_PUSH_REGISTERS);
	xsdk_gpu_set_pixel_constants(YUV_FRAG_PUSH, s->colour, YUV_FRAG_PUSH_REGISTERS);
	xsdk_gpu_set_texture(YUV_FRAG_SAMPLER_0_0, &s->plane[0], &sampler);
	xsdk_gpu_set_texture(YUV_FRAG_SAMPLER_0_1, &s->plane[1], &sampler);
	xsdk_gpu_set_texture(YUV_FRAG_SAMPLER_0_2, &s->plane[2], &sampler);
	xsdk_gpu_set_blend(&opaque);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(square_vertices), 32);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, xsdk_gpu_address(square_indices), 6, false);
}

// A filled rectangle: full blocks of text, cut to it.
static void fill(int x, int y, int w, int h, uint32_t argb)
{
	if (w <= 0 || h <= 0)
		return;
	char text[16 * 5 * 3 + 5 + 1];
	char *p = text;
	const int columns = (w + 79) / 80, rows = (h + 159) / 160;
	for (int r = 0; r < rows && r < 5; r++) {
		for (int c = 0; c < columns && c < 16; c++) {
			memcpy(p, "\xE2\x96\x88", 3);
			p += 3;
		}
		*p++ = '\n';
	}
	*p = 0;
	xsdk_gpu_set_scissor((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h);
	xsdk_text_draw(x, y, 8, argb, text);
	xsdk_gpu_set_scissor(0, 0, screen_w, screen_h);
}

static void centred(int y, uint32_t scale, uint32_t argb, const char *text)
{
	uint32_t width = 0, height = 0;
	xsdk_text_measure(text, scale, &width, &height);
	xsdk_text_draw(((int)screen_w - (int)width) / 2, y, scale, argb, text);
}

// The bytes of text that make at most columns characters, ending at a space where there's one to end at.
static size_t line_of(const char *text, int columns)
{
	size_t at = 0, space = 0;
	int count = 0;
	while (text[at] && text[at] != '\n') {
		if (count == columns)
			return space ? space : at;
		if (text[at] == ' ')
			space = at;
		do
			at++;
		while (((unsigned char)text[at] & 0xC0) == 0x80);
		count++;
	}
	return at;
}

// A subtitle, centred, its last line ending at bottom: white with a black edge.
static void draw_subtitle(const char *text, int bottom)
{
	static char lines[SUB_LINES][SUB_COLUMNS * 4 + 1];
	int count = 0;
	while (*text && count < SUB_LINES) {
		const size_t length = line_of(text, SUB_COLUMNS);
		const size_t fits = length < sizeof lines[0] - 1 ? length : sizeof lines[0] - 1;
		memcpy(lines[count], text, fits);
		lines[count++][fits] = 0;
		text += length;
		while (*text == ' ')
			text++;
		if (*text == '\n')
			text++;
	}
	static const int edge[][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -2, -2 }, { 2, 2 }, { -2, 2 }, { 2, -2 } };
	for (int i = 0; i < count; i++) {
		uint32_t width = 0, height = 0;
		xsdk_text_measure(lines[i], 2, &width, &height);
		const int x = ((int)screen_w - (int)width) / 2, y = bottom - (count - i) * 44;
		for (size_t e = 0; e < sizeof edge / sizeof edge[0]; e++)
			xsdk_text_draw(x + edge[e][0], y + edge[e][1], 2, 0xFF000000, lines[i]);
		xsdk_text_draw(x, y, 2, 0xFFFFFFFF, lines[i]);
	}
}

static void clock_text(char *out, size_t out_bytes, double seconds)
{
	const unsigned s = seconds > 0 ? (unsigned)seconds : 0;
	if (s >= 3600)
		snprintf(out, out_bytes, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(out, out_bytes, "%u:%02u", s / 60, s % 60);
}

static void draw_bar(const char *name, double position, double duration, const char *saying)
{
	fill(0, 0, (int)screen_w, 76, 0xA0000000);
	char title[120];
	snprintf(title, sizeof title, "%.58s", name);
	xsdk_text_draw(64, 28, 2, COLOUR_TEXT, title);
	fill(0, (int)screen_h - 132, (int)screen_w, 132, 0xA0000000);
	const int x = 64, y = (int)screen_h - 104, w = (int)screen_w - 128;
	fill(x, y, w, 8, 0x60FFFFFF);
	if (duration > 0) {
		const double part = position < duration ? position / duration : 1;
		fill(x, y, (int)(w * part), 8, COLOUR_ACCENT);
	}
	char at[16], length[16], line[96];
	clock_text(at, sizeof at, position);
	clock_text(length, sizeof length, duration);
	snprintf(line, sizeof line, "%s%s%s / %s", saying, saying[0] ? "   " : "", at, length);
	xsdk_text_draw(x, y + 20, 2, COLOUR_TEXT, line);
	xsdk_text_draw(x, y + 66, 1, COLOUR_DIM,
		"A  pause or play      Left / Right  skip      X  subtitles      Y  options      B  back to the dashboard");
}

// ---- the options

enum { OPTION_SUBTITLES, OPTION_SOUND, OPTION_AGAIN, OPTION_DETAILS, OPTIONS };

static void draw_options(Player *player, int chosen, bool details)
{
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int now = -1;
	char value[OPTIONS][96];
	int count = player_subtitle_tracks(player, tracks, &now);
	snprintf(value[OPTION_SUBTITLES], sizeof value[0], "%.40s", !count ? "None in this video" : now < 0 ? "Off" : tracks[now].name);
	count = player_audio_tracks(player, tracks, &now);
	snprintf(value[OPTION_SOUND], sizeof value[0], "%.40s", !count ? "No sound" : tracks[now].name);
	value[OPTION_AGAIN][0] = 0;
	snprintf(value[OPTION_DETAILS], sizeof value[0], "%s", details ? "On" : "Off");
	static const char *const names[OPTIONS] = { "Subtitles", "Sound track", "Start from the beginning", "Details" };
	const int x = 190, y = 150, w = 900;
	fill(x, y, w, 90 + OPTIONS * 56, 0xE0141A24);
	xsdk_text_draw(x + 32, y + 22, 2, COLOUR_DIM, "Options");
	for (int i = 0; i < OPTIONS; i++) {
		const int row = y + 74 + i * 56;
		if (i == chosen)
			fill(x + 16, row - 6, w - 32, 52, 0xFF24507A);
		xsdk_text_draw(x + 32, row, 2, COLOUR_TEXT, names[i]);
		xsdk_text_draw(x + 420, row + 10, 1, COLOUR_TEXT, value[i]);
	}
}

// The next or the last subtitle track, Off among them.
static void change_subtitles(Player *player, int step)
{
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int now = -1;
	const int count = player_subtitle_tracks(player, tracks, &now);
	if (!count)
		return;
	const int next = (now + 1 + step + count + 1) % (count + 1) - 1;
	player_set_subtitle(player, next);
	note("subtitles: %s", next < 0 ? "off" : tracks[next].name);
}

static void change_sound(Player *player, int step)
{
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int now = -1;
	const int count = player_audio_tracks(player, tracks, &now);
	if (count < 2)
		return;
	const int next = (now + step + count) % count;
	note("sound track: %s, at %.1f s", tracks[next].name, player_position(player));
	player_set_audio(player, next);
}

// ---- how it went

typedef struct {
	// How many pictures were on screen for 1, 2, 3, 4, and 5 or more refreshes, pauses and the start left out.
	uint32_t held[5];
	// The refresh the picture on screen came on, and whether it's one to count.
	uint32_t since;
	bool counting;
	// Drawing a frame, from the screen's being ready for it: the longest, and how many took too long.
	uint32_t draw_most_us, draw_slow;
} Pacing;

static void report(Player *player, const Pacing *pacing, const char *what)
{
	PlayerStats s;
	player_stats(player, &s);
	XsdkPresentStats present;
	xsdk_present_stats(&present);
	const uint32_t n = __atomic_load_n(&kept, __ATOMIC_RELAXED);
	note("%s at %.1f s: decoded %u, shown %u, late %u, passed %u, errors %u, sound ran out %u times; skips %u, failed %u", what,
		player_position(player), (unsigned)s.decoded, (unsigned)s.shown, (unsigned)s.late, (unsigned)s.passed,
		(unsigned)s.errors, (unsigned)s.starved, (unsigned)s.seeks, (unsigned)s.seeks_failed);
	note("  ready %u pictures, %u ms of sound, %u KB read ahead, %llu bytes read; picture behind %d ms, at most %d",
		(unsigned)s.ready, (unsigned)s.audio_buffered_ms, (unsigned)s.read_buffered_kb, (unsigned long long)s.bytes_read,
		(int)s.last_behind_ms, (int)s.most_behind_ms);
	note("  keeping a picture %u us, at most %u; screen missed %u of %u refreshes",
		(unsigned)(n ? __atomic_load_n(&keep_total_us, __ATOMIC_RELAXED) / n : 0),
		(unsigned)__atomic_load_n(&keep_most_us, __ATOMIC_RELAXED), (unsigned)present.missed, (unsigned)present.vblanks);
	note("  pictures on screen for 1/2/3/4/5+ refreshes: %u/%u/%u/%u/%u; drawing at most %u us, over %u us %u times; longest "
		"wait for the screen %u us", (unsigned)pacing->held[0], (unsigned)pacing->held[1], (unsigned)pacing->held[2],
		(unsigned)pacing->held[3], (unsigned)pacing->held[4], (unsigned)pacing->draw_most_us, (unsigned)SLOW_DRAW_US,
		(unsigned)pacing->draw_slow, (unsigned)present.longest_wait_us);
}

static uint32_t buttons(void)
{
	uint32_t now = 0;
	for (uint32_t user = 0; user < 4; user++) {
		INPUT_STATE input = { 0 };
		if (XamInputGetState(user, 0, &input) == ERROR_SUCCESS)
			now |= input.gamepad.buttons;
	}
	return now;
}

static void what_to_play(char *path, size_t path_bytes, char *language, size_t language_bytes)
{
	snprintf(path, path_bytes, "%s", EPISODE);
	snprintf(language, language_bytes, "eng");
	FILE *const f = fopen("game:/play.txt", "r");
	if (!f)
		return;
	char line[600];
	if (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		if (line[0])
			snprintf(path, path_bytes, "%s", line);
		if (fgets(line, sizeof line, f)) {
			line[strcspn(line, "\r\n")] = 0;
			snprintf(language, language_bytes, "%.7s", line);
		}
	}
	fclose(f);
}

// The tracks the file turned out to have.
static void note_tracks(Player *player)
{
	PlayerTrack tracks[PLAYER_TRACKS_MAX];
	int now = -1;
	int count = player_audio_tracks(player, tracks, &now);
	for (int i = 0; i < count; i++)
		note("  sound track %d%s: %s", i + 1, i == now ? " (playing)" : "", tracks[i].name);
	count = player_subtitle_tracks(player, tracks, &now);
	for (int i = 0; i < count; i++)
		note("  subtitles %d%s: %s", i + 1, i == now ? " (showing)" : "", tracks[i].name);
	if (!count)
		note("  no text subtitles");
}

// A skip being chosen: where to, and when its button went down, last stepped and last was held.
typedef struct {
	bool on;
	double to;
	uint64_t down, stepped, held;
} Skip;

static void run(Player *player, const char *name)
{
	static const char *const states[] = { "opening", "skipping", "playing", "paused", "ended", "failed" };
	// Slots off the screen, waiting for the graphics processor to be done with them.
	struct {
		int slot;
		uint32_t fence;
	} leaving[SLOTS];
	int leaving_count = 0, current = -1;
	Pacing pacing = { 0 };
	uint32_t before = buttons();
	bool details = false, options = false, paused = false, told_info = false;
	int chosen = 0, last_subtitles = 0;
	Skip skip = { 0 };
	char message[96] = "";
	PlayerState last_state = PLAYER_OPENING;
	const uint64_t began = now_us();
	uint64_t bar_until = 0, message_until = 0, logged = began, over_since = 0, seeking_since = 0;
	for (uint32_t frame = 0;; frame++) {
		uint32_t address;
		if (!NT_SUCCESS(xsdk_present_begin(&address, BEGIN_TIMEOUT_MS))) {
			note("the screen stopped taking pictures");
			return;
		}
		const uint64_t drawing = now_us();
		for (int i = 0; i < leaving_count;) {
			if (xsdk_gpu_fence_done(leaving[i].fence)) {
				player_release(player, leaving[i].slot);
				leaving[i] = leaving[--leaving_count];
			} else {
				i++;
			}
		}
		const int slot = player_picture(player, SHOWS_AFTER);
		const PlayerState state = player_state(player);
		if (slot >= 0 && slot != current) {
			if (current >= 0 && leaving_count < SLOTS) {
				leaving[leaving_count].slot = current;
				leaving[leaving_count++].fence = xsdk_gpu_fence();
			}
			current = slot;
			for (int i = 0; i < 3; i++)
				xsdk_gpu_invalidate(slots[slot].plane[i].address, slots[slot].plane[i].size_bytes);
			XsdkPresentStats screen;
			xsdk_present_stats(&screen);
			const uint32_t refreshes = screen.vblanks - pacing.since;
			if (pacing.counting && refreshes)
				pacing.held[refreshes < 5 ? refreshes - 1 : 4]++;
			pacing.since = screen.vblanks;
			pacing.counting = state == PLAYER_PLAYING && frame > 60;
		}
		if (state != PLAYER_PLAYING)
			pacing.counting = false;
		const uint64_t now = now_us();
		PlayerInfo info;
		player_info(player, &info);
		if (!told_info && info.width) {
			told_info = true;
			note("%s %dx%d, %.3f pictures a second, %.0f s; sound %s, sent as %d channels", info.video, info.width,
				info.height, info.frames_a_second, info.duration, info.audio[0] ? info.audio : "none", info.audio_channels);
			note_tracks(player);
		}
		if (state != last_state) {
			note("%s after %.2f s, at %.2f s of the video", states[state], (double)(now - began) / 1e6,
				player_position(player));
			if (last_state == PLAYER_SEEKING) {
				PlayerStats s;
				player_stats(player, &s);
				note("  got there in %u ms", (unsigned)s.seek_ms);
				bar_until = now + BAR_MS * 1000ull;
			}
			if (state == PLAYER_PLAYING && last_state == PLAYER_OPENING)
				bar_until = now + BAR_MS * 1000ull;
			if (state == PLAYER_SEEKING)
				seeking_since = now;
			over_since = state == PLAYER_ENDED || state == PLAYER_FAILED ? now : 0;
			if (over_since)
				report(player, &pacing, "over");
			if (state == PLAYER_FAILED) {
				char why[200];
				player_error(player, why, sizeof why);
				note("  %s", why);
			}
			last_state = state;
		}
		if (state == PLAYER_PLAYING && now - logged >= LOG_EVERY_MS * 1000ull) {
			logged = now;
			report(player, &pacing, "playing");
		}

		// ---- the buttons
		const uint32_t held = buttons(), pressed = held & ~before;
		before = held;
		if (pressed && over_since)
			over_since = now;
		const bool open = state != PLAYER_OPENING && state != PLAYER_FAILED;
		if (pressed & INPUT_GAMEPAD_BACK || (pressed & INPUT_GAMEPAD_B && !options)) {
			report(player, &pacing, "left");
			return;
		}
		if (options) {
			if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_Y))
				options = false;
			if (pressed & INPUT_GAMEPAD_DPAD_UP)
				chosen = (chosen + OPTIONS - 1) % OPTIONS;
			if (pressed & INPUT_GAMEPAD_DPAD_DOWN)
				chosen = (chosen + 1) % OPTIONS;
			const int step = pressed & INPUT_GAMEPAD_DPAD_LEFT ? -1 :
				pressed & (INPUT_GAMEPAD_DPAD_RIGHT | INPUT_GAMEPAD_A) ? 1 : 0;
			if (step && chosen == OPTION_SUBTITLES)
				change_subtitles(player, step);
			else if (step && chosen == OPTION_SOUND)
				change_sound(player, step);
			else if (pressed & INPUT_GAMEPAD_A && chosen == OPTION_AGAIN) {
				note("start from the beginning");
				player_seek(player, 0);
				options = false;
			} else if (step && chosen == OPTION_DETAILS) {
				details = !details;
			}
		} else if (open) {
			if (pressed & INPUT_GAMEPAD_A && state != PLAYER_ENDED) {
				paused = !paused;
				player_pause(player, paused);
				bar_until = now + BAR_MS * 1000ull;
			}
			if (pressed & INPUT_GAMEPAD_Y) {
				options = true;
				chosen = 0;
			}
			if (pressed & INPUT_GAMEPAD_X) {
				PlayerTrack tracks[PLAYER_TRACKS_MAX];
				int showing = -1;
				const int count = player_subtitle_tracks(player, tracks, &showing);
				if (showing >= 0)
					last_subtitles = showing;
				const int next = !count || showing >= 0 ? -1 : last_subtitles;
				player_set_subtitle(player, next);
				snprintf(message, sizeof message, "%s%.60s", !count ? "This video has no text subtitles" :
					next < 0 ? "Subtitles off" : "Subtitles: ", next < 0 ? "" : tracks[next].name);
				message_until = now + MESSAGE_MS * 1000ull;
				note("%s", message);
			}
			const int way = held & INPUT_GAMEPAD_DPAD_LEFT ? -1 : held & INPUT_GAMEPAD_DPAD_RIGHT ? 1 : 0;
			if (way) {
				const bool tap = pressed & (INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT);
				double step = 0;
				if (tap) {
					if (!skip.on)
						skip.to = player_position(player);
					skip.on = true;
					skip.down = skip.stepped = now;
					step = SKIP_S;
				} else if (skip.on && now - skip.down > HOLD_MS * 1000ull && now - skip.stepped > REPEAT_MS * 1000ull) {
					const uint64_t for_us = now - skip.down;
					step = for_us > 4000000 ? 6 * SKIP_S : for_us > 2000000 ? 3 * SKIP_S : SKIP_S;
					skip.stepped = now;
				}
				if (skip.on) {
					skip.to += way * step;
					if (info.duration > 0 && skip.to > info.duration - 2)
						skip.to = info.duration - 2;
					if (skip.to < 0)
						skip.to = 0;
					skip.held = now;
				}
			}
		}
		if (skip.on && now - skip.held > SETTLE_MS * 1000ull) {
			note("skip to %.1f s from %.1f s", skip.to, player_position(player));
			player_seek(player, skip.to);
			skip.on = false;
		}
		if (over_since && now - over_since > IDLE_MS * 1000ull)
			return;

		// ---- the frame
		xsdk_gpu_set_target(screen_w, screen_h);
		if (frame == 0) {
			// Until a first resolve has cleared it, the picture memory holds what it did before.
			xsdk_gpu_resolve(address, screen_w, screen_h, 0xFF000000);
			xsdk_gpu_set_target(screen_w, screen_h);
		}
		if (current >= 0)
			draw_picture(&slots[current]);
		const bool bar = skip.on || state == PLAYER_PAUSED || now < bar_until;
		static char subtitle[1300];
		if (!options && player_subtitle(player, SHOWS_AFTER, subtitle, sizeof subtitle))
			draw_subtitle(subtitle, (int)screen_h - (bar ? 144 : 36));
		if (state == PLAYER_OPENING) {
			centred(340, 2, COLOUR_DIM, "Opening...");
		} else if (state == PLAYER_FAILED) {
			char why[200];
			player_error(player, why, sizeof why);
			centred(310, 2, COLOUR_TEXT, why);
			centred(380, 1, COLOUR_DIM, "B  back to the dashboard");
		} else {
			if (state == PLAYER_ENDED && !options && !skip.on) {
				centred(300, 2, COLOUR_TEXT, "Finished");
				centred(360, 1, COLOUR_DIM, "Left  go back      Y  options      B  back to the dashboard");
			}
			if (state == PLAYER_SEEKING && now - seeking_since > 500000)
				centred(340, 2, COLOUR_TEXT, "Loading...");
			if (bar)
				draw_bar(name, skip.on ? skip.to : player_position(player), info.duration,
					skip.on ? "Skip to" : paused ? "Paused" : "");
			if (now < message_until)
				centred(96, 2, COLOUR_TEXT, message);
		}
		if (details) {
			PlayerStats s;
			player_stats(player, &s);
			char text[500];
			snprintf(text, sizeof text,
				"%s %dx%d  %.3f/s\nsound %s -> %d\nshown %u  late %u  passed %u\nready %u  sound %u ms  read %u KB\n"
				"picture behind %d ms (most %d)\nsound ran out %u  errors %u\nkeep %u us  draw at most %u us\n"
				"skips %u, the last in %u ms", info.video, info.width, info.height, info.frames_a_second, info.audio,
				info.audio_channels, (unsigned)s.shown, (unsigned)s.late, (unsigned)s.passed, (unsigned)s.ready,
				(unsigned)s.audio_buffered_ms, (unsigned)s.read_buffered_kb, (int)s.last_behind_ms, (int)s.most_behind_ms,
				(unsigned)s.starved, (unsigned)s.errors, (unsigned)(kept ? keep_total_us / kept : 0),
				(unsigned)pacing.draw_most_us, (unsigned)s.seeks, (unsigned)s.seek_ms);
			fill(48, 96, 440, 176, 0xB0000000);
			xsdk_text_draw(60, 104, 1, COLOUR_TEXT, text);
		}
		if (options)
			draw_options(player, chosen, details);
		xsdk_gpu_resolve(address, screen_w, screen_h, 0xFF000000);
		xsdk_present_end();
		if (frame > 60) {
			const uint32_t took = (uint32_t)(now_us() - drawing);
			if (took > pacing.draw_most_us)
				pacing.draw_most_us = took;
			pacing.draw_slow += took > SLOW_DRAW_US;
		}
	}
}

int main(void)
{
	(void)remove("game:/playtest.txt");
	MM_QUERY_STATISTICS_RESULT memory = { .size = sizeof memory };
	(void)MmQueryStatistics(&memory);
	note("Player test 3, FFmpeg %s, %u MB free", av_version_info(), (unsigned)(memory.title.available_pages / 256));
	pthread_t writer;
	const bool writing = !pthread_create(&writer, NULL, log_main, NULL);
	if (!NT_SUCCESS(xsdk_gpu_open()) ||
		!NT_SUCCESS(xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &screen_w, &screen_h)) ||
		!NT_SUCCESS(xsdk_text_open()) || !drawing_make() || !slots_make()) {
		note("the screen couldn't be set up");
		log_write();
		(void)xsdk_launch(DASHBOARD, NULL, 0);
		return 1;
	}
	av_log_set_callback(ffmpeg_said);
	// Drawing goes ahead of decoding on its hardware thread.
	(void)xsdk_thread_set_priority(XSDK_CURRENT_THREAD, 1, NULL);
	static char path[600];
	char language[8];
	what_to_play(path, sizeof path, language, sizeof language);
	note("playing %s", path);
	const PlayerScreen screen = { keep_picture, NULL, SLOTS };
	Player *const player = player_open(path, language, &screen);
	if (player) {
		const char *const slash = strrchr(path, '/');
		run(player, slash ? slash + 1 : path);
		XsdkAudioStats sound;
		xsdk_audio_stats(&sound);
		note("sound frames: %u played, %u silent", (unsigned)sound.played, (unsigned)sound.silent);
		(void)xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
		player_close(player);
		note("closed");
	} else {
		note("the player didn't start");
	}
	__atomic_store_n(&log_over, 1, __ATOMIC_RELAXED);
	if (writing)
		pthread_join(writer, NULL);
	log_write();
	(void)xsdk_launch(DASHBOARD, NULL, 0);
	note("The dashboard didn't start: use the Guide button.");
	log_write();
	(void)xsdk_thread_sleep(10000);
	return 0;
}
