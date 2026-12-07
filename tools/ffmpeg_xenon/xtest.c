// Every Xbox 360 routine against FFmpeg's C, on random pictures: the same bytes, or it fails. Run on a PowerPC emulator.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libavutil/mem_internal.h"
#include "libavcodec/h264chroma.h"
#include "libavcodec/h264dec.h"
#include "libavcodec/h264dsp.h"
#include "libavcodec/h264qpel.h"

extern int ff_h264_xenon_off;

static uint32_t seed = 12345;
static uint32_t rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

enum { W = 64, H = 64, SIZE = W * H };

static DECLARE_ALIGNED(16, uint8_t, before)[SIZE];
static DECLARE_ALIGNED(16, uint8_t, ref)[SIZE];
static DECLARE_ALIGNED(16, uint8_t, mine)[SIZE];
static DECLARE_ALIGNED(16, uint8_t, source)[SIZE];

static int failures, checks;

// Pictures of different characters: noise, extremes, and smooth ones near an edge (which the edge filters act on).
static void fill(uint8_t *p, int kind)
{
	const int base = rnd() % 256, spread = 1 + rnd() % 12;
	for (int i = 0; i < SIZE; i++) {
		if (kind == 0)
			p[i] = rnd();
		else if (kind == 1)
			p[i] = rnd() & 1 ? 255 : 0;
		else {
			int v = base + (int)(rnd() % (2 * spread)) - spread + ((i % W) / 24 + i / W / 24) * (int)(rnd() % 3);
			p[i] = v < 0 ? 0 : v > 255 ? 255 : v;
		}
	}
}

static void compare(const char *what, int a, int b)
{
	checks++;
	if (memcmp(ref, mine, SIZE)) {
		int at = 0;
		while (ref[at] == mine[at])
			at++;
		if (failures++ < 25)
			printf("FAILED %s %d %d: first difference at x %d y %d: C %d, ours %d\n", what, a, b, at % W, at / W, ref[at], mine[at]);
	}
}

#define BOTH(call_c, call_x, what, a, b)     \
	do {                                     \
		memcpy(ref, before, SIZE);           \
		memcpy(mine, before, SIZE);          \
		{ uint8_t *d = ref; call_c; }        \
		{ uint8_t *d = mine; call_x; }       \
		compare(what, a, b);                 \
	} while (0)

int main(void)
{
	H264DSPContext dc, dx;
	H264QpelContext qc, qx;
	H264ChromaContext cc, cx;
	memset(&qc, 0, sizeof qc);
	memset(&qx, 0, sizeof qx);
	ff_h264_xenon_off = 1;
	ff_h264dsp_init(&dc, 8, 1);
	ff_h264qpel_init(&qc, 8);
	ff_h264chroma_init(&cc, 8);
	ff_h264_xenon_off = 0;
	ff_h264dsp_init(&dx, 8, 1);
	ff_h264qpel_init(&qx, 8);
	ff_h264chroma_init(&cx, 8);

	int replaced = 0;
	for (int size = 0; size < 2; size++)
		for (int i = 0; i < 16; i++)
			replaced += (qc.put_h264_qpel_pixels_tab[size][i] != qx.put_h264_qpel_pixels_tab[size][i]) +
				(qc.avg_h264_qpel_pixels_tab[size][i] != qx.avg_h264_qpel_pixels_tab[size][i]);
	replaced += (dc.idct_add != dx.idct_add) + (dc.idct8_add != dx.idct8_add) + (dc.v_loop_filter_luma != dx.v_loop_filter_luma) +
		(dc.h_loop_filter_chroma != dx.h_loop_filter_chroma) + (cc.put_h264_chroma_pixels_tab[0] != cx.put_h264_chroma_pixels_tab[0]);
	printf("routines replaced: %d of 69\n", replaced);
	if (replaced != 69)
		return 1;

	// motion compensation
	for (int round = 0; round < 60; round++) {
		fill(source, round % 3);
		fill(before, (round + 1) % 3);
		for (int size = 0; size < 2; size++) {
			const int n = size ? 8 : 16;
			for (int i = 0; i < 16; i++) {
				const int dst = 16 * W + 16 + (size ? 8 * (rnd() & 1) : 0);
				const int src = 16 * W + 16 + rnd() % 16;
				BOTH(qc.put_h264_qpel_pixels_tab[size][i](d + dst, source + src, W),
					qx.put_h264_qpel_pixels_tab[size][i](d + dst, source + src, W), "put qpel", n, i);
				BOTH(qc.avg_h264_qpel_pixels_tab[size][i](d + dst, source + src, W),
					qx.avg_h264_qpel_pixels_tab[size][i](d + dst, source + src, W), "avg qpel", n, i);
			}
		}
		for (int size = 0; size < 2; size++) {
			const int n = size ? 4 : 8;
			for (int y = 0; y < 8; y++)
				for (int x = 0; x < 8; x++) {
					const int dst = 16 * W + 16 + n * (rnd() % (16 / n));
					const int src = 16 * W + 16 + rnd() % 16;
					const int h = 2 << (rnd() % 4);
					BOTH(cc.put_h264_chroma_pixels_tab[size](d + dst, source + src, W, h, x, y),
						cx.put_h264_chroma_pixels_tab[size](d + dst, source + src, W, h, x, y), "put chroma", n, y * 8 + x);
					BOTH(cc.avg_h264_chroma_pixels_tab[size](d + dst, source + src, W, h, x, y),
						cx.avg_h264_chroma_pixels_tab[size](d + dst, source + src, W, h, x, y), "avg chroma", n, y * 8 + x);
				}
		}
	}
	printf("motion compensation: %d checks, %d failures\n", checks, failures);

	// edge filters
	for (int round = 0; round < 40000; round++) {
		fill(before, round % 5 ? 2 : round % 3);
		const int alpha = round % 7 ? rnd() % 80 : rnd() % 256, beta = rnd() % 19;
		int8_t tc0[4];
		for (int i = 0; i < 4; i++)
			tc0[i] = (int)(rnd() % (round % 3 ? 8 : 27)) - 1;
		if (round % 11 == 0)
			tc0[0] = tc0[1] = tc0[2] = tc0[3] = -1;
		int8_t tcc[4];
		for (int i = 0; i < 4; i++)
			tcc[i] = tc0[i] + 1;
		const int row = (16 + rnd() % 8) * W;
		const int l16 = row + 16 + 16 * (rnd() & 1), l4 = row + 16 + 4 * (rnd() % 6), c8 = row + 16 + 8 * (rnd() % 3);
		BOTH(dc.v_loop_filter_luma(d + l16, W, alpha, beta, tc0), dx.v_loop_filter_luma(d + l16, W, alpha, beta, tc0), "v luma", alpha, beta);
		BOTH(dc.h_loop_filter_luma(d + l4, W, alpha, beta, tc0), dx.h_loop_filter_luma(d + l4, W, alpha, beta, tc0), "h luma", alpha, beta);
		BOTH(dc.v_loop_filter_luma_intra(d + l16, W, alpha, beta), dx.v_loop_filter_luma_intra(d + l16, W, alpha, beta), "v luma intra", alpha, beta);
		BOTH(dc.h_loop_filter_luma_intra(d + l4, W, alpha, beta), dx.h_loop_filter_luma_intra(d + l4, W, alpha, beta), "h luma intra", alpha, beta);
		BOTH(dc.v_loop_filter_chroma(d + c8, W, alpha, beta, tcc), dx.v_loop_filter_chroma(d + c8, W, alpha, beta, tcc), "v chroma", alpha, beta);
		BOTH(dc.h_loop_filter_chroma(d + l4, W, alpha, beta, tcc), dx.h_loop_filter_chroma(d + l4, W, alpha, beta, tcc), "h chroma", alpha, beta);
		BOTH(dc.v_loop_filter_chroma_intra(d + c8, W, alpha, beta), dx.v_loop_filter_chroma_intra(d + c8, W, alpha, beta), "v chroma intra", alpha, beta);
		BOTH(dc.h_loop_filter_chroma_intra(d + l4, W, alpha, beta), dx.h_loop_filter_chroma_intra(d + l4, W, alpha, beta), "h chroma intra", alpha, beta);
	}
	printf("with the edge filters: %d checks, %d failures\n", checks, failures);

	// inverse transforms: coefficients as small as a stream's, and now and then large
	static DECLARE_ALIGNED(16, int16_t, coded)[16 * 48];
	static DECLARE_ALIGNED(16, int16_t, work)[2][16 * 48];
	for (int round = 0; round < 20000; round++) {
		fill(before, round % 3);
		const int range = round % 4 == 0 ? 1200 : 120;
		memset(coded, 0, sizeof coded);
		for (int i = 0; i < 64; i++)
			if (round % 3 == 0 || rnd() % 4 == 0)
				coded[i] = (int)(rnd() % (2 * range)) - range;
		const int at4 = (16 + rnd() % 8) * W + 16 + 4 * (rnd() % 8), at8 = (16 + rnd() % 8) * W + 16 + 8 * (rnd() % 4);
#define IDCT(name, at)                                                      \
	memcpy(work[0], coded, sizeof coded);                                   \
	memcpy(work[1], coded, sizeof coded);                                   \
	BOTH(dc.name(d + at, work[0], W), dx.name(d + at, work[1], W), #name, round, at);  \
	if (memcmp(work[0], work[1], sizeof coded) && failures++ < 25)          \
		printf("FAILED %s leaves other coefficients\n", #name);
		IDCT(idct_add, at4)
		IDCT(idct8_add, at8)
		IDCT(idct_dc_add, at4)
		IDCT(idct8_dc_add, at8)

		// a whole macroblock's worth, with which blocks have coefficients
		uint8_t nnz[15 * 8];
		int offsets[48];
		for (int i = 0; i < 48; i++)
			offsets[i] = (i % 16 % 4) * 4 + (i % 16 / 4) * 4 * W;
		for (int i = 0; i < 16; i++)
			offsets[i] = 4 * ((scan8[i] - scan8[0]) & 7) + 4 * W * ((scan8[i] - scan8[0]) >> 3);
		for (int i = 0; i < 16 * 48; i++)
			coded[i] = rnd() % 5 == 0 ? (int)(rnd() % 200) - 100 : 0;
		for (int i = 0; i < 15 * 8; i++)
			nnz[i] = rnd() % 3;
		const int mb = 16 * W + 16;
#define MANY(name)                                                                                   \
	memcpy(work[0], coded, sizeof coded);                                                            \
	memcpy(work[1], coded, sizeof coded);                                                            \
	BOTH(dc.name(d + mb, offsets, work[0], W, nnz), dx.name(d + mb, offsets, work[1], W, nnz), #name, round, 0); \
	if (memcmp(work[0], work[1], sizeof coded) && failures++ < 25)                                   \
		printf("FAILED %s leaves other coefficients\n", #name);
		MANY(idct_add16)
		MANY(idct_add16intra)
		MANY(idct8_add4)
		{
			memcpy(work[0], coded, sizeof coded);
			memcpy(work[1], coded, sizeof coded);
			int chroma[48];
			for (int i = 0; i < 48; i++)
				chroma[i] = 4 * (i % 2) + 4 * W * (i % 16 / 2 % 2);
			memcpy(ref, before, SIZE);
			memcpy(mine, before, SIZE);
			uint8_t *planes_c[2] = { ref + mb, ref + mb + 16 * W }, *planes_x[2] = { mine + mb, mine + mb + 16 * W };
			dc.idct_add8(planes_c, chroma, work[0], W, nnz);
			dx.idct_add8(planes_x, chroma, work[1], W, nnz);
			compare("idct_add8", round, 0);
		}
	}
	printf("with the transforms: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
