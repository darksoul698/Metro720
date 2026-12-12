// Text from TrueType files, baked into an atlas and drawn as batches of textured quads (font.h).

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dash_shaders.h"
#include "font.h"
static float font_os_x = 1.0f, font_os_y = 1.0f;
#include "icons_data.h"
#include "stb_truetype.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

enum {
	MAX_GLYPHS = 1536,
	VERTEX_FLOATS = 8,
	VERTEX_BYTES = VERTEX_FLOATS * 4,
	GLYPH_VERTEX_BYTES = 4 * VERTEX_BYTES,
	GLYPH_INDEX_BYTES = 6 * 2,
	FRAME_BUFFERS = 3,
	LATIN_FIRST = 160,
	LATIN_COUNT = 96,
	ASCII_FIRST = 32,
	ASCII_COUNT = 95,
	EXTRA_COUNT = 9,
	CYR_FIRST = 0x400,
	CYR_COUNT = 256,
	MAX_FONT_FILE = 512 * 1024,
};

// Punctuation the game names use beyond Latin-1: en and em dash, curly quotes, ellipsis, trademark, euro.
static const int extra_points[EXTRA_COUNT] = { 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026, 0x2122, 0x20AC };

typedef struct {
	float pixels;
	// The line box's height: the baseline sits at 0.8 of it from the top.
	int cell_height;
	bool latin, cyrillic;
	stbtt_packedchar ascii[ASCII_COUNT];
	stbtt_packedchar latin_chars[LATIN_COUNT];
	stbtt_packedchar extra[EXTRA_COUNT];
	stbtt_packedchar cyr_chars[CYR_COUNT];
} Face;
// Whether game:\\fonts\\cyr.ttf was there to bake the Cyrillic letters from.
static bool cyrillic_baked;

static Face faces[FONT_COUNT] = {
	[FONT_SMALL] = { .pixels = 18.0f, .cell_height = 20, .latin = true, .cyrillic = true },
	[FONT_MEDIUM] = { .pixels = 30.0f, .cell_height = 40, .latin = true, .cyrillic = true },
	[FONT_TAB] = { .pixels = 36.0f, .cell_height = 40 },
	[FONT_TITLE] = { .pixels = 58.0f, .cell_height = 60 },
};

static const float FONT_BAKE_SCALE = 1.5f;
static bool ready;
static int atlas_w, atlas_h;
static XsdkTexture atlas;
static XsdkSamplerState sampler;
static XsdkShader vertex_shader, pixel_shader;
static XsdkBlendState blend;
static volatile uint32_t *vertex_memory;
static volatile uint32_t *index_memory;

// The frame's queued glyphs, four vertices each: position, colour, then atlas coordinates.
static float queued[MAX_GLYPHS * 4 * VERTEX_FLOATS];
static uint32_t queued_count;
static uint32_t flushed_count;
static uint32_t frame_number;
static uint32_t buffer_index;
static uint32_t screen_w, screen_h;
static bool overflow_logged;

static uint8_t *read_file(const char *path, size_t *size)
{
	const int fd = open(path, O_RDONLY);
	if (fd < 0)
		return NULL;
	struct stat info;
	if (fstat(fd, &info) != 0 || info.st_size < 1000 || info.st_size > MAX_FONT_FILE) {
		close(fd);
		return NULL;
	}
	uint8_t *const data = malloc((size_t)info.st_size);
	const bool ok = data && read(fd, data, (size_t)info.st_size) == info.st_size;
	close(fd);
	if (!ok) {
		free(data);
		return NULL;
	}
	*size = (size_t)info.st_size;
	return data;
}

// ---- icons: the dashboard's SVG icons, turned into RGBA cells by make_icons.py (icons_data.c) and copied into the rows
// below the glyphs, one cell each; the single-colour ones are white with alpha, so the colour they're drawn in tints them

enum {
	ICON_CELL = ICON_DATA_CELL,
	ICON_DESIGN = 64,
	ICON_MARGIN = (ICON_CELL - ICON_DESIGN) / 2,
	// Two rows of cells, 46 to a row of the 4096 wide texture; the last two of the second are the glow's.
	ICON_PER_ROW = 4096 / ICON_CELL,
	ICON_ROW_PITCH = ICON_CELL + 8,
	ICON_ROWS = 2 * ICON_ROW_PITCH + 4,
	GLOW_EDGE = ICON_PER_ROW - 2,
	GLOW_CORNER = ICON_PER_ROW - 1,
};

_Static_assert((int)ICON_COUNT == (int)ICON_DATA_COUNT,"font.h's icons and make_icons.py's don't match");
// Bakes the faces into one atlas bitmap of w by h; false if they don't fit.
static bool bake(uint8_t *bitmap, int w, int h, const uint8_t *regular, const uint8_t *light, const uint8_t *cyrillic)
{
	memset(bitmap, 0, (size_t)w * (size_t)h);
	stbtt_pack_context context;
	// The glyphs take the rows above the icons'.
	if (!stbtt_PackBegin(&context, bitmap, w, h - ICON_ROWS, w, 1, NULL))
		return false;
	bool ok = true;
	for (int f = 0; f < FONT_COUNT && ok; f++) {
		Face *const face = &faces[f];
		const uint8_t *const data = f == FONT_TAB || f == FONT_TITLE ? light : regular;
		const float baked_px = face->pixels * FONT_BAKE_SCALE;
		const unsigned ov = (f == FONT_SMALL) ? 2u : 1u;
		stbtt_PackSetOversampling(&context, ov, ov);
		stbtt_pack_range ranges[3];
		memset(ranges, 0, sizeof ranges);
		ranges[0] = (stbtt_pack_range){ .font_size = baked_px, .first_unicode_codepoint_in_range = ASCII_FIRST,
			.num_chars = ASCII_COUNT, .chardata_for_range = face->ascii };
		int ranges_used = 1;
		if (face->latin) {
			ranges[1] = (stbtt_pack_range){ .font_size = baked_px, .first_unicode_codepoint_in_range = LATIN_FIRST,
				.num_chars = LATIN_COUNT, .chardata_for_range = face->latin_chars };
			ranges[2] = (stbtt_pack_range){ .font_size = baked_px, .array_of_unicode_codepoints = (int *)extra_points,
				.num_chars = EXTRA_COUNT, .chardata_for_range = face->extra };
			ranges_used = 3;
		}
		ok = stbtt_PackFontRanges(&context, data, 0, ranges, ranges_used) != 0;
		if (ok && face->cyrillic && cyrillic) {
			stbtt_pack_range cyr = { .font_size = baked_px, .first_unicode_codepoint_in_range = CYR_FIRST, .num_chars = CYR_COUNT,
				.chardata_for_range = face->cyr_chars };
			ok = stbtt_PackFontRanges(&context, cyrillic, 0, &cyr, 1) != 0;
		}
	}
	stbtt_PackEnd(&context);
	return ok;
}

static void write_gpu(volatile uint32_t *memory, const void *data, uint32_t size_bytes)
{
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, (const uint8_t *)data + i * 4, 4);
		memory[i] = word;
	}
	xsdk_gpu_invalidate(xsdk_gpu_address(memory), size_bytes);
}

// The atlas's texels, from font_prepare until font_init has them in the texture.
static uint32_t *atlas_texels;

bool font_prepare(void)
{
	// Tried once: a missing file is said once.
	static bool tried;
	if (tried)
		return atlas_texels != NULL;
	tried = true;
	size_t regular_bytes = 0, light_bytes = 0;
	uint8_t *const regular = read_file("game:/fonts/selawk.ttf", &regular_bytes);
	uint8_t *const light = read_file("game:/fonts/selawkl.ttf", &light_bytes);
	size_t cyrillic_bytes = 0;
	uint8_t *const cyrillic = read_file("game:/fonts/cyr.ttf", &cyrillic_bytes);
	if (!regular || !light) {
		xsdk_log_write("font: game:\\fonts\\selawk.ttf or selawkl.ttf is missing; using the built-in font");
		free(regular);
		free(light);
		return false;
	}
	// The taller one if the glyphs don't fit above the icons' rows in the other.
	static const int sizes[2][2] = { { 4096, 1024 }, { 4096, 2048 } };
	_Static_assert((int)ICON_COUNT <= 2 * ICON_PER_ROW - 2, "the icons don't fit their two rows");
	uint8_t *bitmap = NULL;
	for (int s = 0; s < 2 && !bitmap; s++) {
		uint8_t *const attempt = malloc((size_t)sizes[s][0] * (size_t)sizes[s][1]);
		if (attempt && bake(attempt, sizes[s][0], sizes[s][1], regular, light, cyrillic)) {
			bitmap = attempt;
			atlas_w = sizes[s][0];
			atlas_h = sizes[s][1];
		} else {
			free(attempt);
		}
	}
	cyrillic_baked = cyrillic != NULL;
	free(regular);
	free(light);
	free(cyrillic);
	if (!bitmap) {
		xsdk_log_write("font: the glyphs don't fit the atlas");
		return false;
	}
	xsdk_log_write("font: baked into a %dx%d atlas", atlas_w, atlas_h);

	uint32_t *const texels = malloc((size_t)atlas_w * (size_t)atlas_h * 4);
	if (!texels) {
		free(bitmap);
		xsdk_log_write("font: no memory for the atlas");
		return false;
	}
	for (size_t i = 0; i < (size_t)atlas_w * (size_t)atlas_h; i++)
		texels[i] = (uint32_t)bitmap[i] << 24 | 0x00FFFFFF;
	// The icons' own cells, with their colours, over the rows reserved for them.
	for (int icon = 0; icon < ICON_COUNT; icon++) {
		for (int y = 0; y < ICON_CELL; y++) {
			for (int x = 0; x < ICON_CELL; x++) {
				const unsigned char *p = &dash_icon_pixels[icon][((size_t)y * ICON_CELL + (size_t)x) * 4];
				texels[(size_t)(atlas_h - ICON_ROWS + 2 + icon / ICON_PER_ROW * ICON_ROW_PITCH + y) * (size_t)atlas_w +
					(size_t)(icon % ICON_PER_ROW * ICON_CELL + x)] =
					(uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
			}
		}
	}
	// The two glow cells after the icons: an edge, whose alpha falls from 1 at its left side to 0 at its right, and a corner,
	// whose alpha falls from 1 at its top-left corner outward in a quarter circle. Both fall as (1 - s) squared.
	for (int cell = 0; cell < 2; cell++) {
		for (int y = 0; y < ICON_CELL; y++) {
			for (int x = 0; x < ICON_CELL; x++) {
				const float sx = (float)x / (ICON_CELL - 1), sy = (float)y / (ICON_CELL - 1);
				float s = cell == 0 ? sx : sqrtf(sx * sx + sy * sy);
				s = s > 1.0f ? 1.0f : s;
				const float a = (1.0f - s) * (1.0f - s);
				texels[(size_t)(atlas_h - ICON_ROWS + 2 + ICON_ROW_PITCH + y) * (size_t)atlas_w +
					(size_t)((GLOW_EDGE + cell) * ICON_CELL + x)] =
					(uint32_t)(a * 255.0f + 0.5f) << 24 | 0x00FFFFFF;
			}
		}
	}
	free(bitmap);
	atlas_texels = texels;
	return true;
}

bool font_init(void)
{
	if (!font_prepare())
		return false;
	NTSTATUS status = xsdk_texture_create(&atlas, XSDK_FORMAT_A8R8G8B8, (uint32_t)atlas_w, (uint32_t)atlas_h, 1, true);
	if (NT_SUCCESS(status)) {
		xsdk_texture_upload(&atlas, 0, atlas_texels, (uint32_t)atlas_w * 4);
		xsdk_gpu_invalidate(atlas.address, atlas.size_bytes);
	}
	free(atlas_texels);
	atlas_texels = NULL;
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("font: no memory for the atlas texture: 0x%08X", (unsigned)status);
		return false;
	}

	const XsdkSampler sample = { .mag_filter = XSDK_FILTER_LINEAR, .min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_POINT, .address_u = XSDK_ADDRESS_CLAMP, .address_v = XSDK_ADDRESS_CLAMP };
	xsdk_texture_sampler_state(&sampler, &sample);

	status = xsdk_shader_load(&vertex_shader, font_vert.container, font_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&pixel_shader, font_frag.container, font_frag.container_bytes);
	static const XsdkVertexElement layout[] = {
		{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 0 },
		{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 8 },
		{ .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 24 },
	};
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&vertex_shader, layout, 3, (const uint32_t[]){ VERTEX_BYTES });
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("font: loading the shaders failed: 0x%08X", (unsigned)status);
		xsdk_texture_free(&atlas);
		return false;
	}
	vertex_memory = xsdk_gpu_alloc(FRAME_BUFFERS * MAX_GLYPHS * GLYPH_VERTEX_BYTES);
	index_memory = xsdk_gpu_alloc(MAX_GLYPHS * GLYPH_INDEX_BYTES);
	if (!vertex_memory || !index_memory) {
		xsdk_log_write("font: xsdk_gpu_alloc failed");
		xsdk_texture_free(&atlas);
		return false;
	}
	// Two triangles a glyph, over its four vertices.
	static uint16_t indices[MAX_GLYPHS * 6];
	for (uint32_t g = 0; g < MAX_GLYPHS; g++) {
		const uint16_t b = (uint16_t)(g * 4);
		const uint16_t quad[6] = { b, (uint16_t)(b + 1), (uint16_t)(b + 2), (uint16_t)(b + 2), (uint16_t)(b + 1),
			(uint16_t)(b + 3) };
		memcpy(&indices[g * 6], quad, sizeof quad);
	}
	write_gpu(index_memory, indices, sizeof indices);

	const XsdkBlend over = { .color_source = XSDK_BLEND_SRC_ALPHA, .color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.color_op = XSDK_BLEND_OP_ADD, .alpha_source = XSDK_BLEND_ONE, .alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.alpha_op = XSDK_BLEND_OP_ADD, .write_mask = XSDK_WRITE_ALL };
	xsdk_gpu_blend_state(&blend, &over);
	ready = true;
	return true;
}

void font_close(void)
{
	if (!ready)
		return;
	ready = false;
	(void)xsdk_gpu_wait(xsdk_gpu_fence(), 1000);
	xsdk_texture_free(&atlas);
	xsdk_gpu_free(vertex_memory);
	xsdk_gpu_free(index_memory);
}

bool font_ready(void)
{
	return ready;
}

void font_begin_frame(uint32_t width, uint32_t height)
{
	screen_w = width;
	screen_h = height;
	queued_count = 0;
	flushed_count = 0;
	buffer_index = frame_number++ % FRAME_BUFFERS;
}

// The next code point of a UTF-8 string, 0xFFFD for a malformed byte.
static uint32_t next_point(const char **text)
{
	const uint8_t *p = (const uint8_t *)*text;
	uint32_t c = *p++;
	if (c >= 0xF0 && p[0] && p[1] && p[2]) {
		c = (c & 0x07) << 18 | (uint32_t)(p[0] & 0x3F) << 12 | (uint32_t)(p[1] & 0x3F) << 6 | (p[2] & 0x3F);
		p += 3;
	} else if (c >= 0xE0 && c < 0xF0 && p[0] && p[1]) {
		c = (c & 0x0F) << 12 | (uint32_t)(p[0] & 0x3F) << 6 | (p[1] & 0x3F);
		p += 2;
	} else if (c >= 0xC0 && c < 0xE0 && p[0]) {
		c = (c & 0x1F) << 6 | (p[0] & 0x3F);
		p += 1;
	} else if (c >= 0x80) {
		c = 0xFFFD;
	}
	*text = (const char *)p;
	return c;
}

// The packed glyph for a code point in the face, with the array it's in and its index there; '?' for one it lacks.
static const stbtt_packedchar *find_glyph(const Face *face, uint32_t point, const stbtt_packedchar **array, int *index)
{
	if (point >= ASCII_FIRST && point < ASCII_FIRST + ASCII_COUNT) {
		*array = face->ascii;
		*index = (int)(point - ASCII_FIRST);
		return &face->ascii[*index];
	}
	if (face->latin && point >= LATIN_FIRST && point < LATIN_FIRST + LATIN_COUNT) {
		*array = face->latin_chars;
		*index = (int)(point - LATIN_FIRST);
		return &face->latin_chars[*index];
	}
	if (face->cyrillic && cyrillic_baked && point >= CYR_FIRST && point < CYR_FIRST + CYR_COUNT && face->cyr_chars[point - CYR_FIRST].xadvance > 0.0f) {
		*array = face->cyr_chars;
		*index = (int)(point - CYR_FIRST);
		return &face->cyr_chars[*index];
	}
	if (face->latin) {
		for (int i = 0; i < EXTRA_COUNT; i++) {
			if ((uint32_t)extra_points[i] == point) {
				*array = face->extra;
				*index = i;
				return &face->extra[i];
			}
		}
	}
	*array = face->ascii;
	*index = '?' - ASCII_FIRST;
	return &face->ascii['?' - ASCII_FIRST];
}

int32_t font_width_scaled(int font, float scale, const char *utf8)
{
	const Face *const face = &faces[font];
	float width = 0.0f;
	while (*utf8) {
		const stbtt_packedchar *array;
		int index;
		const stbtt_packedchar *glyph = find_glyph(face, next_point(&utf8), &array, &index);
		width += glyph->xadvance * (scale / FONT_BAKE_SCALE);
	}
	return (int32_t)(width + 0.5f);
}

int32_t font_width(int font, const char *utf8)
{
	return font_width_scaled(font, 1.0f, utf8);
}

void font_draw_scaled(int32_t x, int32_t baseline, int font, float scale, uint32_t argb, const char *utf8)
{
	const Face *const face = &faces[font];
	const float base = (float)baseline;
	const float r = (float)(argb >> 16 & 0xFF) / 255.0f;
	const float g = (float)(argb >> 8 & 0xFF) / 255.0f;
	const float b = (float)(argb & 0xFF) / 255.0f;
	const float a = (float)(argb >> 24) / 255.0f;
	float pen = (float)x;
	while (*utf8) {
		const stbtt_packedchar *array;
		int index;
		(void)find_glyph(face, next_point(&utf8), &array, &index);
		float xpos = 0.0f, ypos = 0.0f;
		stbtt_aligned_quad q;
		const float ds = scale / FONT_BAKE_SCALE;
		stbtt_GetPackedQuad(array, atlas_w, atlas_h, index, &xpos, &ypos, &q, 0);
		if (q.x1 > q.x0 && q.y1 > q.y0) {
			if (queued_count >= MAX_GLYPHS) {
				if (!overflow_logged)
					xsdk_log_write("font: more than %d glyphs in a frame; the rest are dropped", MAX_GLYPHS);
				overflow_logged = true;
				return;
			}
			// Half a pixel up and left, as xsdk puts pixel centres where D3D9 does.
			const float x0 = pen + q.x0 * ds - 0.5f, x1 = pen + q.x1 * ds - 0.5f;
			const float y0 = base + q.y0 * ds - 0.5f, y1 = base + q.y1 * ds - 0.5f;
			const float corners[4][4] = { { x0, y0, q.s0, q.t0 }, { x1, y0, q.s1, q.t0 }, { x0, y1, q.s0, q.t1 },
				{ x1, y1, q.s1, q.t1 } };
			float *v = &queued[queued_count * 4 * VERTEX_FLOATS];
			for (int c = 0; c < 4; c++) {
				v[0] = corners[c][0];
				v[1] = corners[c][1];
				v[2] = r;
				v[3] = g;
				v[4] = b;
				v[5] = a;
				v[6] = corners[c][2];
				v[7] = corners[c][3];
				v += VERTEX_FLOATS;
			}
			queued_count++;
		}
		pen += xpos * ds;
	}
}

void font_draw(int32_t x, int32_t y, int font, uint32_t argb, const char *utf8)
{
	// The line box's baseline sits at 0.8 of its height.
	font_draw_scaled(x, y + (int32_t)((float)faces[font].cell_height * 0.8f), font, 1.0f, argb, utf8);
}
// Queues one textured rectangle of the atlas: corners in pixels, texels in the atlas, colour.
static void push_quad(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, uint32_t argb)
{
	if (queued_count >= MAX_GLYPHS)
		return;
	const float r = (float)(argb >> 16 & 0xFF) / 255.0f, g = (float)(argb >> 8 & 0xFF) / 255.0f,
		b = (float)(argb & 0xFF) / 255.0f, a = (float)(argb >> 24) / 255.0f;
	const float corners[4][4] = { { x0, y0, s0, t0 }, { x1, y0, s1, t0 }, { x0, y1, s0, t1 }, { x1, y1, s1, t1 } };
	float *v = &queued[queued_count * 4 * VERTEX_FLOATS];
	for (int c = 0; c < 4; c++) {
		v[0] = corners[c][0] - 0.5f;
		v[1] = corners[c][1] - 0.5f;
		v[2] = r;
		v[3] = g;
		v[4] = b;
		v[5] = a;
		v[6] = corners[c][2];
		v[7] = corners[c][3];
		v += VERTEX_FLOATS;
	}
	queued_count++;
}

void font_icon(int icon, int32_t x, int32_t y, int32_t width, int32_t height, uint32_t argb)
{
	if (!ready || icon < 0 || icon >= ICON_COUNT)
		return;
	// The shape fills the 64x64 design square of its cell; stretched to width by height, it takes that rectangle.
	const float sx = (float)width / ICON_DESIGN, sy = (float)height / ICON_DESIGN;
	const float x0 = (float)x - ICON_MARGIN * sx, y0 = (float)y - ICON_MARGIN * sy;
	const float x1 = x0 + ICON_CELL * sx, y1 = y0 + ICON_CELL * sy;
	const float top = (float)(atlas_h - ICON_ROWS + 2 + icon / ICON_PER_ROW * ICON_ROW_PITCH);
	const float t0 = top / (float)atlas_h, t1 = (top + ICON_CELL) / (float)atlas_h;
	const float s0 = (float)(icon % ICON_PER_ROW * ICON_CELL) / (float)atlas_w;
	// A texel in from each edge of the cell, so linear filtering at the edge never reaches the cell beside it: the glow's
	// cell follows the last icon, and showed as a thin line there.
	const float inset_s = 1.0f / (float)atlas_w, inset_t = 1.0f / (float)atlas_h;
	push_quad(x0 + sx, y0 + sy, x1 - sx, y1 - sy, s0 + inset_s, t0 + inset_t,
		s0 + (float)ICON_CELL / (float)atlas_w - inset_s, t1 - inset_t, argb);
}

// Queues a quad with each corner's position and atlas coordinates given.
static void push_corners(const float p[4][2], const float uv[4][2], uint32_t argb)
{
	if (queued_count >= MAX_GLYPHS)
		return;
	const float r = (float)(argb >> 16 & 0xFF) / 255.0f, g = (float)(argb >> 8 & 0xFF) / 255.0f,
		b = (float)(argb & 0xFF) / 255.0f, a = (float)(argb >> 24) / 255.0f;
	float *v = &queued[queued_count * 4 * VERTEX_FLOATS];
	for (int c = 0; c < 4; c++) {
		v[0] = p[c][0] - 0.5f;
		v[1] = p[c][1] - 0.5f;
		v[2] = r;
		v[3] = g;
		v[4] = b;
		v[5] = a;
		v[6] = uv[c][0];
		v[7] = uv[c][1];
		v += VERTEX_FLOATS;
	}
	queued_count++;
}

void font_glow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, uint32_t argb)
{
	if (!ready || radius <= 0 || w <= 0 || h <= 0 || !(argb >> 24))
		return;
	const float top = (float)(atlas_h - ICON_ROWS + 2 + ICON_ROW_PITCH);
	// The atlas coordinates of the point g texels along a cell, across and down, 0 to ICON_CELL - 1.
	#define GLOW_S(cell, g) (((float)((cell) * ICON_CELL) + (float)(g) + 0.5f) / (float)atlas_w)
	#define GLOW_T(g) ((top + (float)(g) + 0.5f) / (float)atlas_h)
	const int in = 0, out = ICON_CELL - 1, mid = ICON_CELL / 2;
	const int edge = GLOW_EDGE, corner = GLOW_CORNER;
	const float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h, fr = (float)radius;
	// Sides: the cell's alpha runs outward along its width, so each corner of a side gets the inner or the outer end.
	{
		const float p[4][2] = { { fx, fy - fr }, { fx + fw, fy - fr }, { fx, fy }, { fx + fw, fy } };
		const float uv[4][2] = { { GLOW_S(edge, out), GLOW_T(mid) }, { GLOW_S(edge, out), GLOW_T(mid) },
			{ GLOW_S(edge, in), GLOW_T(mid) }, { GLOW_S(edge, in), GLOW_T(mid) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx, fy + fh }, { fx + fw, fy + fh }, { fx, fy + fh + fr }, { fx + fw, fy + fh + fr } };
		const float uv[4][2] = { { GLOW_S(edge, in), GLOW_T(mid) }, { GLOW_S(edge, in), GLOW_T(mid) },
			{ GLOW_S(edge, out), GLOW_T(mid) }, { GLOW_S(edge, out), GLOW_T(mid) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx - fr, fy }, { fx, fy }, { fx - fr, fy + fh }, { fx, fy + fh } };
		const float uv[4][2] = { { GLOW_S(edge, out), GLOW_T(mid) }, { GLOW_S(edge, in), GLOW_T(mid) },
			{ GLOW_S(edge, out), GLOW_T(mid) }, { GLOW_S(edge, in), GLOW_T(mid) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx + fw, fy }, { fx + fw + fr, fy }, { fx + fw, fy + fh }, { fx + fw + fr, fy + fh } };
		const float uv[4][2] = { { GLOW_S(edge, in), GLOW_T(mid) }, { GLOW_S(edge, out), GLOW_T(mid) },
			{ GLOW_S(edge, in), GLOW_T(mid) }, { GLOW_S(edge, out), GLOW_T(mid) } };
		push_corners(p, uv, argb);
	}
	// Corners: the cell's alpha runs outward from its top-left, so each corner's inner point takes (0, 0).
	{
		const float p[4][2] = { { fx - fr, fy - fr }, { fx, fy - fr }, { fx - fr, fy }, { fx, fy } };
		const float uv[4][2] = { { GLOW_S(corner, out), GLOW_T(out) }, { GLOW_S(corner, in), GLOW_T(out) },
			{ GLOW_S(corner, out), GLOW_T(in) }, { GLOW_S(corner, in), GLOW_T(in) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx + fw, fy - fr }, { fx + fw + fr, fy - fr }, { fx + fw, fy }, { fx + fw + fr, fy } };
		const float uv[4][2] = { { GLOW_S(corner, in), GLOW_T(out) }, { GLOW_S(corner, out), GLOW_T(out) },
			{ GLOW_S(corner, in), GLOW_T(in) }, { GLOW_S(corner, out), GLOW_T(in) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx - fr, fy + fh }, { fx, fy + fh }, { fx - fr, fy + fh + fr }, { fx, fy + fh + fr } };
		const float uv[4][2] = { { GLOW_S(corner, out), GLOW_T(in) }, { GLOW_S(corner, in), GLOW_T(in) },
			{ GLOW_S(corner, out), GLOW_T(out) }, { GLOW_S(corner, in), GLOW_T(out) } };
		push_corners(p, uv, argb);
	}
	{
		const float p[4][2] = { { fx + fw, fy + fh }, { fx + fw + fr, fy + fh }, { fx + fw, fy + fh + fr },
			{ fx + fw + fr, fy + fh + fr } };
		const float uv[4][2] = { { GLOW_S(corner, in), GLOW_T(in) }, { GLOW_S(corner, out), GLOW_T(in) },
			{ GLOW_S(corner, in), GLOW_T(out) }, { GLOW_S(corner, out), GLOW_T(out) } };
		push_corners(p, uv, argb);
	}
	#undef GLOW_S
	#undef GLOW_T
}
void font_flush(void)
{
	if (!ready || queued_count == flushed_count)
		return;
	const uint32_t first = flushed_count;
	const uint32_t count = queued_count - first;
	volatile uint32_t *const buffer = vertex_memory + (size_t)buffer_index * MAX_GLYPHS * GLYPH_VERTEX_BYTES / 4;
	// Only this flush's glyphs are written, after the ones before them.
	write_gpu(buffer + (size_t)first * GLYPH_VERTEX_BYTES / 4, &queued[first * 4 * VERTEX_FLOATS],
		count * GLYPH_VERTEX_BYTES);
	xsdk_gpu_set_shaders(&vertex_shader, &pixel_shader);
	xsdk_built_shader_set_literals(&font_vert);
	xsdk_built_shader_set_literals(&font_frag);
	const float screen[4] = { (float)screen_w, (float)screen_h, font_os_x, font_os_y };
	xsdk_gpu_set_vertex_constants(FONT_VERT_PUSH, screen, FONT_VERT_PUSH_REGISTERS);
	xsdk_gpu_set_texture(FONT_FRAG_SAMPLER_0_0, &atlas, &sampler);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(buffer), MAX_GLYPHS * GLYPH_VERTEX_BYTES);
	xsdk_gpu_set_blend(&blend);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, xsdk_gpu_address(index_memory) + first * GLYPH_INDEX_BYTES,
		count * 6, false);
	flushed_count = queued_count;
}

void font_set_overscan(float sx, float sy)
{
	if (sx == font_os_x && sy == font_os_y)
		return;
	font_flush();
	font_os_x = sx;
	font_os_y = sy;
}
