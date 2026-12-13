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

typedef struct {
        uint32_t width;
        uint32_t height;
        uint32_t xsdk_format;
        bool tiled;
        uint32_t data_size;
        uint8_t *raw;
} RxeaImage;

typedef struct {
        XsdkTexture tex;
        uint32_t retired_frame;
        bool active;
} RxeaRetiredTex;

typedef struct {
        uint32_t title_id;
        char dir_path[160];
} RxeaDirEntry;

enum { RXEA_RETIRE_SLOTS = 64, RXEA_MAX_DIRS = 512 };

static RxeaRetiredTex rxea_retired[RXEA_RETIRE_SLOTS];
static uint32_t rxea_frame_tick;

static pthread_mutex_t rxea_idx_lock = PTHREAD_MUTEX_INITIALIZER;
static RxeaDirEntry rxea_dirs[RXEA_MAX_DIRS];
static uint32_t rxea_dir_count;
static bool rxea_dir_indexed;

static void rxea_retire_texture(XsdkTexture *tex)
{
        if (!tex || !tex->texels)
                return;
        for (uint32_t i = 0; i < RXEA_RETIRE_SLOTS; i++) {
                if (!rxea_retired[i].active) {
                        rxea_retired[i].tex = *tex;
                        rxea_retired[i].retired_frame = rxea_frame_tick;
                        rxea_retired[i].active = true;
                        memset(tex, 0, sizeof *tex);
                        return;
                }
        }
        xsdk_texture_free(tex);
        memset(tex, 0, sizeof *tex);
}

static void rxea_tick_frame(void)
{
        rxea_frame_tick++;
        for (uint32_t i = 0; i < RXEA_RETIRE_SLOTS; i++) {
                if (rxea_retired[i].active && (uint32_t)(rxea_frame_tick - rxea_retired[i].retired_frame) >= 4u) {
                        xsdk_texture_free(&rxea_retired[i].tex);
                        memset(&rxea_retired[i], 0, sizeof rxea_retired[i]);
                }
        }
}

static uint32_t rxea_be32(const uint8_t *p)
{
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static bool rxea_map_format(uint32_t gpu_fmt, uint32_t *out_fmt)
{
        switch (gpu_fmt) {
        case 18: *out_fmt = XSDK_FORMAT_DXT1; return true;
        case 19: *out_fmt = XSDK_FORMAT_DXT3; return true;
        case 20: *out_fmt = XSDK_FORMAT_DXT5; return true;
        case 6:  *out_fmt = XSDK_FORMAT_A8R8G8B8; return true;
        case 4:  *out_fmt = XSDK_FORMAT_R5G6B5; return true;
        case 3:  *out_fmt = XSDK_FORMAT_A1R5G5B5; return true;
        case 15: *out_fmt = XSDK_FORMAT_A4R4G4B4; return true;
        default: return false;
        }
}

static bool rxea_ends_with_asset(const char *name)
{
        const size_t len = strlen(name);
        return len > 6 && strcasecmp(name + len - 6, ".asset") == 0;
}

static void rxea_ensure_index(void)
{
        (void)pthread_mutex_lock(&rxea_idx_lock);
        if (!rxea_dir_indexed) {
                static const char *const roots[] = {
                        "Hdd1:/Aurora/Data/GameData",
                        "Usb0:/Aurora/Data/GameData",
                        "Hdd1:/Applications/Aurora/Data/GameData",
                        "Hdd1:/Apps/Aurora/Data/GameData"
                };
                for (size_t r = 0; r < sizeof roots / sizeof roots[0] && rxea_dir_count < RXEA_MAX_DIRS; r++) {
                        DIR *d = opendir(roots[r]);
                        if (!d)
                                continue;
                        struct dirent *ent;
                        while ((ent = readdir(d)) != NULL && rxea_dir_count < RXEA_MAX_DIRS) {
                                if (strlen(ent->d_name) < 8)
                                        continue;
                                char hex8[9];
                                memcpy(hex8, ent->d_name, 8);
                                hex8[8] = '\0';
                                char *endp = NULL;
                                const unsigned long tid = strtoul(hex8, &endp, 16);
                                if (!endp || *endp != '\0' || tid == 0)
                                        continue;
                                rxea_dirs[rxea_dir_count].title_id = (uint32_t)tid;
                                snprintf(rxea_dirs[rxea_dir_count].dir_path, sizeof rxea_dirs[rxea_dir_count].dir_path,
                                         "%s/%s", roots[r], ent->d_name);
                                rxea_dir_count++;
                        }
                        closedir(d);
                }
                rxea_dir_indexed = true;
        }
        (void)pthread_mutex_unlock(&rxea_idx_lock);
}

static bool rxea_find_asset(uint32_t title_id, const char *prefix2, char *out, size_t out_sz)
{
        if (!out || out_sz == 0 || title_id == 0)
                return false;
        rxea_ensure_index();
        for (uint32_t i = 0; i < rxea_dir_count; i++) {
                if (rxea_dirs[i].title_id != title_id)
                        continue;
                DIR *sd = opendir(rxea_dirs[i].dir_path);
                if (!sd)
                        continue;
                struct dirent *fent;
                while ((fent = readdir(sd)) != NULL) {
                        if (strncasecmp(fent->d_name, prefix2, 2) == 0 && rxea_ends_with_asset(fent->d_name)) {
                                snprintf(out, out_sz, "%s/%s", rxea_dirs[i].dir_path, fent->d_name);
                                closedir(sd);
                                return true;
                        }
                }
                closedir(sd);
        }
        return false;
}

static bool rxea_read_file(const char *path, RxeaImage *img)
{
        memset(img, 0, sizeof *img);
        const int fd = open(path, O_RDONLY);
        if (fd < 0)
                return false;

        struct stat st;
        if (fstat(fd, &st) != 0 || st.st_size <= 0x800 || st.st_size > 6 * 1024 * 1024) {
                close(fd);
                return false;
        }

        uint8_t hdr[0x800];
        if (read(fd, hdr, sizeof hdr) != (ssize_t)sizeof hdr || memcmp(hdr, "RXEA", 4) != 0) {
                close(fd);
                return false;
        }

        uint32_t best_area = 0, best_rel = 0, best_size = 0, best_w = 0, best_h = 0, best_fmt = 0;
        bool best_tiled = false;

        for (uint32_t off = 0x10; off < 0x7C0; off += 0x40) {
                const uint32_t rel_off = rxea_be32(hdr + off + 0x00);
                const uint32_t size = rxea_be32(hdr + off + 0x08);
                if (size < 64u || size > 4u * 1024u * 1024u)
                        continue;

                const uint32_t f0 = rxea_be32(hdr + off + 0x2C);
                const uint32_t f1 = rxea_be32(hdr + off + 0x30);
                const uint32_t f2 = rxea_be32(hdr + off + 0x34);
                const uint32_t w = (f2 & 0x1FFFu) + 1u;
                const uint32_t h = ((f2 >> 13) & 0x1FFFu) + 1u;
                const uint32_t gpu_fmt = f1 & 0x3Fu;
                uint32_t xsdk_fmt = 0;

                if (w < 16u || w > 1920u || h < 16u || h > 1080u || !rxea_map_format(gpu_fmt, &xsdk_fmt))
                        continue;
                if ((int64_t)0x800 + (int64_t)rel_off + (int64_t)size > (int64_t)st.st_size)
                        continue;

                const uint32_t area = w * h;
                if (area > best_area) {
                        best_area = area;
                        best_rel = rel_off;
                        best_size = size;
                        best_w = w;
                        best_h = h;
                        best_fmt = xsdk_fmt;
                        best_tiled = (f0 & 0x80000000u) != 0;
                }
        }

        if (best_area == 0) {
                close(fd);
                return false;
        }

        uint8_t *raw = malloc(best_size);
        if (!raw) {
                close(fd);
                return false;
        }
        if (lseek(fd, (off_t)(0x800u + best_rel), SEEK_SET) < 0 || read(fd, raw, best_size) != (ssize_t)best_size) {
                free(raw);
                close(fd);
                return false;
        }
        close(fd);
        img->width = best_w;
        img->height = best_h;
        img->xsdk_format = best_fmt;
        img->tiled = best_tiled;
        img->data_size = best_size;
        img->raw = raw;
        return true;
}

static bool rxea_upload_texture(const RxeaImage *img, XsdkTexture *tex)
{
        if (!img || !img->raw || img->data_size == 0)
                return false;
        memset(tex, 0, sizeof *tex);
        if (!NT_SUCCESS(xsdk_texture_init(tex, img->xsdk_format, img->width, img->height, 1, img->tiled)))
                return false;
        if (tex->size_bytes == 0 || tex->size_bytes > 8u * 1024u * 1024u)
                return false;

        volatile uint32_t *const gpu_mem = xsdk_gpu_alloc(tex->size_bytes);
        if (!gpu_mem)
                return false;

        const uint32_t copy_bytes = img->data_size < tex->size_bytes ? img->data_size : tex->size_bytes;
        const uint32_t words = copy_bytes / 4u;
        const uint32_t total_words = tex->size_bytes / 4u;
        for (uint32_t k = 0; k < words; k++) {
                uint32_t word = 0;
                memcpy(&word, img->raw + (size_t)k * 4u, 4u);
                gpu_mem[k] = word;
        }
        for (uint32_t k = words; k < total_words; k++)
                gpu_mem[k] = 0;

        xsdk_texture_attach(tex, gpu_mem);
        xsdk_gpu_invalidate(tex->address, tex->size_bytes);
        return true;
}
