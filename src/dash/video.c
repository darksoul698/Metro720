// The dashboard's side of playing a video: see video.h. Made from the player test's main.c.

#include "logging.h"
#include "video.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

#include <libavutil/avutil.h>
#include <libavutil/log.h>
#include <libavutil/pixdesc.h>

#include "dash_shaders.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"
#include "xsdk/thread.h"

enum {
	SLOTS = 12,
	// The largest picture kept.
	WIDTH_MAX = 1920,
	HEIGHT_MAX = 1088,
	// A frame taking longer to draw than this is counted, in us.
	SLOW_DRAW_US = 12000,
};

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

// A thread starts on its creator's hardware thread; while a video is open each new one is moved to the next of these. The
// player's own then move themselves, so FFmpeg's get one each. The dashboard's own threads, made while no video is open, stay
// where they are.
static const uint8_t places[] = { 2, 4, 1, 3, 5, 0 };
static unsigned next_place;
static int placing;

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
	if (!__atomic_load_n(&placing, __ATOMIC_RELAXED))
		return __real_pthread_create(thread, attributes, run, argument);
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

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

void video_log(const char *format, ...)
{
	if (!logging_on())
		return;
	char line[400];
	struct timespec now = { 0, 0 };
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	const int stamp = snprintf(line, sizeof line, "[%u.%03u] ", (unsigned)now.tv_sec, (unsigned)(now.tv_nsec / 1000000));
	va_list args;
	va_start(args, format);
	const int rest = vsnprintf(line + stamp, sizeof line - 1 - (size_t)stamp, format, args);
	va_end(args);
	if (rest <= 0)
		return;
	size_t length = (size_t)stamp + (size_t)rest;
	if (length > sizeof line - 2)
		length = sizeof line - 2;
	line[length++] = '\n';
	line[length] = 0;
	xsdk_log_write("video: %.*s", (int)length - 1, line);
	pthread_mutex_lock(&log_lock);
	(void)mkdir("game:/logs", 0777);
	const int fd = open("game:/logs/video.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd >= 0) {
		(void)write(fd, line, length);
		close(fd);
	}
	pthread_mutex_unlock(&log_lock);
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
	video_log("  ffmpeg: %s", text);
}

// ---- the pictures

typedef struct {
	XsdkTexture plane[3];
	// The picture's shape as it's shown, width over height, and how many rows it has.
	float shape;
	int rows;
	// The shader's levels and mix_of.
	float colour[8];
} Slot;

static Slot slots[SLOTS];
static volatile uint32_t *slot_memory[SLOTS];
// Where each plane starts in a slot's memory, and the room it has.
static uint32_t plane_at[3], plane_room[3];
static VideoPacing pacing;

static bool made;
static double shows_after;
static XsdkShader vertex_shader, picture_shader;
static XsdkSamplerState sampler;
static XsdkBlendState opaque;
static volatile uint32_t *square_vertices, *square_indices;
static uint32_t screen_w, screen_h;

static void write_gpu(volatile uint32_t *memory, const void *data, uint32_t size_bytes)
{
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, (const uint8_t *)data + i * 4, 4);
		memory[i] = word;
	}
	xsdk_gpu_invalidate(xsdk_gpu_address(memory), size_bytes);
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

// Called by the player's picture thread: keeps a decoded picture in slot index.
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
	s->shape = (float)f->width / (float)f->height *
		(aspect.num > 0 && aspect.den > 0 ? (float)aspect.num / (float)aspect.den : 1.0f);
	s->rows = f->height;
	colour_of(f, s->colour);
	const uint32_t took = (uint32_t)(now_us() - began);
	__atomic_store_n(&pacing.keep_total_us, pacing.keep_total_us + took, __ATOMIC_RELAXED);
	__atomic_store_n(&pacing.kept, pacing.kept + 1, __ATOMIC_RELAXED);
	if (took > pacing.keep_most_us)
		__atomic_store_n(&pacing.keep_most_us, took, __ATOMIC_RELAXED);
	return true;
}

static bool slots_make(void)
{
	uint32_t total = 0;
	for (int i = 0; i < 3; i++) {
		XsdkTexture t;
		if (!NT_SUCCESS(xsdk_texture_init(&t, XSDK_FORMAT_R8, i ? WIDTH_MAX / 2 : WIDTH_MAX, i ? HEIGHT_MAX / 2 : HEIGHT_MAX, 1,
				false)))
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

static void slots_free(void)
{
	for (int i = 0; i < SLOTS; i++) {
		if (slot_memory[i])
			xsdk_gpu_free(slot_memory[i]);
		slot_memory[i] = NULL;
	}
	memset(slots, 0, sizeof slots);
}

static bool shaders_make(void)
{
	static bool done;
	if (done)
		return true;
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
	done = true;
	return true;
}

bool video_prepare(int buffers, uint32_t width, uint32_t height, char *why, size_t why_bytes)
{
	if (made)
		return true;
	shows_after = (double)(buffers < 2 ? 1 : buffers - 1) / 59.94;
	screen_w = width;
	screen_h = height;
	if (!shaders_make()) {
		snprintf(why, why_bytes, "The picture's shaders didn't load.");
		return false;
	}
	if (!slots_make()) {
		slots_free();
		snprintf(why, why_bytes, "There isn't memory enough for the pictures.");
		return false;
	}
	made = true;
	av_log_set_callback(ffmpeg_said);
	memset(&pacing, 0, sizeof pacing);
	return true;
}

bool video_prepared(void)
{
	return made;
}

void video_unprepare(void)
{
	if (!made)
		return;
	(void)xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
	slots_free();
	made = false;
}

// ---- the player

Player *video_start(const char *path, const char *language)
{
	__atomic_store_n(&placing, 1, __ATOMIC_RELAXED);
	const PlayerScreen screen = { keep_picture, NULL, SLOTS };
	Player *const player = player_open(path, language, &screen);
	return player;
}

// ---- closing

static pthread_t closer;
static int closing_state;
static bool close_reported;

static void *close_main(void *argument)
{
	player_close((Player *)argument);
	__atomic_store_n(&closing_state, 2, __ATOMIC_RELEASE);
	return NULL;
}

void video_stop(Player *player)
{
	if (!player || __atomic_load_n(&closing_state, __ATOMIC_ACQUIRE) == 1)
		return;
	__atomic_store_n(&closing_state, 1, __ATOMIC_RELEASE);
	close_reported = false;
	// The thread is made with the real function: it isn't one of the video's.
	if (__real_pthread_create(&closer, NULL, close_main, player) != 0) {
		close_main(player);
		closer = 0;
	}
}

bool video_closing(void)
{
	// Until video_finished has collected it: a close that ends between the two calls is still being closed.
	return __atomic_load_n(&closing_state, __ATOMIC_ACQUIRE) != 0;
}

bool video_finished(void)
{
	if (__atomic_load_n(&closing_state, __ATOMIC_ACQUIRE) != 2 || close_reported)
		return false;
	close_reported = true;
	if (closer)
		pthread_join(closer, NULL);
	closer = 0;
	__atomic_store_n(&closing_state, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&placing, 0, __ATOMIC_RELAXED);
	return true;
}

// ---- every refresh

// Slots off the screen, waiting for the graphics processor to be done with them.
static struct {
	int slot;
	uint32_t fence;
} leaving[SLOTS];
static int leaving_count, current = -1;
static uint32_t since;
static bool counting;
static Player *owner;

void video_forget_picture(void)
{
	// What was drawn is given back by the player's close; the fences are no longer needed.
	leaving_count = 0;
	current = -1;
	counting = false;
	owner = NULL;
}

PlayerState video_next(Player *player, uint32_t frame)
{
	if (owner != player) {
		video_forget_picture();
		owner = player;
	}
	for (int i = 0; i < leaving_count;) {
		if (xsdk_gpu_fence_done(leaving[i].fence)) {
			player_release(player, leaving[i].slot);
			leaving[i] = leaving[--leaving_count];
		} else {
			i++;
		}
	}
	const int slot = player_picture(player, shows_after);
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
		const uint32_t refreshes = screen.vblanks - since;
		if (counting && refreshes)
			pacing.held[refreshes < 5 ? refreshes - 1 : 4]++;
		since = screen.vblanks;
		counting = state == PLAYER_PLAYING && frame > 60;
	}
	if (state != PLAYER_PLAYING)
		counting = false;
	return state;
}

bool video_has_picture(void)
{
	return current >= 0;
}

void video_drawn(uint32_t frame, uint32_t took_us)
{
	(void)frame;
	if (took_us > pacing.draw_most_us)
		pacing.draw_most_us = took_us;
	pacing.draw_slow += took_us > SLOW_DRAW_US;
}

void video_pacing(VideoPacing *out)
{
	*out = pacing;
}

void video_pacing_reset(void)
{
	memset(&pacing, 0, sizeof pacing);
}

// ---- drawing

void video_draw(int size)
{
	if (current < 0)
		return;
	const Slot *const s = &slots[current];
	const float sw = (float)screen_w, sh = (float)screen_h;
	float width, height;
	if (size == VIDEO_STRETCH) {
		width = sw;
		height = sh;
	} else if (size == VIDEO_ORIGINAL) {
		height = (float)s->rows;
		width = height * s->shape;
		// Larger than the screen, it is shown to fit.
		if (width > sw || height > sh) {
			width = sw;
			height = width / s->shape;
			if (height > sh) {
				height = sh;
				width = height * s->shape;
			}
		}
	} else {
		width = sw;
		height = width / s->shape;
		const bool fill = size == VIDEO_FILL;
		if (fill ? height < sh : height > sh) {
			height = sh;
			width = height * s->shape;
		}
	}
	const float place[8] = { (float)(int)((sw - width) / 2), (float)(int)((sh - height) / 2), (float)(int)(width + 0.5f),
		(float)(int)(height + 0.5f), sw, sh, 0, 0 };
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
