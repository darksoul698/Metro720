#pragma once
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

extern uint32_t xsdk_tiled_2d(uint32_t x, uint32_t y, uint32_t pitch_texels, uint32_t bytes_per_texel_log2);

enum {
        AUR_SMALL_W = 224,
        AUR_SMALL_H = 304,
        AUR_BIG_W = 448,
        AUR_BIG_H = 608,
        AUR_HDR_BYTES = 8,
        AUR_SMALL_BYTES = AUR_SMALL_W * AUR_SMALL_H * 3,
        AUR_BIG_BYTES = AUR_BIG_W * AUR_BIG_H * 3,
        AUR_DXT1_BLOCKS_W = BG_W / 4,
        AUR_DXT1_BLOCKS_H = BG_H / 4,
        AUR_BGA_DATA_BYTES = AUR_DXT1_BLOCKS_W * AUR_DXT1_BLOCKS_H * 8,
        AUR_MAX_DIRS = 768,
};

static const char aur_cov_magic[AUR_HDR_BYTES] = { 'M', 'D', 'A', 'U', 'R', 'C', 'V', '1' };
static const char aur_bga_magic[AUR_HDR_BYTES] = { 'M', 'D', 'A', 'U', 'R', 'D', 'X', '1' };

typedef struct {
        uint32_t title_id;
        char dir_path[192];
} AurDirEntry;

static volatile int aur_import_busy;
static volatile int aur_msg_frames;
static volatile uint32_t aur_bg_gen;
static volatile uint8_t aur_cov_dirty[MAX_GAMES];
static char aur_status_msg[96];

static inline uint32_t aur_be32(const uint8_t *p)
{
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline bool aur_write_all(int fd, const void *buf, size_t len)
{
        const uint8_t *p = (const uint8_t *)buf;
        size_t done = 0;
        while (done < len) {
                const ssize_t n = write(fd, p + done, len - done);
                if (n <= 0)
                        return false;
                done += (size_t)n;
        }
        return true;
}

static inline void aur_endian_swap(uint8_t *b, uint32_t len, uint32_t endian)
{
        if (endian == 1u) {
                for (uint32_t i = 0; i + 1u < len; i += 2u) {
                        const uint8_t t = b[i];
                        b[i] = b[i + 1u];
                        b[i + 1u] = t;
                }
        } else if (endian == 2u) {
                for (uint32_t i = 0; i + 3u < len; i += 4u) {
                        const uint8_t t0 = b[i], t1 = b[i + 1u];
                        b[i] = b[i + 3u];
                        b[i + 1u] = b[i + 2u];
                        b[i + 2u] = t1;
                        b[i + 3u] = t0;
                }
        } else if (endian == 3u) {
                for (uint32_t i = 0; i + 3u < len; i += 4u) {
                        const uint8_t t0 = b[i], t1 = b[i + 1u];
                        b[i] = b[i + 2u];
                        b[i + 1u] = b[i + 3u];
                        b[i + 2u] = t0;
                        b[i + 3u] = t1;
                }
        }
}

static inline void aur_dxt1_colors(const uint8_t *b, uint8_t r[4], uint8_t g[4], uint8_t bl[4])
{
        const uint16_t c0 = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
        const uint16_t c1 = (uint16_t)b[2] | ((uint16_t)b[3] << 8);
        const uint32_t r0 = (c0 >> 11) & 31u, g0 = (c0 >> 5) & 63u, b0 = c0 & 31u;
        const uint32_t r1 = (c1 >> 11) & 31u, g1 = (c1 >> 5) & 63u, b1 = c1 & 31u;
        r[0] = (uint8_t)((r0 << 3) | (r0 >> 2));
        g[0] = (uint8_t)((g0 << 2) | (g0 >> 4));
        bl[0] = (uint8_t)((b0 << 3) | (b0 >> 2));
        r[1] = (uint8_t)((r1 << 3) | (r1 >> 2));
        g[1] = (uint8_t)((g1 << 2) | (g1 >> 4));
        bl[1] = (uint8_t)((b1 << 3) | (b1 >> 2));
        if (c0 > c1) {
                r[2] = (uint8_t)((2u * r[0] + r[1] + 1u) / 3u);
                g[2] = (uint8_t)((2u * g[0] + g[1] + 1u) / 3u);
                bl[2] = (uint8_t)((2u * bl[0] + bl[1] + 1u) / 3u);
                r[3] = (uint8_t)((r[0] + 2u * r[1] + 1u) / 3u);
                g[3] = (uint8_t)((g[0] + 2u * g[1] + 1u) / 3u);
                bl[3] = (uint8_t)((bl[0] + 2u * bl[1] + 1u) / 3u);
        } else {
                r[2] = (uint8_t)((r[0] + r[1]) >> 1);
                g[2] = (uint8_t)((g[0] + g[1]) >> 1);
                bl[2] = (uint8_t)((bl[0] + bl[1]) >> 1);
                r[3] = 0;
                g[3] = 0;
                bl[3] = 0;
        }
}

static inline void aur_encode_dxt1_block(const uint8_t *rgba, uint32_t stride_px, uint8_t out_blk[8])
{
        uint32_t min_r = 255u, min_g = 255u, min_b = 255u;
        uint32_t max_r = 0u, max_g = 0u, max_b = 0u;
        for (uint32_t py = 0; py < 4u; py++) {
                const uint8_t *row = rgba + (size_t)py * stride_px * 4u;
                for (uint32_t px = 0; px < 4u; px++) {
                        const uint32_t pr = row[px * 4u + 0u], pg = row[px * 4u + 1u], pb = row[px * 4u + 2u];
                        if (pr < min_r) min_r = pr;
                        if (pg < min_g) min_g = pg;
                        if (pb < min_b) min_b = pb;
                        if (pr > max_r) max_r = pr;
                        if (pg > max_g) max_g = pg;
                        if (pb > max_b) max_b = pb;
                }
        }
        const uint32_t ir = (max_r - min_r) >> 4, ig = (max_g - min_g) >> 4, ib = (max_b - min_b) >> 4;
        if (min_r + ir <= max_r - ir) { min_r += ir; max_r -= ir; }
        if (min_g + ig <= max_g - ig) { min_g += ig; max_g -= ig; }
        if (min_b + ib <= max_b - ib) { min_b += ib; max_b -= ib; }

        uint16_t c0 = (uint16_t)(((max_r >> 3) << 11) | ((max_g >> 2) << 5) | (max_b >> 3));
        uint16_t c1 = (uint16_t)(((min_r >> 3) << 11) | ((min_g >> 2) << 5) | (min_b >> 3));
        if (c0 < c1) {
                const uint16_t tmp = c0;
                c0 = c1;
                c1 = tmp;
        }
        out_blk[0] = (uint8_t)(c0 & 0xFFu);
        out_blk[1] = (uint8_t)(c0 >> 8);
        out_blk[2] = (uint8_t)(c1 & 0xFFu);
        out_blk[3] = (uint8_t)(c1 >> 8);
        if (c0 == c1) {
                memset(out_blk + 4, 0, 4);
                return;
        }
        uint8_t pr[4], pg[4], pb[4];
        aur_dxt1_colors(out_blk, pr, pg, pb);
        for (uint32_t py = 0; py < 4u; py++) {
                const uint8_t *row = rgba + (size_t)py * stride_px * 4u;
                uint8_t bits = 0;
                for (uint32_t px = 0; px < 4u; px++) {
                        const int rr = (int)row[px * 4u + 0u], gg = (int)row[px * 4u + 1u], bb = (int)row[px * 4u + 2u];
                        uint32_t best = 0u;
                        int best_d = 0x7FFFFFFF;
                        for (uint32_t k = 0; k < 4u; k++) {
                                const int dr = rr - (int)pr[k], dg = gg - (int)pg[k], db = bb - (int)pb[k];
                                const int d = dr * dr + dg * dg + db * db;
                                if (d < best_d) {
                                        best_d = d;
                                        best = k;
                                }
                        }
                        bits |= (uint8_t)(best << (px * 2u));
                }
                out_blk[4u + py] = bits;
        }
}

/* Leitura instantanea da capa importada do Aurora (.aur) */
static bool aur_cover_read(uint32_t title_id, bool featured, CoverImage *image)
{
        char path[64];
        cover_path(title_id, "aur", path, sizeof path);
        const int fd = open(path, O_RDONLY);
        if (fd < 0)
                return false;
        struct stat info;
        char magic[AUR_HDR_BYTES];
        bool good = fstat(fd, &info) == 0 &&
                info.st_size == (off_t)(AUR_HDR_BYTES + AUR_SMALL_BYTES + AUR_BIG_BYTES) &&
                read(fd, magic, sizeof magic) == (ssize_t)sizeof magic &&
                memcmp(magic, aur_cov_magic, sizeof magic) == 0;
        if (good) {
                image->texels = calloc((size_t)TEX_W * TEX_H, sizeof *image->texels);
                good = image->texels &&
                        read_rgb(fd, AUR_SMALL_W, AUR_SMALL_H, image->texels + (size_t)COVER_CROP * TEX_W, TEX_W);
        }
        if (good && featured) {
                image->big = calloc((size_t)BIGTEX_W * BIGTEX_H, sizeof *image->big);
                if (image->big && read_rgb(fd, AUR_BIG_W, AUR_BIG_H, image->big, BIGTEX_W)) {
                        image->big_u = (float)AUR_BIG_W / (float)BIGTEX_W;
                        image->big_v = (float)AUR_BIG_H / (float)BIGTEX_H;
                } else {
                        free(image->big);
                        image->big = NULL;
                }
        }
        close(fd);
        if (!good) {
                free(image->texels);
                image->texels = NULL;
                return false;
        }
        image->w = AUR_SMALL_W;
        image->h = COVER_CROP + AUR_SMALL_H;
        return true;
}

/* Leitura instantanea do wallpaper importado do Aurora (.bga -> 1280x720 A8R8G8B8 em ~5 ms) */
static uint32_t *aur_bga_load(uint32_t title_id)
{
        char path[64];
        cover_path(title_id, "bga", path, sizeof path);
        const int fd = open(path, O_RDONLY);
        if (fd < 0)
                return NULL;
        struct stat info;
        char magic[AUR_HDR_BYTES];
        if (fstat(fd, &info) != 0 || info.st_size != (off_t)(AUR_HDR_BYTES + AUR_BGA_DATA_BYTES) ||
            read(fd, magic, sizeof magic) != (ssize_t)sizeof magic ||
            memcmp(magic, aur_bga_magic, sizeof magic) != 0) {
                close(fd);
                return NULL;
        }
        uint8_t *dxt = malloc(AUR_BGA_DATA_BYTES);
        if (!dxt || read(fd, dxt, AUR_BGA_DATA_BYTES) != (ssize_t)AUR_BGA_DATA_BYTES) {
                free(dxt);
                close(fd);
                return NULL;
        }
        close(fd);
        uint32_t *out = malloc((size_t)BG_W * (size_t)BG_H * sizeof(uint32_t));
        if (!out) {
                free(dxt);
                return NULL;
        }
        for (uint32_t by = 0; by < AUR_DXT1_BLOCKS_H; by++) {
                for (uint32_t bx = 0; bx < AUR_DXT1_BLOCKS_W; bx++) {
                        const uint8_t *blk = dxt + ((size_t)by * AUR_DXT1_BLOCKS_W + bx) * 8u;
                        uint8_t r[4], g[4], bl[4];
                        aur_dxt1_colors(blk, r, g, bl);
                        for (uint32_t py = 0; py < 4u; py++) {
                                const uint8_t bits = blk[4u + py];
                                uint32_t *dst = out + (size_t)(by * 4u + py) * BG_W + (size_t)bx * 4u;
                                for (uint32_t px = 0; px < 4u; px++) {
                                        const uint32_t c = (bits >> (px * 2u)) & 3u;
                                        dst[px] = 0xFF000000u | ((uint32_t)r[c] << 16) | ((uint32_t)g[c] << 8) | bl[c];
                                }
                        }
                }
        }
        free(dxt);
        return out;
}

typedef struct {
        uint32_t w, h, gpu_fmt, endian, pitch_texels, data_size;
        bool tiled;
        uint8_t *raw;
} AurRawAsset;

static bool aur_rxea_open(const char *path, AurRawAsset *a)
{
        memset(a, 0, sizeof *a);
        const int fd = open(path, O_RDONLY);
        if (fd < 0)
                return false;
        struct stat st;
        if (fstat(fd, &st) != 0 || st.st_size <= 0x800 || st.st_size > 10 * 1024 * 1024) {
                close(fd);
                return false;
        }
        uint8_t *hdr = malloc(0x800);
        if (!hdr || read(fd, hdr, 0x800) != 0x800 || memcmp(hdr, "RXEA", 4) != 0) {
                free(hdr);
                close(fd);
                return false;
        }
        for (uint32_t off = 0x10; off + 0x44u <= 0x800u; off += 0x40u) {
                const uint32_t rel_off = aur_be32(hdr + off + 0x04u);
                const uint32_t size = aur_be32(hdr + off + 0x08u);
                if (size < 64u || size > 8u * 1024u * 1024u)
                        continue;
                const uint32_t f0 = aur_be32(hdr + off + 0x2Cu);
                const uint32_t f1 = aur_be32(hdr + off + 0x30u);
                const uint32_t f2 = aur_be32(hdr + off + 0x34u);
                if ((f0 & 3u) != 2u)
                        continue;
                const uint32_t w = (f2 & 0x1FFFu) + 1u;
                const uint32_t h = ((f2 >> 13) & 0x1FFFu) + 1u;
                const uint32_t fmt = f1 & 0x3Fu;
                if (w < 64u || w > 2048u || h < 64u || h > 2048u)
                        continue;
                if (fmt != 18u && fmt != 19u && fmt != 20u && fmt != 6u && fmt != 4u)
                        continue;
                if ((int64_t)0x800 + (int64_t)rel_off + (int64_t)size > (int64_t)st.st_size)
                        continue;
                uint8_t *raw = malloc(size);
                if (!raw)
                        break;
                if (lseek(fd, (off_t)(0x800u + rel_off), SEEK_SET) < 0 || read(fd, raw, size) != (ssize_t)size) {
                        free(raw);
                        continue;
                }
                free(hdr);
                close(fd);
                a->w = w;
                a->h = h;
                a->gpu_fmt = fmt;
                a->endian = (f1 >> 6) & 3u;
                a->pitch_texels = ((f0 >> 22) & 0x1FFu) << 5;
                a->tiled = (f0 & 0x80000000u) != 0;
                a->data_size = size;
                a->raw = raw;
                return true;
        }
        free(hdr);
        close(fd);
        return false;
}

static uint32_t aur_calc_pitch_blocks(const AurRawAsset *a, uint32_t blocks_w, uint32_t block_log2, uint32_t bytes_log2)
{
        uint32_t pb = a->pitch_texels >> block_log2;
        if (a->tiled) {
                if (pb < blocks_w)
                        pb = blocks_w;
                pb = (pb + 31u) & ~31u;
        } else if (pb < blocks_w) {
                const uint32_t aligned = (((blocks_w << bytes_log2) + 255u) & ~255u) >> bytes_log2;
                const uint32_t blocks_h = (a->h + (1u << block_log2) - 1u) >> block_log2;
                pb = ((uint64_t)aligned * blocks_h << bytes_log2) <= a->data_size ? aligned : blocks_w;
        }
        return pb;
}

static uint8_t *aur_decode_rgba(const AurRawAsset *a)
{
        const uint32_t block_log2 = (a->gpu_fmt >= 18u && a->gpu_fmt <= 20u) ? 2u : 0u;
        const uint32_t bytes_log2 = a->gpu_fmt == 18u ? 3u : (a->gpu_fmt == 19u || a->gpu_fmt == 20u) ? 4u : a->gpu_fmt == 6u ? 2u : 1u;
        const uint32_t block_bytes = 1u << bytes_log2;
        const uint32_t blocks_w = (a->w + (1u << block_log2) - 1u) >> block_log2;
        const uint32_t blocks_h = (a->h + (1u << block_log2) - 1u) >> block_log2;
        const uint32_t pitch_blocks = aur_calc_pitch_blocks(a, blocks_w, block_log2, bytes_log2);

        uint8_t *rgba = calloc((size_t)a->w * (size_t)a->h, 4u);
        if (!rgba)
                return NULL;

        for (uint32_t by = 0; by < blocks_h; by++) {
                for (uint32_t bx = 0; bx < blocks_w; bx++) {
                        const uint32_t off = a->tiled ? xsdk_tiled_2d(bx, by, pitch_blocks, bytes_log2)
                                                      : ((by * pitch_blocks + bx) << bytes_log2);
                        if (off + block_bytes > a->data_size)
                                continue;
                        uint8_t blk[16];
                        memcpy(blk, a->raw + off, block_bytes);
                        aur_endian_swap(blk, block_bytes, a->endian);

                        if (a->gpu_fmt == 6u) {
                                uint8_t *p = rgba + ((size_t)by * a->w + bx) * 4u;
                                p[0] = blk[2];
                                p[1] = blk[1];
                                p[2] = blk[0];
                                p[3] = 255u;
                        } else if (a->gpu_fmt == 4u) {
                                const uint16_t c = (uint16_t)blk[0] | ((uint16_t)blk[1] << 8);
                                uint8_t *p = rgba + ((size_t)by * a->w + bx) * 4u;
                                const uint32_t r5 = (c >> 11) & 31u, g6 = (c >> 5) & 63u, b5 = c & 31u;
                                p[0] = (uint8_t)((r5 << 3) | (r5 >> 2));
                                p[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
                                p[2] = (uint8_t)((b5 << 3) | (b5 >> 2));
                                p[3] = 255u;
                        } else {
                                const uint8_t *cblk = a->gpu_fmt == 18u ? blk : blk + 8u;
                                uint8_t r[4], g[4], bl[4];
                                aur_dxt1_colors(cblk, r, g, bl);
                                for (uint32_t py = 0; py < 4u; py++) {
                                        const uint32_t yy = by * 4u + py;
                                        if (yy >= a->h)
                                                break;
                                        const uint8_t bits = cblk[4u + py];
                                        for (uint32_t px = 0; px < 4u; px++) {
                                                const uint32_t xx = bx * 4u + px;
                                                if (xx >= a->w)
                                                        break;
                                                const uint32_t code = (bits >> (px * 2u)) & 3u;
                                                uint8_t *p = rgba + ((size_t)yy * a->w + xx) * 4u;
                                                p[0] = r[code];
                                                p[1] = g[code];
                                                p[2] = bl[code];
                                                p[3] = 255u;
                                        }
                                }
                        }
                }
        }
        return rgba;
}

static void aur_resample_rgb(const uint8_t *rgba, uint32_t sw_full, uint32_t sx0, uint32_t sy0, uint32_t sw, uint32_t sh,
                             uint32_t dw, uint32_t dh, uint8_t *out_rgb)
{
        float cw = (float)sw, ch = (float)sh;
        if (cw * (float)dh > ch * (float)dw)
                cw = ch * (float)dw / (float)dh;
        else
                ch = cw * (float)dh / (float)dw;
        const float ox = (float)sx0 + ((float)sw - cw) * 0.5f;
        const float oy = (float)sy0 + ((float)sh - ch) * 0.5f;

        for (uint32_t y = 0; y < dh; y++) {
                const float fy = oy + ((float)y + 0.5f) * ch / (float)dh - 0.5f;
                int y0 = (int)fy;
                const float ty = fy - (float)y0;
                int y1 = y0 + 1;
                if (y0 < (int)sy0) y0 = (int)sy0;
                if (y1 < (int)sy0) y1 = (int)sy0;
                if (y0 >= (int)(sy0 + sh)) y0 = (int)(sy0 + sh) - 1;
                if (y1 >= (int)(sy0 + sh)) y1 = (int)(sy0 + sh) - 1;

                for (uint32_t x = 0; x < dw; x++) {
                        const float fx = ox + ((float)x + 0.5f) * cw / (float)dw - 0.5f;
                        int x0 = (int)fx;
                        const float tx = fx - (float)x0;
                        int x1 = x0 + 1;
                        if (x0 < (int)sx0) x0 = (int)sx0;
                        if (x1 < (int)sx0) x1 = (int)sx0;
                        if (x0 >= (int)(sx0 + sw)) x0 = (int)(sx0 + sw) - 1;
                        if (x1 >= (int)(sx0 + sw)) x1 = (int)(sx0 + sw) - 1;

                        const uint8_t *p00 = rgba + ((size_t)y0 * sw_full + (size_t)x0) * 4u;
                        const uint8_t *p10 = rgba + ((size_t)y0 * sw_full + (size_t)x1) * 4u;
                        const uint8_t *p01 = rgba + ((size_t)y1 * sw_full + (size_t)x0) * 4u;
                        const uint8_t *p11 = rgba + ((size_t)y1 * sw_full + (size_t)x1) * 4u;
                        uint8_t *dst = out_rgb + ((size_t)y * dw + x) * 3u;
                        for (uint32_t c = 0; c < 3u; c++) {
                                const float top = (float)p00[c] + ((float)p10[c] - (float)p00[c]) * tx;
                                const float bot = (float)p01[c] + ((float)p11[c] - (float)p01[c]) * tx;
                                int v = (int)(top + (bot - top) * ty + 0.5f);
                                if (v < 0) v = 0;
                                if (v > 255) v = 255;
                                dst[c] = (uint8_t)v;
                        }
                }
        }
}

static bool aur_import_cover_file(uint32_t tid, const char *asset_path)
{
        AurRawAsset a;
        if (!aur_rxea_open(asset_path, &a))
                return false;
        uint8_t *rgba = aur_decode_rgba(&a);
        free(a.raw);
        if (!rgba)
                return false;

        uint32_t sx0 = 0, sw = a.w;
        if ((float)a.w > (float)a.h * 1.2f) {
                sx0 = (uint32_t)((float)a.w * 0.52667f + 0.5f);
                if (sx0 + 32u < a.w)
                        sw = a.w - sx0;
                else
                        sx0 = 0;
        }
        uint8_t *small_rgb = malloc(AUR_SMALL_BYTES);
        uint8_t *big_rgb = malloc(AUR_BIG_BYTES);
        bool ok = false;
        if (small_rgb && big_rgb) {
                aur_resample_rgb(rgba, a.w, sx0, 0, sw, a.h, AUR_SMALL_W, AUR_SMALL_H, small_rgb);
                aur_resample_rgb(rgba, a.w, sx0, 0, sw, a.h, AUR_BIG_W, AUR_BIG_H, big_rgb);
                char dst[64], tmp[64];
                cover_path(tid, "aur", dst, sizeof dst);
                cover_path(tid, "aut", tmp, sizeof tmp);
                const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (fd >= 0) {
                        ok = aur_write_all(fd, aur_cov_magic, AUR_HDR_BYTES) &&
                             aur_write_all(fd, small_rgb, AUR_SMALL_BYTES) &&
                             aur_write_all(fd, big_rgb, AUR_BIG_BYTES);
                        close(fd);
                        if (ok) {
                                (void)unlink(dst);
                                ok = rename(tmp, dst) == 0;
                        }
                        if (!ok)
                                (void)unlink(tmp);
                }
        }
        free(small_rgb);
        free(big_rgb);
        free(rgba);
        return ok;
}

static bool aur_import_bg_file(uint32_t tid, const char *asset_path)
{
        AurRawAsset a;
        if (!aur_rxea_open(asset_path, &a))
                return false;

        uint8_t *dxt_out = malloc(AUR_BGA_DATA_BYTES);
        if (!dxt_out) {
                free(a.raw);
                return false;
        }

        if (a.w == BG_W && a.h == BG_H && a.gpu_fmt == 18u) {
                /* Fast-path sem perda: copia blocos DXT1 1280x720 originais do Aurora desfazendo apenas o tiling */
                const uint32_t pitch_blocks = aur_calc_pitch_blocks(&a, AUR_DXT1_BLOCKS_W, 2u, 3u);
                memset(dxt_out, 0, AUR_BGA_DATA_BYTES);
                for (uint32_t by = 0; by < AUR_DXT1_BLOCKS_H; by++) {
                        for (uint32_t bx = 0; bx < AUR_DXT1_BLOCKS_W; bx++) {
                                const uint32_t off = a.tiled ? xsdk_tiled_2d(bx, by, pitch_blocks, 3u)
                                                             : ((by * pitch_blocks + bx) << 3u);
                                if (off + 8u > a.data_size)
                                        continue;
                                uint8_t *dst_blk = dxt_out + ((size_t)by * AUR_DXT1_BLOCKS_W + bx) * 8u;
                                memcpy(dst_blk, a.raw + off, 8u);
                                aur_endian_swap(dst_blk, 8u, a.endian);
                        }
                }
                free(a.raw);
        } else {
                uint8_t *rgba = aur_decode_rgba(&a);
                free(a.raw);
                if (!rgba) {
                        free(dxt_out);
                        return false;
                }
                uint8_t *rgb720 = malloc((size_t)BG_W * (size_t)BG_H * 3u);
                uint8_t *rgba720 = malloc((size_t)BG_W * (size_t)BG_H * 4u);
                if (!rgb720 || !rgba720) {
                        free(rgb720);
                        free(rgba720);
                        free(rgba);
                        free(dxt_out);
                        return false;
                }
                aur_resample_rgb(rgba, a.w, 0, 0, a.w, a.h, BG_W, BG_H, rgb720);
                free(rgba);
                for (size_t p = 0; p < (size_t)BG_W * (size_t)BG_H; p++) {
                        rgba720[p * 4u + 0u] = rgb720[p * 3u + 0u];
                        rgba720[p * 4u + 1u] = rgb720[p * 3u + 1u];
                        rgba720[p * 4u + 2u] = rgb720[p * 3u + 2u];
                        rgba720[p * 4u + 3u] = 255u;
                }
                free(rgb720);
                for (uint32_t by = 0; by < AUR_DXT1_BLOCKS_H; by++) {
                        for (uint32_t bx = 0; bx < AUR_DXT1_BLOCKS_W; bx++) {
                                const uint8_t *src = rgba720 + ((size_t)by * 4u * BG_W + (size_t)bx * 4u) * 4u;
                                aur_encode_dxt1_block(src, BG_W, dxt_out + ((size_t)by * AUR_DXT1_BLOCKS_W + bx) * 8u);
                        }
                }
                free(rgba720);
        }

        char dst[64], tmp[64];
        cover_path(tid, "bga", dst, sizeof dst);
        cover_path(tid, "bgt", tmp, sizeof tmp);
        bool ok = false;
        const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0) {
                ok = aur_write_all(fd, aur_bga_magic, AUR_HDR_BYTES) &&
                     aur_write_all(fd, dxt_out, AUR_BGA_DATA_BYTES);
                close(fd);
                if (ok) {
                        (void)unlink(dst);
                        ok = rename(tmp, dst) == 0;
                }
                if (!ok)
                        (void)unlink(tmp);
        }
        free(dxt_out);
        return ok;
}

static bool aur_find_in_dir(const char *dir_path, const char *prefix2, char *out, size_t out_sz)
{
        DIR *sd = opendir(dir_path);
        if (!sd)
                return false;
        struct dirent *fent;
        while ((fent = readdir(sd)) != NULL) {
                const size_t len = strlen(fent->d_name);
                if (len > 6u && strncasecmp(fent->d_name, prefix2, 2u) == 0 &&
                    strcasecmp(fent->d_name + len - 6u, ".asset") == 0) {
                        const int n = snprintf(out, out_sz, "%s/%s", dir_path, fent->d_name);
                        closedir(sd);
                        return n > 0 && (size_t)n < out_sz;
                }
        }
        closedir(sd);
        return false;
}

static void *aur_import_worker(void *arg)
{
        const bool force = arg != NULL;
        (void)xsdk_thread_move(PLACE_ASSETS);

        AurDirEntry *dirs = calloc(AUR_MAX_DIRS, sizeof *dirs);
        if (!dirs) {
                __atomic_store_n(&aur_import_busy, 0, __ATOMIC_RELEASE);
                return NULL;
        }

        static const char *const roots[] = {
                "Hdd1:/Aurora/Data/GameData",
                "Usb0:/Aurora/Data/GameData",
                "Usb1:/Aurora/Data/GameData",
                "Hdd1:/Applications/Aurora/Data/GameData",
                "Hdd1:/Apps/Aurora/Data/GameData"
        };
        uint32_t dir_count = 0;
        for (size_t r = 0; r < sizeof roots / sizeof roots[0] && dir_count < AUR_MAX_DIRS; r++) {
                DIR *d = opendir(roots[r]);
                if (!d)
                        continue;
                struct dirent *ent;
                while ((ent = readdir(d)) != NULL && dir_count < AUR_MAX_DIRS) {
                        if (strlen(ent->d_name) < 8u)
                                continue;
                        char hex8[9];
                        memcpy(hex8, ent->d_name, 8u);
                        hex8[8] = '\0';
                        char *endp = NULL;
                        const unsigned long tid = strtoul(hex8, &endp, 16);
                        if (!endp || *endp != '\0' || tid == 0ul)
                                continue;
                        const int n = snprintf(dirs[dir_count].dir_path, sizeof dirs[dir_count].dir_path,
                                               "%s/%s", roots[r], ent->d_name);
                        if (n > 0 && (size_t)n < sizeof dirs[dir_count].dir_path) {
                                dirs[dir_count].title_id = (uint32_t)tid;
                                dir_count++;
                        }
                }
                closedir(d);
        }

        if (dir_count == 0u) {
                if (force) {
                        snprintf(aur_status_msg, sizeof aur_status_msg, "Aurora: pasta GameData nao encontrada");
                        __atomic_store_n(&aur_msg_frames, 360, __ATOMIC_RELEASE);
                }
                free(dirs);
                __atomic_store_n(&aur_import_busy, 0, __ATOMIC_RELEASE);
                return NULL;
        }

        uint32_t got_cov = 0, got_bg = 0;
        for (uint32_t i = 0; i < game_count; i++) {
                const uint32_t tid = games[i].title_id;
                if (tid == 0u)
                        continue;
                char aur_p[64], bga_p[64];
                cover_path(tid, "aur", aur_p, sizeof aur_p);
                cover_path(tid, "bga", bga_p, sizeof bga_p);
                bool need_cov = force || !file_exists(aur_p);
                bool need_bg = force || !file_exists(bga_p);
                if (!need_cov && !need_bg)
                        continue;

                for (uint32_t d = 0; d < dir_count && (need_cov || need_bg); d++) {
                        if (dirs[d].title_id != tid)
                                continue;
                        char asset_path[512];
                        if (need_cov && aur_find_in_dir(dirs[d].dir_path, "GC", asset_path, sizeof asset_path)) {
                                if (force) {
                                        snprintf(aur_status_msg, sizeof aur_status_msg,
                                                 "Aurora: importando %u/%u...", (unsigned)(i + 1u), (unsigned)game_count);
                                        __atomic_store_n(&aur_msg_frames, 360, __ATOMIC_RELEASE);
                                }
                                if (aur_import_cover_file(tid, asset_path)) {
                                        got_cov++;
                                        need_cov = false;
                                        __atomic_store_n(&aur_cov_dirty[i], 1, __ATOMIC_RELEASE);
                                }
                        }
                        if (need_bg && aur_find_in_dir(dirs[d].dir_path, "BK", asset_path, sizeof asset_path)) {
                                if (force) {
                                        snprintf(aur_status_msg, sizeof aur_status_msg,
                                                 "Aurora: importando %u/%u...", (unsigned)(i + 1u), (unsigned)game_count);
                                        __atomic_store_n(&aur_msg_frames, 360, __ATOMIC_RELEASE);
                                }
                                if (aur_import_bg_file(tid, asset_path)) {
                                        got_bg++;
                                        need_bg = false;
                                        (void)__atomic_add_fetch(&aur_bg_gen, 1u, __ATOMIC_RELEASE);
                                }
                        }
                }
        }

        if (force || got_cov > 0u || got_bg > 0u) {
                snprintf(aur_status_msg, sizeof aur_status_msg,
                         "Aurora: %u capas e %u fundos importados", (unsigned)got_cov, (unsigned)got_bg);
                __atomic_store_n(&aur_msg_frames, 360, __ATOMIC_RELEASE);
        }
        free(dirs);
        __atomic_store_n(&aur_import_busy, 0, __ATOMIC_RELEASE);
        return NULL;
}

static void aur_import_start_async(bool force)
{
        int expected = 0;
        if (!__atomic_compare_exchange_n(&aur_import_busy, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                if (force) {
                        snprintf(aur_status_msg, sizeof aur_status_msg, "Aurora: importacao em andamento...");
                        __atomic_store_n(&aur_msg_frames, 300, __ATOMIC_RELEASE);
                }
                return;
        }
        if (force) {
                snprintf(aur_status_msg, sizeof aur_status_msg, "Aurora: buscando GameData...");
                __atomic_store_n(&aur_msg_frames, 600, __ATOMIC_RELEASE);
        }
        pthread_t th;
        if (pthread_create(&th, NULL, aur_import_worker, force ? (void *)1 : NULL) == 0) {
                (void)pthread_detach(th);
        } else {
                __atomic_store_n(&aur_import_busy, 0, __ATOMIC_RELEASE);
        }
}
