/*
 * H.264 decoding routines for the Xbox 360's vector unit, which has AltiVec without any integer multiply: no
 * vmladduhm, vmule*, vmulo* or vmsum*. Multiplications by the filters' constants are shifts and adds.
 *
 * It takes the place of libavcodec/ppc/h264dsp.c (h264qpel.c and h264chroma_init.c are left empty), and is built with
 * -maltivec. The inverse transforms and the ordinary luma edge filter are FFmpeg's own from that file and
 * h264qpel.c (Copyright (c) 2004 Romain Dolbeau <romain@dolbeau.org> and others); the motion compensation, the chroma
 * and the intra edge filters are written anew. Everything gives the same bytes as FFmpeg's C.
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "config.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "libavutil/attributes.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem_internal.h"

#include "libavcodec/h264chroma.h"
#include "libavcodec/h264dec.h"
#include "libavcodec/h264dsp.h"
#include "libavcodec/h264qpel.h"

#include <altivec.h>
#undef vector
#undef pixel
#undef bool

typedef __vector unsigned char vec_u8;
typedef __vector signed char vec_s8;
typedef __vector unsigned short vec_u16;
typedef __vector signed short vec_s16;
typedef __vector unsigned int vec_u32;
typedef __vector signed int vec_s32;

#define LOAD_ZERO const vec_u8 zerov = vec_splat_u8(0)
#define zero_u8v (vec_u8)zerov
#define zero_s16v (vec_s16)zerov

/* Set to leave FFmpeg's C in place, to compare against it. */
int ff_h264_xenon_off;

static av_always_inline int xenon_wanted(void)
{
#ifdef XENON_TEST
    if (getenv("XENON_OFF"))
        return 0;
#endif
    return !ff_h264_xenon_off;
}

/* 16 bytes from anywhere. */
static av_always_inline vec_u8 load_u(const uint8_t *p)
{
    return vec_perm(vec_ld(0, p), vec_ld(15, p), vec_lvsl(0, p));
}

/* The first 8 bytes of v to dst, which is 8-byte aligned: each word stored is in both halves. */
static av_always_inline void store8(vec_u8 v, uint8_t *dst)
{
    const vec_u32 d = (vec_u32)vec_sld(vec_sld(v, v, 8), v, 8);
    vec_ste(d, 0, (unsigned int *)dst);
    vec_ste(d, 4, (unsigned int *)dst);
}

static av_always_inline vec_s16 high_half(vec_u8 v)
{
    LOAD_ZERO;
    return (vec_s16)vec_mergeh(zero_u8v, v);
}

static av_always_inline vec_s16 low_half(vec_u8 v)
{
    LOAD_ZERO;
    return (vec_s16)vec_mergel(zero_u8v, v);
}

/*
 * A byte in all 16 places, from a table: there is no way from a general register to a vector one but through memory,
 * and loading what was just stored stalls this processor for tens of cycles.
 */
#define S(n) { n, n, n, n, n, n, n, n, n, n, n, n, n, n, n, n }
#define S4(n) S(n), S(n + 1), S(n + 2), S(n + 3)
#define S16(n) S4(n), S4(n + 4), S4(n + 8), S4(n + 12)
#define S64(n) S16(n), S16(n + 16), S16(n + 32), S16(n + 48)
static const __attribute__((aligned(16))) uint8_t splats[256][16] = { S64(0), S64(64), S64(128), S64(192) };
#undef S
#undef S4
#undef S16
#undef S64

static av_always_inline vec_u8 splat_byte(int value)
{
    return vec_ld(value * 16, &splats[0][0]);
}

/* ---- motion compensation: quarter positions of luma */

/* m2 - 5 m1 + 20 p0 + 20 p1 - 5 p2 + p3, as (m2 + p3) + 5 (4 (p0 + p1) - (m1 + p2)). */
static av_always_inline vec_s16 tap6(vec_s16 m2, vec_s16 m1, vec_s16 p0, vec_s16 p1, vec_s16 p2, vec_s16 p3)
{
    const vec_u16 two = vec_splat_u16(2);
    const vec_s16 t = vec_sub(vec_sl(vec_add(p0, p1), two), vec_add(m1, p2));
    return vec_add(vec_add(m2, p3), vec_add(t, vec_sl(t, two)));
}

/* (v + 16) >> 5 */
static av_always_inline vec_s16 round5(vec_s16 v)
{
    const vec_s16 sixteen = vec_sl(vec_splat_s16(1), vec_splat_u16(4));
    return vec_sra(vec_add(v, sixteen), vec_splat_u16(5));
}

/* A row of W pixels written, or averaged with what is there. */
static av_always_inline void write_row(vec_u8 v, uint8_t *dst, const int W, const int avg)
{
    if (W == 16) {
        if (avg)
            v = vec_avg(v, vec_ld(0, dst));
        vec_st(v, 0, dst);
    } else {
        if (avg)
            v = vec_avg(v, load_u(dst));
        store8(v, dst);
    }
}

/* The 6-tap filter along a row, before rounding: 8 or 16 values in out[0] and out[1]. Reads src[-2] to src[W+2]. */
static av_always_inline void filter_row(const uint8_t *src, vec_s16 out[2], const int W)
{
    if (W == 16) {
        /* x holds bytes -2..13, y bytes 3..18 */
        const vec_u8 x = load_u(src - 2), y = load_u(src + 3);
#define SHIFTED(k) vec_perm(x, y, ((vec_u8){ k, k + 1, k + 2, k + 3, k + 4, k + 5, k + 6, k + 7, k + 8, k + 9, k + 10, \
            AT(k + 11), AT(k + 12), AT(k + 13), AT(k + 14), AT(k + 15) }))
#define AT(i) ((i) < 16 ? (i) : (i) + 11)
        const vec_u8 m2 = x, m1 = SHIFTED(1), p0 = SHIFTED(2), p1 = SHIFTED(3), p2 = SHIFTED(4), p3 = SHIFTED(5);
#undef SHIFTED
#undef AT
        out[0] = tap6(high_half(m2), high_half(m1), high_half(p0), high_half(p1), high_half(p2), high_half(p3));
        out[1] = tap6(low_half(m2), low_half(m1), low_half(p0), low_half(p1), low_half(p2), low_half(p3));
    } else {
        const vec_u8 x = load_u(src - 2);
        out[0] = tap6(high_half(x), high_half(vec_sld(x, x, 1)), high_half(vec_sld(x, x, 2)), high_half(vec_sld(x, x, 3)),
                      high_half(vec_sld(x, x, 4)), high_half(vec_sld(x, x, 5)));
    }
}

static av_always_inline void h_lowpass(uint8_t *dst, const uint8_t *src, ptrdiff_t dst_stride, ptrdiff_t src_stride,
                                       const int W, const int avg)
{
    for (int i = 0; i < W; i++) {
        vec_s16 f[2];
        filter_row(src, f, W);
        const vec_s16 a = round5(f[0]);
        write_row(vec_packsu(a, W == 16 ? round5(f[1]) : a), dst, W, avg);
        src += src_stride;
        dst += dst_stride;
    }
}

static av_always_inline void v_lowpass(uint8_t *dst, const uint8_t *src, ptrdiff_t dst_stride, ptrdiff_t src_stride,
                                       const int W, const int avg)
{
    vec_s16 h[6], l[6];
    const uint8_t *s = src - 2 * src_stride;
    for (int k = 0; k < 5; k++, s += src_stride) {
        const vec_u8 v = load_u(s);
        h[k] = high_half(v);
        if (W == 16)
            l[k] = low_half(v);
    }
    for (int i = 0; i < W; i++, s += src_stride) {
        const vec_u8 v = load_u(s);
        h[5] = high_half(v);
        const vec_s16 a = round5(tap6(h[0], h[1], h[2], h[3], h[4], h[5]));
        vec_s16 b = a;
        if (W == 16) {
            l[5] = low_half(v);
            b = round5(tap6(l[0], l[1], l[2], l[3], l[4], l[5]));
        }
        write_row(vec_packsu(a, b), dst, W, avg);
        for (int k = 0; k < 5; k++) {
            h[k] = h[k + 1];
            if (W == 16)
                l[k] = l[k + 1];
        }
        dst += dst_stride;
    }
}

/* The second pass of the middle position, in 32 bits: (t + 512) >> 10 of the filter down the first pass's values. */
static av_always_inline vec_s16 down_tap6(vec_s16 r0, vec_s16 r1, vec_s16 r2, vec_s16 r3, vec_s16 r4, vec_s16 r5)
{
    const vec_u32 two = vec_splat_u32(2), ten = vec_splat_u32(10);
    const vec_s32 half = vec_sl(vec_splat_s32(1), vec_splat_u32(9));
    const vec_s16 a = vec_add(r0, r5), b = vec_add(r1, r4), c = vec_add(r2, r3);
    const vec_s32 th = vec_sub(vec_sl(vec_unpackh(c), two), vec_unpackh(b));
    const vec_s32 tl = vec_sub(vec_sl(vec_unpackl(c), two), vec_unpackl(b));
    const vec_s32 h = vec_add(vec_add(vec_unpackh(a), half), vec_add(th, vec_sl(th, two)));
    const vec_s32 l = vec_add(vec_add(vec_unpackl(a), half), vec_add(tl, vec_sl(tl, two)));
    return vec_packs(vec_sra(h, ten), vec_sra(l, ten));
}

static av_always_inline void hv_lowpass(uint8_t *dst, const uint8_t *src, ptrdiff_t dst_stride, ptrdiff_t src_stride,
                                        const int W, const int avg)
{
    vec_s16 h[6], l[6], f[2];
    const uint8_t *s = src - 2 * src_stride;
    for (int k = 0; k < 5; k++, s += src_stride) {
        filter_row(s, f, W);
        h[k] = f[0];
        if (W == 16)
            l[k] = f[1];
    }
    for (int i = 0; i < W; i++, s += src_stride) {
        filter_row(s, f, W);
        h[5] = f[0];
        const vec_s16 a = down_tap6(h[0], h[1], h[2], h[3], h[4], h[5]);
        vec_s16 b = a;
        if (W == 16) {
            l[5] = f[1];
            b = down_tap6(l[0], l[1], l[2], l[3], l[4], l[5]);
        }
        write_row(vec_packsu(a, b), dst, W, avg);
        for (int k = 0; k < 5; k++) {
            h[k] = h[k + 1];
            if (W == 16)
                l[k] = l[k + 1];
        }
        dst += dst_stride;
    }
}

static av_always_inline void copy_pixels(uint8_t *dst, const uint8_t *src, ptrdiff_t stride, const int W, const int avg)
{
    for (int i = 0; i < W; i++, src += stride, dst += stride)
        write_row(load_u(src), dst, W, avg);
}

/* The mean of two pictures; b is one of the buffers here, its rows 16 bytes apart. */
static av_always_inline void mean_of(uint8_t *dst, const uint8_t *a, const uint8_t *b, ptrdiff_t dst_stride,
                                     ptrdiff_t a_stride, const int W, const int avg)
{
    for (int i = 0; i < W; i++, a += a_stride, b += 16, dst += dst_stride)
        write_row(vec_avg(load_u(a), vec_ld(0, b)), dst, W, avg);
}

static av_always_inline void qpel(uint8_t *dst, const uint8_t *src, ptrdiff_t stride, const int W, const int avg,
                                  const int x, const int y)
{
    DECLARE_ALIGNED(16, uint8_t, one)[16 * 16];
    DECLARE_ALIGNED(16, uint8_t, two)[16 * 16];

    if (!x && !y) {
        copy_pixels(dst, src, stride, W, avg);
    } else if (!y) {
        if (x == 2) {
            h_lowpass(dst, src, stride, stride, W, avg);
        } else {
            h_lowpass(one, src, 16, stride, W, 0);
            mean_of(dst, src + (x == 3), one, stride, stride, W, avg);
        }
    } else if (!x) {
        if (y == 2) {
            v_lowpass(dst, src, stride, stride, W, avg);
        } else {
            v_lowpass(one, src, 16, stride, W, 0);
            mean_of(dst, src + (y == 3 ? stride : 0), one, stride, stride, W, avg);
        }
    } else if (x == 2 && y == 2) {
        hv_lowpass(dst, src, stride, stride, W, avg);
    } else {
        if (x == 2) {
            h_lowpass(one, src + (y == 3 ? stride : 0), 16, stride, W, 0);
            hv_lowpass(two, src, 16, stride, W, 0);
        } else if (y == 2) {
            v_lowpass(one, src + (x == 3), 16, stride, W, 0);
            hv_lowpass(two, src, 16, stride, W, 0);
        } else {
            h_lowpass(one, src + (y == 3 ? stride : 0), 16, stride, W, 0);
            v_lowpass(two, src + (x == 3), 16, stride, W, 0);
        }
        mean_of(dst, one, two, stride, 16, W, avg);
    }
}

#define QPEL_ONE(NAME, W, AVG, X, Y)                                                      \
static void NAME##W##_mc##X##Y(uint8_t *dst, const uint8_t *src, ptrdiff_t stride)        \
{                                                                                         \
    qpel(dst, src, stride, W, AVG, X, Y);                                                 \
}

#define QPEL_ALL(NAME, W, AVG)                                                            \
    QPEL_ONE(NAME, W, AVG, 0, 0) QPEL_ONE(NAME, W, AVG, 1, 0) QPEL_ONE(NAME, W, AVG, 2, 0) \
    QPEL_ONE(NAME, W, AVG, 3, 0) QPEL_ONE(NAME, W, AVG, 0, 1) QPEL_ONE(NAME, W, AVG, 1, 1) \
    QPEL_ONE(NAME, W, AVG, 2, 1) QPEL_ONE(NAME, W, AVG, 3, 1) QPEL_ONE(NAME, W, AVG, 0, 2) \
    QPEL_ONE(NAME, W, AVG, 1, 2) QPEL_ONE(NAME, W, AVG, 2, 2) QPEL_ONE(NAME, W, AVG, 3, 2) \
    QPEL_ONE(NAME, W, AVG, 0, 3) QPEL_ONE(NAME, W, AVG, 1, 3) QPEL_ONE(NAME, W, AVG, 2, 3) \
    QPEL_ONE(NAME, W, AVG, 3, 3)

QPEL_ALL(put_qpel, 16, 0)
QPEL_ALL(avg_qpel, 16, 1)
QPEL_ALL(put_qpel, 8, 0)
QPEL_ALL(avg_qpel, 8, 1)

/* ---- motion compensation: chroma, eighth positions */

/* v times x, x from 0 to 7, given the masks of x's bits. */
static av_always_inline vec_s16 times(vec_s16 v, vec_s16 b0, vec_s16 b1, vec_s16 b2)
{
    return vec_add(vec_add(vec_and(v, b0), vec_and(vec_sl(v, vec_splat_u16(1)), b1)),
                   vec_and(vec_sl(v, vec_splat_u16(2)), b2));
}

static av_always_inline vec_s16 bit_mask(int set)
{
    return set ? (vec_s16)vec_splat_s8(-1) : (vec_s16)vec_splat_s8(0);
}

/* 8 a + x (b - a) along a row, b the pixels one further on */
static av_always_inline vec_s16 chroma_row(const uint8_t *src, int x, vec_s16 b0, vec_s16 b1, vec_s16 b2)
{
    const vec_s16 a = high_half(load_u(src));
    const vec_s16 eight = vec_sl(a, vec_splat_u16(3));
    if (!x)
        return eight;
    return vec_add(eight, times(vec_sub(high_half(load_u(src + 1)), a), b0, b1, b2));
}

static av_always_inline void chroma_mc(uint8_t *dst, const uint8_t *src, ptrdiff_t stride, int h, int x, int y,
                                       const int W, const int avg)
{
    const vec_s16 x0 = bit_mask(x & 1), x1 = bit_mask(x & 2), x2 = bit_mask(x & 4);
    const vec_s16 y0 = bit_mask(y & 1), y1 = bit_mask(y & 2), y2 = bit_mask(y & 4);
    const vec_s16 half = vec_sl(vec_splat_s16(1), vec_splat_u16(5));
    vec_s16 above = chroma_row(src, x, x0, x1, x2);

    for (int i = 0; i < h; i++, dst += stride) {
        src += stride;
        vec_s16 sum = vec_sl(above, vec_splat_u16(3)), below = above;
        if (y) {
            below = chroma_row(src, x, x0, x1, x2);
            sum = vec_add(sum, times(vec_sub(below, above), y0, y1, y2));
        } else if (i + 1 < h) {
            below = chroma_row(src, x, x0, x1, x2);
        }
        const vec_s16 r = vec_sra(vec_add(sum, half), vec_splat_u16(6));
        vec_u8 out = vec_packsu(r, r);
        if (W == 8) {
            if (avg)
                out = vec_avg(out, load_u(dst));
            store8(out, dst);
        } else {
            if (avg)
                out = vec_avg(out, load_u(dst));
            vec_ste(vec_splat((vec_u32)out, 0), 0, (unsigned int *)dst);
        }
        above = below;
    }
}

#define CHROMA_MC(NAME, W, AVG)                                                                          \
static void NAME(uint8_t *dst, const uint8_t *src, ptrdiff_t stride, int h, int x, int y)               \
{                                                                                                        \
    chroma_mc(dst, src, stride, h, x, y, W, AVG);                                                       \
}

CHROMA_MC(put_chroma8, 8, 0)
CHROMA_MC(avg_chroma8, 8, 1)
CHROMA_MC(put_chroma4, 4, 0)
CHROMA_MC(avg_chroma4, 4, 1)

/* ---- inverse transforms (FFmpeg's) */

#define VEC_1D_DCT(vb0,vb1,vb2,vb3,va0,va1,va2,va3)               \
    vz0 = vec_add(vb0,vb2);                                       \
    vz1 = vec_sub(vb0,vb2);                                       \
    vz2 = vec_sra(vb1,vec_splat_u16(1));                          \
    vz2 = vec_sub(vz2,vb3);                                       \
    vz3 = vec_sra(vb3,vec_splat_u16(1));                          \
    vz3 = vec_add(vb1,vz3);                                       \
    va0 = vec_add(vz0,vz3);                                       \
    va1 = vec_add(vz1,vz2);                                       \
    va2 = vec_sub(vz1,vz2);                                       \
    va3 = vec_sub(vz0,vz3)

#define VEC_TRANSPOSE_4(a0,a1,a2,a3,b0,b1,b2,b3) \
    b0 = vec_mergeh( a0, a0 ); \
    b1 = vec_mergeh( a1, a0 ); \
    b2 = vec_mergeh( a2, a0 ); \
    b3 = vec_mergeh( a3, a0 ); \
    a0 = vec_mergeh( b0, b2 ); \
    a1 = vec_mergel( b0, b2 ); \
    a2 = vec_mergeh( b1, b3 ); \
    a3 = vec_mergel( b1, b3 ); \
    b0 = vec_mergeh( a0, a2 ); \
    b1 = vec_mergel( a0, a2 ); \
    b2 = vec_mergeh( a1, a3 ); \
    b3 = vec_mergel( a1, a3 )

#define VEC_LOAD_U8_ADD_S16_STORE_U8(va)                      \
    vdst_orig = vec_ld(0, dst);                               \
    vdst = vec_perm(vdst_orig, zero_u8v, vdst_mask);          \
    vdst_ss = (vec_s16)vec_mergeh(zero_u8v, vdst);            \
    va = vec_add(va, vdst_ss);                                \
    va_u8 = vec_packsu(va, zero_s16v);                        \
    va_u32 = vec_splat((vec_u32)va_u8, 0);                    \
    vec_ste(va_u32, element, (unsigned int *)dst);

static void idct_add(uint8_t *dst, int16_t *block, int stride)
{
    vec_s16 va0, va1, va2, va3;
    vec_s16 vz0, vz1, vz2, vz3;
    vec_s16 vtmp0, vtmp1, vtmp2, vtmp3;
    vec_u8 va_u8;
    vec_u32 va_u32;
    vec_s16 vdst_ss;
    const vec_u16 v6us = vec_splat_u16(6);
    vec_u8 vdst, vdst_orig;
    vec_u8 vdst_mask = vec_lvsl(0, dst);
    int element = ((unsigned long)dst & 0xf) >> 2;
    LOAD_ZERO;

    block[0] += 32;  /* add 32 as a DC-level for rounding */

    vtmp0 = vec_ld(0,block);
    vtmp1 = vec_sld(vtmp0, vtmp0, 8);
    vtmp2 = vec_ld(16,block);
    vtmp3 = vec_sld(vtmp2, vtmp2, 8);
    vec_st(zero_s16v, 0, block);
    vec_st(zero_s16v, 16, block);

    VEC_1D_DCT(vtmp0,vtmp1,vtmp2,vtmp3,va0,va1,va2,va3);
    VEC_TRANSPOSE_4(va0,va1,va2,va3,vtmp0,vtmp1,vtmp2,vtmp3);
    VEC_1D_DCT(vtmp0,vtmp1,vtmp2,vtmp3,va0,va1,va2,va3);

    va0 = vec_sra(va0,v6us);
    va1 = vec_sra(va1,v6us);
    va2 = vec_sra(va2,v6us);
    va3 = vec_sra(va3,v6us);

    VEC_LOAD_U8_ADD_S16_STORE_U8(va0);
    dst += stride;
    VEC_LOAD_U8_ADD_S16_STORE_U8(va1);
    dst += stride;
    VEC_LOAD_U8_ADD_S16_STORE_U8(va2);
    dst += stride;
    VEC_LOAD_U8_ADD_S16_STORE_U8(va3);
}

#define IDCT8_1D(s0, s1, s2, s3, s4, s5, s6, s7,  d0, d1, d2, d3, d4, d5, d6, d7) {\
    vec_s16 a0v = vec_add(s0, s4);    \
    vec_s16 a2v = vec_sub(s0, s4);    \
    vec_s16 a4v = vec_sub(vec_sra(s2, onev), s6);    \
    vec_s16 a6v = vec_add(vec_sra(s6, onev), s2);    \
    vec_s16 b0v = vec_add(a0v, a6v);  \
    vec_s16 b2v = vec_add(a2v, a4v);  \
    vec_s16 b4v = vec_sub(a2v, a4v);  \
    vec_s16 b6v = vec_sub(a0v, a6v);  \
    vec_s16 a1v = vec_sub( vec_sub(s5, s3), vec_add(s7, vec_sra(s7, onev)) ); \
    vec_s16 a3v = vec_sub( vec_add(s7, s1), vec_add(s3, vec_sra(s3, onev)) );\
    vec_s16 a5v = vec_add( vec_sub(s7, s1), vec_add(s5, vec_sra(s5, onev)) );\
    vec_s16 a7v = vec_add( vec_add(s5, s3), vec_add(s1, vec_sra(s1, onev)) );\
    vec_s16 b1v = vec_add( vec_sra(a7v, twov), a1v); \
    vec_s16 b3v = vec_add(a3v, vec_sra(a5v, twov)); \
    vec_s16 b5v = vec_sub( vec_sra(a3v, twov), a5v); \
    vec_s16 b7v = vec_sub( a7v, vec_sra(a1v, twov)); \
    d0 = vec_add(b0v, b7v); \
    d1 = vec_add(b2v, b5v); \
    d2 = vec_add(b4v, b3v); \
    d3 = vec_add(b6v, b1v); \
    d4 = vec_sub(b6v, b1v); \
    d5 = vec_sub(b4v, b3v); \
    d6 = vec_sub(b2v, b5v); \
    d7 = vec_sub(b0v, b7v); \
}

/* Transposes 8 vectors of 8 16-bit values. */
#define TRANSPOSE8(a,b,c,d,e,f,g,h) \
do { \
    vec_s16 A1, B1, C1, D1, E1, F1, G1, H1; \
    vec_s16 A2, B2, C2, D2, E2, F2, G2, H2; \
    A1 = vec_mergeh (a, e); B1 = vec_mergel (a, e); \
    C1 = vec_mergeh (b, f); D1 = vec_mergel (b, f); \
    E1 = vec_mergeh (c, g); F1 = vec_mergel (c, g); \
    G1 = vec_mergeh (d, h); H1 = vec_mergel (d, h); \
    A2 = vec_mergeh (A1, E1); B2 = vec_mergel (A1, E1); \
    C2 = vec_mergeh (B1, F1); D2 = vec_mergel (B1, F1); \
    E2 = vec_mergeh (C1, G1); F2 = vec_mergel (C1, G1); \
    G2 = vec_mergeh (D1, H1); H2 = vec_mergel (D1, H1); \
    a = vec_mergeh (A2, E2); b = vec_mergel (A2, E2); \
    c = vec_mergeh (B2, F2); d = vec_mergel (B2, F2); \
    e = vec_mergeh (C2, G2); f = vec_mergel (C2, G2); \
    g = vec_mergeh (D2, H2); h = vec_mergel (D2, H2); \
} while (0)

#define STORE_SUM_CLIP(dest, idctv) {                                     \
    vec_u8 hv = vec_ld( 0, dest );                                        \
    vec_u8 lv = vec_ld( 7, dest);                                         \
    vec_u8 dstv = vec_perm( hv, lv, perm_ldv );                           \
    vec_s16 idct_sh6 = vec_sra(idctv, sixv);                              \
    vec_u16 dst16 = (vec_u16)vec_mergeh(zero_u8v, dstv);                  \
    vec_s16 idstsum = vec_adds(idct_sh6, (vec_s16)dst16);                 \
    vec_u8 idstsum8 = vec_packsu(zero_s16v, idstsum);                     \
    vec_u8 bodyv  = vec_perm( idstsum8, idstsum8, perm_stv );             \
    vec_u8 edgelv = vec_perm( sel, zero_u8v, perm_stv );                  \
    lv = vec_sel( lv, bodyv, edgelv );                                    \
    vec_st( lv, 7, dest );                                                \
    hv = vec_ld( 0, dest );                                               \
    vec_u8 edgehv = vec_perm( zero_u8v, sel, perm_stv );                  \
    hv = vec_sel( hv, bodyv, edgehv );                                    \
    vec_st( hv, 0, dest );                                                \
}

static void idct8_add(uint8_t *dst, int16_t *dct, int stride)
{
    vec_s16 s0, s1, s2, s3, s4, s5, s6, s7;
    vec_s16 d0, d1, d2, d3, d4, d5, d6, d7;
    vec_s16 idct0, idct1, idct2, idct3, idct4, idct5, idct6, idct7;
    const vec_u8 perm_ldv = vec_lvsl(0, dst);
    const vec_u8 perm_stv = vec_lvsr(8, dst);
    const vec_u16 onev = vec_splat_u16(1);
    const vec_u16 twov = vec_splat_u16(2);
    const vec_u16 sixv = vec_splat_u16(6);
    const vec_u8 sel = (vec_u8) {0,0,0,0,0,0,0,0,255,255,255,255,255,255,255,255};
    LOAD_ZERO;

    dct[0] += 32; // rounding for the >>6 at the end

    s0 = vec_ld(0x00, dct);
    s1 = vec_ld(0x10, dct);
    s2 = vec_ld(0x20, dct);
    s3 = vec_ld(0x30, dct);
    s4 = vec_ld(0x40, dct);
    s5 = vec_ld(0x50, dct);
    s6 = vec_ld(0x60, dct);
    s7 = vec_ld(0x70, dct);
    for (int i = 0; i < 128; i += 16)
        vec_st(zero_s16v, i, dct);

    IDCT8_1D(s0, s1, s2, s3, s4, s5, s6, s7, d0, d1, d2, d3, d4, d5, d6, d7);
    TRANSPOSE8(d0, d1, d2, d3, d4, d5, d6, d7);
    IDCT8_1D(d0, d1, d2, d3, d4, d5, d6, d7, idct0, idct1, idct2, idct3, idct4, idct5, idct6, idct7);

    STORE_SUM_CLIP(&dst[0*stride], idct0);
    STORE_SUM_CLIP(&dst[1*stride], idct1);
    STORE_SUM_CLIP(&dst[2*stride], idct2);
    STORE_SUM_CLIP(&dst[3*stride], idct3);
    STORE_SUM_CLIP(&dst[4*stride], idct4);
    STORE_SUM_CLIP(&dst[5*stride], idct5);
    STORE_SUM_CLIP(&dst[6*stride], idct6);
    STORE_SUM_CLIP(&dst[7*stride], idct7);
}

static av_always_inline void idct_dc_add_internal(uint8_t *dst, int16_t *block, int stride, int size)
{
    vec_u8 dcplus, dcminus, v0, v1, v2, v3;
    const int dc = (block[0] + 32) >> 6;
    block[0] = 0;
    /* the first size bytes, moved to where the block is in its 16 */
    const vec_u8 across = size == 4 ? (vec_u8){ 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
                                    : (vec_u8){ 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0 };
    const vec_u8 aligner = vec_lvsr(0, dst);
    dcplus = vec_and(splat_byte(av_clip_uint8(dc)), across);
    dcminus = vec_and(splat_byte(av_clip_uint8(-dc)), across);
    dcplus = vec_perm(dcplus, dcplus, aligner);
    dcminus = vec_perm(dcminus, dcminus, aligner);

    for (int i = 0; i < size; i += 4) {
        v0 = vec_ld(0, dst+0*stride);
        v1 = vec_ld(0, dst+1*stride);
        v2 = vec_ld(0, dst+2*stride);
        v3 = vec_ld(0, dst+3*stride);

        v0 = vec_subs(vec_adds(v0, dcplus), dcminus);
        v1 = vec_subs(vec_adds(v1, dcplus), dcminus);
        v2 = vec_subs(vec_adds(v2, dcplus), dcminus);
        v3 = vec_subs(vec_adds(v3, dcplus), dcminus);

        vec_st(v0, 0, dst+0*stride);
        vec_st(v1, 0, dst+1*stride);
        vec_st(v2, 0, dst+2*stride);
        vec_st(v3, 0, dst+3*stride);

        dst += 4*stride;
    }
}

static void idct_dc_add(uint8_t *dst, int16_t *block, int stride)
{
    idct_dc_add_internal(dst, block, stride, 4);
}

static void idct8_dc_add(uint8_t *dst, int16_t *block, int stride)
{
    idct_dc_add_internal(dst, block, stride, 8);
}

static void idct_add16(uint8_t *dst, const int *block_offset, int16_t *block, int stride, const uint8_t nnzc[5 * 8])
{
    for (int i = 0; i < 16; i++) {
        const int nnz = nnzc[scan8[i]];
        if (nnz) {
            if (nnz == 1 && block[i*16])
                idct_dc_add(dst + block_offset[i], block + i*16, stride);
            else
                idct_add(dst + block_offset[i], block + i*16, stride);
        }
    }
}

static void idct_add16intra(uint8_t *dst, const int *block_offset, int16_t *block, int stride, const uint8_t nnzc[5 * 8])
{
    for (int i = 0; i < 16; i++) {
        if (nnzc[scan8[i]])
            idct_add(dst + block_offset[i], block + i*16, stride);
        else if (block[i*16])
            idct_dc_add(dst + block_offset[i], block + i*16, stride);
    }
}

static void idct8_add4(uint8_t *dst, const int *block_offset, int16_t *block, int stride, const uint8_t nnzc[5 * 8])
{
    for (int i = 0; i < 16; i += 4) {
        const int nnz = nnzc[scan8[i]];
        if (nnz) {
            if (nnz == 1 && block[i*16])
                idct8_dc_add(dst + block_offset[i], block + i*16, stride);
            else
                idct8_add(dst + block_offset[i], block + i*16, stride);
        }
    }
}

static void idct_add8(uint8_t **dest, const int *block_offset, int16_t *block, int stride, const uint8_t nnzc[15 * 8])
{
    for (int j = 1; j < 3; j++) {
        for (int i = j * 16; i < j * 16 + 4; i++) {
            if (nnzc[scan8[i]])
                idct_add(dest[j-1] + block_offset[i], block + i*16, stride);
            else if (block[i*16])
                idct_dc_add(dest[j-1] + block_offset[i], block + i*16, stride);
        }
    }
}

/* ---- the edge filter of ordinary luma edges (FFmpeg's) */

#define transpose4x16(r0, r1, r2, r3) {      \
    vec_u8 r4, r5, r6, r7;                   \
    r4 = vec_mergeh(r0, r2);                 \
    r5 = vec_mergel(r0, r2);                 \
    r6 = vec_mergeh(r1, r3);                 \
    r7 = vec_mergel(r1, r3);                 \
    r0 = vec_mergeh(r4, r6);                 \
    r1 = vec_mergel(r4, r6);                 \
    r2 = vec_mergeh(r5, r7);                 \
    r3 = vec_mergel(r5, r7);                 \
}

/* Word w of r, four pixels of a row, to dst, which is only 2-byte aligned. */
#define STORE_4(r, w, dst)                                                                        \
    vec_ste(vec_splat((vec_u16)(r), 2 * (w)), 0, (unsigned short *)(dst));                        \
    vec_ste(vec_splat((vec_u16)(r), 2 * (w) + 1), 0, (unsigned short *)((dst) + 2));

#define STORE_ROWS(r, row)                        \
    STORE_4(r, 0, dst + (row) * stride)           \
    STORE_4(r, 1, dst + ((row) + 1) * stride)     \
    STORE_4(r, 2, dst + ((row) + 2) * stride)     \
    STORE_4(r, 3, dst + ((row) + 3) * stride)

static inline void write16x4(uint8_t *dst, ptrdiff_t stride, vec_u8 r0, vec_u8 r1, vec_u8 r2, vec_u8 r3)
{
    STORE_ROWS(r0, 0)
    STORE_ROWS(r1, 4)
    STORE_ROWS(r2, 8)
    STORE_ROWS(r3, 12)
}

#define readAndTranspose16x6(src, src_stride, r8, r9, r10, r11, r12, r13) {\
    vec_u8 r0  = load_u(src);                                              \
    vec_u8 r1  = load_u(src +     src_stride);                             \
    vec_u8 r2  = load_u(src + 2 * src_stride);                             \
    vec_u8 r3  = load_u(src + 3 * src_stride);                             \
    vec_u8 r4  = load_u(src + 4 * src_stride);                             \
    vec_u8 r5  = load_u(src + 5 * src_stride);                             \
    vec_u8 r6  = load_u(src + 6 * src_stride);                             \
    vec_u8 r7  = load_u(src + 7 * src_stride);                             \
    vec_u8 r14 = load_u(src + 14 * src_stride);                            \
    vec_u8 r15 = load_u(src + 15 * src_stride);                            \
    r8  = load_u(src +  8 * src_stride);                                   \
    r9  = load_u(src +  9 * src_stride);                                   \
    r10 = load_u(src + 10 * src_stride);                                   \
    r11 = load_u(src + 11 * src_stride);                                   \
    r12 = load_u(src + 12 * src_stride);                                   \
    r13 = load_u(src + 13 * src_stride);                                   \
    r0 = vec_mergeh(r0, r8);  r1 = vec_mergeh(r1, r9);                     \
    r2 = vec_mergeh(r2, r10); r3 = vec_mergeh(r3, r11);                    \
    r4 = vec_mergeh(r4, r12); r5 = vec_mergeh(r5, r13);                    \
    r6 = vec_mergeh(r6, r14); r7 = vec_mergeh(r7, r15);                    \
    r8  = vec_mergeh(r0, r4); r9  = vec_mergel(r0, r4);                    \
    r10 = vec_mergeh(r1, r5); r11 = vec_mergel(r1, r5);                    \
    r12 = vec_mergeh(r2, r6); r13 = vec_mergel(r2, r6);                    \
    r14 = vec_mergeh(r3, r7); r15 = vec_mergel(r3, r7);                    \
    r0 = vec_mergeh(r8,  r12); r1 = vec_mergel(r8,  r12);                  \
    r2 = vec_mergeh(r9,  r13); r4 = vec_mergeh(r10, r14);                  \
    r5 = vec_mergel(r10, r14); r6 = vec_mergeh(r11, r15);                  \
    r8  = vec_mergeh(r0, r4); r9  = vec_mergel(r0, r4);                    \
    r10 = vec_mergeh(r1, r5); r11 = vec_mergel(r1, r5);                    \
    r12 = vec_mergeh(r2, r6); r13 = vec_mergel(r2, r6);                    \
}

/* |x - y| < a */
static inline vec_u8 diff_lt(vec_u8 x, vec_u8 y, vec_u8 a)
{
    const vec_u8 o = vec_or(vec_subs(x, y), vec_subs(y, x));
    return (vec_u8)vec_cmplt(o, a);
}

static inline vec_u8 deblock_mask(vec_u8 p0, vec_u8 p1, vec_u8 q0, vec_u8 q1, vec_u8 alpha, vec_u8 beta)
{
    return vec_and(vec_and(diff_lt(p0, q0, alpha), diff_lt(p1, p0, beta)), diff_lt(q1, q0, beta));
}

/* clip((p2 + ((p0 + q0 + 1) >> 1)) >> 1, p1 - tc0, p1 + tc0) */
static inline vec_u8 deblock_q1(vec_u8 p0, vec_u8 p1, vec_u8 p2, vec_u8 q0, vec_u8 tc0)
{
    vec_u8 average = vec_avg(p0, q0);
    vec_u8 temp = vec_xor(average, p2);
    average = vec_avg(average, p2);
    temp = vec_and(temp, vec_splat_u8(1));
    const vec_u8 unclipped = vec_subs(average, temp);
    return vec_min(vec_adds(p1, tc0), vec_max(vec_subs(p1, tc0), unclipped));
}

#define deblock_p0_q0(p0, p1, q0, q1, tc0masked) {                                                \
    const vec_u8 vec160 = vec_sl(vec_splat_u8(10), vec_splat_u8(4));                              \
    vec_u8 pq0bit = vec_xor(p0,q0);                                                               \
    vec_u8 q1minus, p0minus, stage1, stage2, delta, deltaneg;                                     \
    q1minus = vec_nor(q1, q1);                                                                    \
    stage1 = vec_avg(p1, q1minus);                                                                \
    stage2 = vec_sr(stage1, vec_splat_u8(1));                                                     \
    p0minus = vec_nor(p0, p0);                                                                    \
    stage1 = vec_avg(q0, p0minus);                                                                \
    pq0bit = vec_and(pq0bit, vec_splat_u8(1));                                                    \
    stage2 = vec_avg(stage2, pq0bit);                                                             \
    stage2 = vec_adds(stage2, stage1);                                                            \
    deltaneg = vec_subs(vec160, stage2);                                                          \
    delta = vec_subs(stage2, vec160);                                                             \
    deltaneg = vec_min(tc0masked, deltaneg);                                                      \
    delta = vec_min(tc0masked, delta);                                                            \
    p0 = vec_subs(p0, deltaneg);                                                                  \
    q0 = vec_subs(q0, delta);                                                                     \
    p0 = vec_adds(p0, delta);                                                                     \
    q0 = vec_adds(q0, deltaneg);                                                                  \
}

/* alpha and beta in every byte */
static av_always_inline void limits(int alpha, int beta, vec_u8 *a, vec_u8 *b)
{
    *a = splat_byte(alpha);
    *b = splat_byte(beta);
}

#define loop_filter_luma(p2, p1, p0, q0, q1, q2, alpha, beta, tc0) {                           \
    vec_u8 alphavec, betavec, mask, p1mask, q1mask, finaltc0, tc0masked, newp1, newq1;         \
    vec_s8 tc0vec;                                                                             \
    limits(alpha, beta, &alphavec, &betavec);                                                  \
    mask = deblock_mask(p0, p1, q0, q1, alphavec, betavec);                                    \
    tc0vec = (vec_s8)load_u((const uint8_t *)(tc0));                                           \
    tc0vec = vec_mergeh(tc0vec, tc0vec);                                                       \
    tc0vec = vec_mergeh(tc0vec, tc0vec);                                                       \
    mask = vec_and(mask, (vec_u8)vec_cmpgt(tc0vec, vec_splat_s8(-1)));                         \
    finaltc0 = vec_and((vec_u8)tc0vec, mask);                                                  \
    p1mask = diff_lt(p2, p0, betavec);                                                         \
    p1mask = vec_and(p1mask, mask);                                                            \
    tc0masked = vec_and(p1mask, (vec_u8)tc0vec);                                               \
    finaltc0 = vec_sub(finaltc0, p1mask);                                                      \
    newp1 = deblock_q1(p0, p1, p2, q0, tc0masked);                                             \
    q1mask = diff_lt(q2, q0, betavec);                                                         \
    q1mask = vec_and(q1mask, mask);                                                            \
    tc0masked = vec_and(q1mask, (vec_u8)tc0vec);                                               \
    finaltc0 = vec_sub(finaltc0, q1mask);                                                      \
    newq1 = deblock_q1(p0, q1, q2, q0, tc0masked);                                             \
    deblock_p0_q0(p0, p1, q0, q1, finaltc0);                                                   \
    p1 = newp1;                                                                                \
    q1 = newq1;                                                                                \
}

static void v_loop_filter_luma(uint8_t *pix, ptrdiff_t stride, int alpha, int beta, int8_t *tc0)
{
    if ((tc0[0] & tc0[1] & tc0[2] & tc0[3]) >= 0) {
        vec_u8 p2 = vec_ld(-3*stride, pix);
        vec_u8 p1 = vec_ld(-2*stride, pix);
        vec_u8 p0 = vec_ld(-1*stride, pix);
        vec_u8 q0 = vec_ld(0, pix);
        vec_u8 q1 = vec_ld(stride, pix);
        vec_u8 q2 = vec_ld(2*stride, pix);
        loop_filter_luma(p2, p1, p0, q0, q1, q2, alpha, beta, tc0);
        vec_st(p1, -2*stride, pix);
        vec_st(p0, -1*stride, pix);
        vec_st(q0, 0, pix);
        vec_st(q1, stride, pix);
    }
}

static void h_loop_filter_luma(uint8_t *pix, ptrdiff_t stride, int alpha, int beta, int8_t *tc0)
{
    vec_u8 line0, line1, line2, line3, line4, line5;
    if ((tc0[0] & tc0[1] & tc0[2] & tc0[3]) < 0)
        return;
    readAndTranspose16x6((pix - 3), stride, line0, line1, line2, line3, line4, line5);
    loop_filter_luma(line0, line1, line2, line3, line4, line5, alpha, beta, tc0);
    transpose4x16(line1, line2, line3, line4);
    write16x4(pix-2, stride, line1, line2, line3, line4);
}

/* ---- the edge filters of intra luma edges */

/* One half, 8 pixels along the edge, in 16 bits: what each would be. side is p3 p2 p1 p0, then q0 q1 q2 q3. */
typedef struct {
    vec_s16 strong0, strong1, strong2, weak0;
} Side;

static av_always_inline Side intra_side(vec_s16 p3, vec_s16 p2, vec_s16 p1, vec_s16 p0, vec_s16 q0, vec_s16 q1)
{
    const vec_u16 one = vec_splat_u16(1), two = vec_splat_u16(2), three = vec_splat_u16(3);
    const vec_s16 k2 = vec_splat_s16(2), k4 = vec_splat_s16(4);
    Side s;
    const vec_s16 mid = vec_add(vec_add(p1, p0), q0);
    /* p2 + 2 p1 + 2 p0 + 2 q0 + q1 + 4 */
    s.strong0 = vec_sra(vec_add(vec_add(p2, q1), vec_add(vec_sl(mid, one), k4)), three);
    s.strong1 = vec_sra(vec_add(vec_add(p2, mid), k2), two);
    /* 2 p3 + 3 p2 + p1 + p0 + q0 + 4 */
    s.strong2 = vec_sra(vec_add(vec_add(vec_sl(vec_add(p3, p2), one), p2), vec_add(mid, k4)), three);
    s.weak0 = vec_sra(vec_add(vec_add(vec_sl(p1, one), p0), vec_add(q1, k2)), two);
    return s;
}

static av_always_inline void intra_luma(vec_u8 v[8], int alpha, int beta)
{
    vec_u8 alphavec, betavec;
    limits(alpha, beta, &alphavec, &betavec);
    const vec_u8 p3 = v[0], p2 = v[1], p1 = v[2], p0 = v[3], q0 = v[4], q1 = v[5], q2 = v[6], q3 = v[7];
    const vec_u8 mask = deblock_mask(p0, p1, q0, q1, alphavec, betavec);
    const vec_u8 near = vec_and(mask, diff_lt(p0, q0, splat_byte((alpha >> 2) + 2)));
    const vec_u8 ap = vec_and(near, diff_lt(p2, p0, betavec));
    const vec_u8 aq = vec_and(near, diff_lt(q2, q0, betavec));

    const Side ph = intra_side(high_half(p3), high_half(p2), high_half(p1), high_half(p0), high_half(q0), high_half(q1));
    const Side pl = intra_side(low_half(p3), low_half(p2), low_half(p1), low_half(p0), low_half(q0), low_half(q1));
    const Side qh = intra_side(high_half(q3), high_half(q2), high_half(q1), high_half(q0), high_half(p0), high_half(p1));
    const Side ql = intra_side(low_half(q3), low_half(q2), low_half(q1), low_half(q0), low_half(p0), low_half(p1));

    v[3] = vec_sel(p0, vec_sel(vec_packsu(ph.weak0, pl.weak0), vec_packsu(ph.strong0, pl.strong0), ap), mask);
    v[2] = vec_sel(p1, vec_packsu(ph.strong1, pl.strong1), ap);
    v[1] = vec_sel(p2, vec_packsu(ph.strong2, pl.strong2), ap);
    v[4] = vec_sel(q0, vec_sel(vec_packsu(qh.weak0, ql.weak0), vec_packsu(qh.strong0, ql.strong0), aq), mask);
    v[5] = vec_sel(q1, vec_packsu(qh.strong1, ql.strong1), aq);
    v[6] = vec_sel(q2, vec_packsu(qh.strong2, ql.strong2), aq);
}

static void v_loop_filter_luma_intra(uint8_t *pix, ptrdiff_t stride, int alpha, int beta)
{
    vec_u8 v[8];
    for (int i = 0; i < 8; i++)
        v[i] = vec_ld(0, pix + (i - 4) * stride);
    intra_luma(v, alpha, beta);
    for (int i = 1; i < 7; i++)
        vec_st(v[i], 0, pix + (i - 4) * stride);
}

/* The first 8 bytes of 8 vectors as columns: out[0] holds columns 0 and 1, out[1] 2 and 3, and so on. */
static av_always_inline void transpose8(const vec_u8 r[8], vec_u8 out[4])
{
    const vec_u8 a0 = vec_mergeh(r[0], r[4]), a1 = vec_mergeh(r[1], r[5]);
    const vec_u8 a2 = vec_mergeh(r[2], r[6]), a3 = vec_mergeh(r[3], r[7]);
    const vec_u8 b0 = vec_mergeh(a0, a2), b1 = vec_mergel(a0, a2);
    const vec_u8 b2 = vec_mergeh(a1, a3), b3 = vec_mergel(a1, a3);
    out[0] = vec_mergeh(b0, b2);
    out[1] = vec_mergel(b0, b2);
    out[2] = vec_mergeh(b1, b3);
    out[3] = vec_mergel(b1, b3);
}

static av_always_inline void store_words(vec_u8 v, uint8_t *dst, const int odd)
{
    const vec_u32 w = (vec_u32)v;
    if (odd) {
        vec_ste(vec_splat(w, 2), 0, (unsigned int *)dst);
        vec_ste(vec_splat(w, 3), 4, (unsigned int *)dst);
    } else {
        vec_ste(vec_splat(w, 0), 0, (unsigned int *)dst);
        vec_ste(vec_splat(w, 1), 4, (unsigned int *)dst);
    }
}

static void h_loop_filter_luma_intra(uint8_t *pix, ptrdiff_t stride, int alpha, int beta)
{
    vec_u8 rows[16], top[4], bottom[4], v[8];
    uint8_t *const left = pix - 4;
    for (int i = 0; i < 16; i++)
        rows[i] = load_u(left + i * stride);
    transpose8(rows, top);
    transpose8(rows + 8, bottom);
    const vec_u8 firsts = (vec_u8){ 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 };
    const vec_u8 seconds = (vec_u8){ 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31 };
    for (int i = 0; i < 4; i++) {
        v[2 * i] = vec_perm(top[i], bottom[i], firsts);
        v[2 * i + 1] = vec_perm(top[i], bottom[i], seconds);
    }
    intra_luma(v, alpha, beta);
    /* back into rows: the columns' first halves are rows 0 to 7 */
    transpose8(v, top);
    for (int i = 0; i < 8; i++)
        v[i] = vec_sld(v[i], v[i], 8);
    transpose8(v, bottom);
    for (int i = 0; i < 4; i++) {
        store_words(top[i], left + (2 * i) * stride, 0);
        store_words(top[i], left + (2 * i + 1) * stride, 1);
        store_words(bottom[i], left + (8 + 2 * i) * stride, 0);
        store_words(bottom[i], left + (8 + 2 * i + 1) * stride, 1);
    }
}

/* ---- the chroma edge filters, 8 pixels along the edge */

static av_always_inline void chroma_normal(vec_u8 p1, vec_u8 *p0, vec_u8 *q0, vec_u8 q1, int alpha, int beta,
                                           const int8_t *tc0)
{
    vec_u8 alphavec, betavec;
    limits(alpha, beta, &alphavec, &betavec);
    const vec_u8 mask8 = deblock_mask(*p0, p1, *q0, q1, alphavec, betavec);
    /* each limit for two pixels */
    vec_s8 pairs = (vec_s8)load_u((const uint8_t *)tc0);
    pairs = vec_mergeh(pairs, pairs);
    const vec_s16 tc = vec_unpackh(pairs);
    LOAD_ZERO;
    const vec_s16 mask = vec_and((vec_s16)vec_mergeh(mask8, mask8), (vec_s16)vec_cmpgt(tc, zero_s16v));
    const vec_s16 a = high_half(*p0), b = high_half(*q0);
    vec_s16 delta = vec_add(vec_sl(vec_sub(b, a), vec_splat_u16(2)), vec_sub(high_half(p1), high_half(q1)));
    delta = vec_sra(vec_add(delta, vec_splat_s16(4)), vec_splat_u16(3));
    delta = vec_min(vec_max(delta, vec_sub(zero_s16v, tc)), tc);
    delta = vec_and(delta, mask);
    const vec_s16 np = vec_add(a, delta), nq = vec_sub(b, delta);
    *p0 = vec_packsu(np, np);
    *q0 = vec_packsu(nq, nq);
}

static av_always_inline void chroma_intra(vec_u8 p1, vec_u8 *p0, vec_u8 *q0, vec_u8 q1, int alpha, int beta)
{
    vec_u8 alphavec, betavec;
    limits(alpha, beta, &alphavec, &betavec);
    const vec_u8 mask = deblock_mask(*p0, p1, *q0, q1, alphavec, betavec);
    const vec_u16 one = vec_splat_u16(1), two = vec_splat_u16(2);
    const vec_s16 k2 = vec_splat_s16(2);
    const vec_s16 a = high_half(p1), b = high_half(*p0), c = high_half(*q0), d = high_half(q1);
    const vec_s16 np = vec_sra(vec_add(vec_add(vec_sl(a, one), b), vec_add(d, k2)), two);
    const vec_s16 nq = vec_sra(vec_add(vec_add(vec_sl(d, one), c), vec_add(a, k2)), two);
    *p0 = vec_sel(*p0, vec_packsu(np, np), mask);
    *q0 = vec_sel(*q0, vec_packsu(nq, nq), mask);
}

static void v_loop_filter_chroma(uint8_t *pix, ptrdiff_t stride, int alpha, int beta, int8_t *tc0)
{
    vec_u8 p0 = load_u(pix - stride), q0 = load_u(pix);
    chroma_normal(load_u(pix - 2 * stride), &p0, &q0, load_u(pix + stride), alpha, beta, tc0);
    store8(p0, pix - stride);
    store8(q0, pix);
}

static void v_loop_filter_chroma_intra(uint8_t *pix, ptrdiff_t stride, int alpha, int beta)
{
    vec_u8 p0 = load_u(pix - stride), q0 = load_u(pix);
    chroma_intra(load_u(pix - 2 * stride), &p0, &q0, load_u(pix + stride), alpha, beta);
    store8(p0, pix - stride);
    store8(q0, pix);
}

/* The two columns each side of a vertical edge, 8 rows, as p1 p0 q0 q1. */
static av_always_inline void chroma_columns(const uint8_t *pix, ptrdiff_t stride, vec_u8 c[4])
{
    vec_u8 rows[8], out[4];
    for (int i = 0; i < 8; i++)
        rows[i] = load_u(pix - 2 + i * stride);
    transpose8(rows, out);
    c[0] = out[0];
    c[1] = vec_sld(out[0], out[0], 8);
    c[2] = out[1];
    c[3] = vec_sld(out[1], out[1], 8);
}

#define STORE_PAIR(i)                                                                    \
    vec_ste(vec_splat(p0, i), 0, (unsigned char *)(pix + (i) * stride - 1));             \
    vec_ste(vec_splat(q0, i), 0, (unsigned char *)(pix + (i) * stride));

static av_always_inline void store_chroma_columns(uint8_t *pix, ptrdiff_t stride, vec_u8 p0, vec_u8 q0)
{
    STORE_PAIR(0) STORE_PAIR(1) STORE_PAIR(2) STORE_PAIR(3)
    STORE_PAIR(4) STORE_PAIR(5) STORE_PAIR(6) STORE_PAIR(7)
}

static void h_loop_filter_chroma(uint8_t *pix, ptrdiff_t stride, int alpha, int beta, int8_t *tc0)
{
    vec_u8 c[4];
    chroma_columns(pix, stride, c);
    chroma_normal(c[0], &c[1], &c[2], c[3], alpha, beta, tc0);
    store_chroma_columns(pix, stride, c[1], c[2]);
}

static void h_loop_filter_chroma_intra(uint8_t *pix, ptrdiff_t stride, int alpha, int beta)
{
    vec_u8 c[4];
    chroma_columns(pix, stride, c);
    chroma_intra(c[0], &c[1], &c[2], c[3], alpha, beta);
    store_chroma_columns(pix, stride, c[1], c[2]);
}

/* ---- in FFmpeg's tables */

av_cold void ff_h264dsp_init_ppc(H264DSPContext *c, const int bit_depth, const int chroma_format_idc)
{
    if (bit_depth != 8 || !xenon_wanted())
        return;
    c->idct_add        = idct_add;
    c->idct_add16      = idct_add16;
    c->idct_add16intra = idct_add16intra;
    c->idct_dc_add     = idct_dc_add;
    c->idct8_dc_add    = idct8_dc_add;
    c->idct8_add       = idct8_add;
    c->idct8_add4      = idct8_add4;
    c->v_loop_filter_luma       = v_loop_filter_luma;
    c->h_loop_filter_luma       = h_loop_filter_luma;
    c->v_loop_filter_luma_intra = v_loop_filter_luma_intra;
    c->h_loop_filter_luma_intra = h_loop_filter_luma_intra;
    if (chroma_format_idc <= 1) {
        c->idct_add8                  = idct_add8;
        c->v_loop_filter_chroma       = v_loop_filter_chroma;
        c->h_loop_filter_chroma       = h_loop_filter_chroma;
        c->v_loop_filter_chroma_intra = v_loop_filter_chroma_intra;
        c->h_loop_filter_chroma_intra = h_loop_filter_chroma_intra;
    }
}

#define QPEL_SET(TAB, IDX, NAME, W)                                                        \
    c->TAB[IDX][ 0] = NAME##W##_mc00; c->TAB[IDX][ 1] = NAME##W##_mc10;                   \
    c->TAB[IDX][ 2] = NAME##W##_mc20; c->TAB[IDX][ 3] = NAME##W##_mc30;                   \
    c->TAB[IDX][ 4] = NAME##W##_mc01; c->TAB[IDX][ 5] = NAME##W##_mc11;                   \
    c->TAB[IDX][ 6] = NAME##W##_mc21; c->TAB[IDX][ 7] = NAME##W##_mc31;                   \
    c->TAB[IDX][ 8] = NAME##W##_mc02; c->TAB[IDX][ 9] = NAME##W##_mc12;                   \
    c->TAB[IDX][10] = NAME##W##_mc22; c->TAB[IDX][11] = NAME##W##_mc32;                   \
    c->TAB[IDX][12] = NAME##W##_mc03; c->TAB[IDX][13] = NAME##W##_mc13;                   \
    c->TAB[IDX][14] = NAME##W##_mc23; c->TAB[IDX][15] = NAME##W##_mc33;

av_cold void ff_h264qpel_init_ppc(H264QpelContext *c, int bit_depth)
{
    if (bit_depth != 8 || !xenon_wanted())
        return;
    QPEL_SET(put_h264_qpel_pixels_tab, 0, put_qpel, 16)
    QPEL_SET(avg_h264_qpel_pixels_tab, 0, avg_qpel, 16)
    QPEL_SET(put_h264_qpel_pixels_tab, 1, put_qpel, 8)
    QPEL_SET(avg_h264_qpel_pixels_tab, 1, avg_qpel, 8)
}

av_cold void ff_h264chroma_init_ppc(H264ChromaContext *c, int bit_depth)
{
    if (bit_depth != 8 || !xenon_wanted())
        return;
    c->put_h264_chroma_pixels_tab[0] = put_chroma8;
    c->avg_h264_chroma_pixels_tab[0] = avg_chroma8;
    c->put_h264_chroma_pixels_tab[1] = put_chroma4;
    c->avg_h264_chroma_pixels_tab[1] = avg_chroma4;
}
