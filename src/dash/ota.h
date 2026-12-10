#pragma once
#include <ctype.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tls_client.h"
#include "update_request.h"
#include "version.h"
#include "xsdk/log.h"
#include "xsdk/xam.h"

#define OTA_DEFAULT_MANIFEST_URL "https://github.com/darksoul698/Metro720/releases/latest/download/update.json"

static char ota_status_msg[96] = "";
static volatile int ota_busy = 0;
static volatile int ota_ready_to_launch = 0;

static void ota_set_status(const char *msg)
{
        snprintf(ota_status_msg, sizeof ota_status_msg, "%s", msg);
}

static bool ota_is_hex64(const char *s)
{
        if (!s || strlen(s) != 64)
                return false;
        for (int i = 0; i < 64; i++) {
                if (!isxdigit((unsigned char)s[i]))
                        return false;
        }
        return true;
}

static bool ota_verify_sha256(const uint8_t *data, size_t len, const char *expected_hex)
{
        if (!ota_is_hex64(expected_hex))
                return true;
        br_sha256_context ctx;
        uint8_t digest[32];
        br_sha256_init(&ctx);
        br_sha256_update(&ctx, data, len);
        br_sha256_out(&ctx, digest);
        static const char hex[] = "0123456789abcdef";
        char actual[65];
        for (int i = 0; i < 32; i++) {
                actual[i * 2] = hex[digest[i] >> 4];
                actual[i * 2 + 1] = hex[digest[i] & 0x0F];
        }
        actual[64] = '\0';
        for (int i = 0; i < 64; i++) {
                if (tolower((unsigned char)actual[i]) != tolower((unsigned char)expected_hex[i]))
                        return false;
        }
        return true;
}

static bool ota_json_extract_str(const char *start, const char *end, const char *key, char *out, size_t out_sz)
{
        char pattern[64];
        snprintf(pattern, sizeof pattern, "\"%s\"", key);
        const char *p = strstr(start, pattern);
        if (!p || p >= end)
                return false;
        p += strlen(pattern);
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ':'))
                p++;
        if (p >= end || *p != '"')
                return false;
        p++;
        size_t n = 0;
        while (p < end && *p != '"') {
                if (*p == '\\' && (p + 1) < end)
                        p++;
                if (n + 1 < out_sz)
                        out[n++] = *p;
                p++;
        }
        out[n] = '\0';
        return n > 0;
}

static int ota_fetch_xex(const char *url, const char *expected_sha256, const char *dest_path, const char *label)
{
        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: baixando %.32s...", label);
        uint8_t *body = NULL;
        size_t total = 0;
        const int rc = tls_fetch_url(url, 8u * 1024u * 1024u, &body, &total);
        if (rc != 0 || !body) {
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: falha ao baixar %.24s (%d)", label, rc);
                return -1;
        }
        if (total < 4096 || body[0] != 'X' || body[1] != 'E' || body[2] != 'X' || body[3] != '2') {
                free(body);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: %.24s invalido (%u B)", label, (unsigned)total);
                return -1;
        }
        ota_set_status("OTA: validando SHA-256...");
        if (!ota_verify_sha256(body, total, expected_sha256)) {
                free(body);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: SHA-256 divergente em %.24s", label);
                return -1;
        }
        FILE *out = fopen(dest_path, "wb");
        if (!out) {
                free(body);
                ota_set_status("OTA: erro ao gravar arquivo");
                return -1;
        }
        const size_t written = fwrite(body, 1, total, out);
        fclose(out);
        free(body);
        if (written != total) {
                (void)remove(dest_path);
                ota_set_status("OTA: gravacao incompleta");
                return -1;
        }
        xsdk_log_write("ota: saved %s (%u bytes, SHA-256 OK)", dest_path, (unsigned)total);
        return 0;
}

static bool ota_download_pkg_from_manifest(const char *json, const char *pkg_id, const char *dest_path, const char *label)
{
        char marker[64];
        snprintf(marker, sizeof marker, "\"%s\"", pkg_id);
        const char *hit = strstr(json, marker);
        if (!hit)
                return false;
        const char *obj_end = strchr(hit, '}');
        if (!obj_end)
                return false;
        char pkg_url[512] = "";
        char pkg_sha[80] = "";
        if (!ota_json_extract_str(hit, obj_end, "url", pkg_url, sizeof pkg_url))
                return false;
        (void)ota_json_extract_str(hit, obj_end, "sha256", pkg_sha, sizeof pkg_sha);
        return ota_fetch_xex(pkg_url, pkg_sha, dest_path, label) == 0;
}

static int ota_download_and_apply(void)
{
        char url[512];
        memset(url, 0, sizeof url);
        FILE *cfg = fopen("game:/ota.txt", "rb");
        if (cfg) {
                if (fgets(url, (int)sizeof url, cfg)) {
                        size_t ulen = strlen(url);
                        while (ulen > 0 && (url[ulen - 1] == '\r' || url[ulen - 1] == '\n' || url[ulen - 1] == ' '))
                                url[--ulen] = '\0';
                }
                fclose(cfg);
        }
        if (!url[0])
                snprintf(url, sizeof url, "%s", OTA_DEFAULT_MANIFEST_URL);

        const size_t ulen = strlen(url);
        const bool is_json = (ulen >= 5 && strcasecmp(url + ulen - 5, ".json") == 0);
        int downloaded = 0;

        if (is_json) {
                ota_set_status("OTA: consultando GitHub Releases...");
                uint8_t *mdata = NULL;
                size_t mlen = 0;
                const int rc = tls_fetch_url(url, 256u * 1024u, &mdata, &mlen);
                if (rc != 0 || !mdata || mlen < 16) {
                        free(mdata);
                        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: sem acesso ao manifesto (erro %d)", rc);
                        return -1;
                }
                char *json = malloc(mlen + 1);
                if (!json) {
                        free(mdata);
                        ota_set_status("OTA: sem memoria para manifesto");
                        return -1;
                }
                memcpy(json, mdata, mlen);
                json[mlen] = '\0';
                free(mdata);

                char remote_ver[32] = "";
                if (ota_json_extract_str(json, json + mlen, "version", remote_ver, sizeof remote_ver)) {
                        if (strcmp(remote_ver, METRO720_VERSION) == 0) {
                                free(json);
                                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: ja atualizado (%s)", METRO720_VERSION);
                                xsdk_log_write("ota: already on %s", METRO720_VERSION);
                                return 0;
                        }
                        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: atualizando para %.24s...", remote_ver);
                }

                if (ota_download_pkg_from_manifest(json, "metro720_core", "game:/Metrodash.new.xex", "Metrodash.xex"))
                        downloaded++;
                if (ota_download_pkg_from_manifest(json, "bt_plugin", "game:/bluetooth.new.xex", "bluetooth.xex"))
                        downloaded++;
                if (ota_download_pkg_from_manifest(json, "exfat_plugin", "game:/exfat.new.xex", "exfat.xex"))
                        downloaded++;
                free(json);

                if (downloaded == 0) {
                        if (!ota_status_msg[0])
                                ota_set_status("OTA: nenhum pacote valido no update.json");
                        return -1;
                }
        } else {
                if (ota_fetch_xex(url, NULL, "game:/Metrodash.new.xex", "Metrodash.xex") != 0)
                        return -1;
                downloaded = 1;
        }

        xsdk_log_write("ota: %d package(s) verified, scheduling updater.xex", downloaded);
        ota_set_status("OTA: aplicando atualizacao...");
        __atomic_store_n(&ota_ready_to_launch, 1, __ATOMIC_RELEASE);
        return 0;
}

static void *ota_thread_main(void *arg)
{
        (void)arg;
        (void)ota_download_and_apply();
        __atomic_store_n(&ota_busy, 0, __ATOMIC_RELEASE);
        return NULL;
}

static void ota_start_async(void)
{
        if (__atomic_exchange_n(&ota_busy, 1, __ATOMIC_ACQ_REL)) {
                ota_set_status("OTA: download ja em andamento...");
                return;
        }
        __atomic_store_n(&ota_ready_to_launch, 0, __ATOMIC_RELEASE);
        ota_set_status("OTA: iniciando verificacao...");
        pthread_t tid;
        if (pthread_create(&tid, NULL, ota_thread_main, NULL) == 0) {
                (void)pthread_detach(tid);
        } else {
                __atomic_store_n(&ota_busy, 0, __ATOMIC_RELEASE);
                ota_set_status("OTA: erro ao criar thread");
        }
}

static bool ota_poll_launch(void)
{
        if (!__atomic_exchange_n(&ota_ready_to_launch, 0, __ATOMIC_ACQ_REL))
                return false;
        UpdateRequest ureq;
        memset(&ureq, 0, sizeof ureq);
        ureq.magic = UPDATE_MAGIC;
        snprintf(ureq.dash_path, sizeof ureq.dash_path, "game:/Metrodash.xex");
        xsdk_log_write("ota: launching updater.xex from main thread");
        (void)xsdk_launch("game:/updater.xex", &ureq, sizeof ureq);
        ota_set_status("OTA: updater.xex ausente na pasta");
        return true;
}
