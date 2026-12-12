#pragma once
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { S3CV_360 = 0, S3CV_XBLA = 1, S3CV_XBOX = 2, S3CV_INDIE = 3, S3CV_HOMEBREW = 4, S3CV_COUNT = 5 };

typedef struct {
        bool tried;
        bool ready;
        uint32_t w;
        uint32_t h;
        XsdkTexture tex;
} S3cvStrip;

static S3cvStrip s3cv_strips[S3CV_COUNT];

static void s3cv_load_one(int idx, const char *name)
{
        S3cvStrip *st = &s3cv_strips[idx];
        if (st->tried)
                return;
        st->tried = true;

        char path[96];
        snprintf(path, sizeof path, "game:/faixas/faixa_%s.bin", name);
        const int fd = open(path, O_RDONLY);
        if (fd < 0)
                return;

        uint8_t hdr[8];
        if (read(fd, hdr, sizeof hdr) != (ssize_t)sizeof hdr || memcmp(hdr, "S3CV", 4) != 0) {
                close(fd);
                return;
        }
        const uint32_t w = ((uint32_t)hdr[4] << 8) | (uint32_t)hdr[5];
        const uint32_t h = ((uint32_t)hdr[6] << 8) | (uint32_t)hdr[7];
        if (w < 8 || w > 1024 || h < 8 || h > 1024) {
                close(fd);
                return;
        }
        const size_t bytes = (size_t)w * (size_t)h * 4u;
        uint8_t *buf = malloc(bytes);
        if (!buf) {
                close(fd);
                return;
        }
        const ssize_t got = read(fd, buf, bytes);
        close(fd);
        if (got != (ssize_t)bytes) {
                free(buf);
                return;
        }

        if (NT_SUCCESS(xsdk_texture_create(&st->tex, XSDK_FORMAT_A8R8G8B8, w, h, 1, true))) {
                xsdk_texture_upload(&st->tex, 0, buf, w * 4u);
                xsdk_gpu_invalidate(st->tex.address, st->tex.size_bytes);
                st->w = w;
                st->h = h;
                st->ready = true;
        }
        free(buf);
}

static void s3cv_draw_for_game(uint32_t game, int32_t x, int32_t y, int32_t w, int32_t h, float alpha)
{
        if (game >= game_count || alpha <= 0.01f)
                return;
        int idx = S3CV_360;
        const char *name = "360";
        if (games[game].folder) {
                idx = S3CV_HOMEBREW;
                name = "homebrew";
        } else if (games[game].content_type == 0x000D0000u || (games[game].title_id >> 16) == 0x5841u) {
                idx = S3CV_XBLA;
                name = "xbla";
        } else if (games[game].content_type == 0x00005000u) {
                idx = S3CV_XBOX;
                name = "xbox";
        }
        s3cv_load_one(idx, name);
        S3cvStrip *st = &s3cv_strips[idx];
        if (!st->ready)
                return;
        if (st->h >= st->w) {
                /* Faixa lateral vertical (ex: 94x512) */
                int32_t sw = (int32_t)((float)h * (float)st->w / (float)st->h + 0.5f);
                if (sw < 1) sw = 1;
                if (sw > w) sw = w;
                draw_quad(&st->tex, x, y, sw, h, 0.0f, 0.0f, 1.0f, 1.0f, alpha);
        } else {
                /* Faixa superior horizontal (ex: 512x94) */
                int32_t sh = (int32_t)((float)w * (float)st->h / (float)st->w + 0.5f);
                if (sh < 1) sh = 1;
                if (sh > h) sh = h;
                draw_quad(&st->tex, x, y, w, sh, 0.0f, 0.0f, 1.0f, 1.0f, alpha);
        }
}
