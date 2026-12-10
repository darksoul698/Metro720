#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tls_client.h"
#include "update_request.h"
#include "xsdk/log.h"
#include "xsdk/xam.h"

static char ota_status_msg[96] = "";

static int ota_download_and_apply(void)
{
        FILE *cfg = fopen("game:/ota.txt", "rb");
        if (!cfg) {
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: crie ota.txt com http:// ou https://");
                return -1;
        }
        char url[384];
        memset(url, 0, sizeof url);
        if (!fgets(url, (int)sizeof url, cfg)) {
                fclose(cfg);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: ota.txt vazio");
                return -1;
        }
        fclose(cfg);
        size_t ulen = strlen(url);
        while (ulen > 0 && (url[ulen - 1] == '\r' || url[ulen - 1] == '\n' || url[ulen - 1] == ' '))
                url[--ulen] = '\0';

        uint8_t *body = NULL;
        size_t total = 0;
        const int rc = tls_fetch_url(url, 8u * 1024u * 1024u, &body, &total);
        if (rc != 0 || !body) {
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: falha ao baixar (erro %d)", rc);
                return -1;
        }
        if (total < 65536 || body[0] != 'X' || body[1] != 'E' || body[2] != 'X' || body[3] != '2') {
                free(body);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: arquivo invalido (%u bytes)", (unsigned)total);
                return -1;
        }

        FILE *out = fopen("game:/Metrodash.new.xex", "wb");
        if (!out) {
                free(body);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: erro ao gravar Metrodash.new.xex");
                return -1;
        }
        const size_t written = fwrite(body, 1, total, out);
        fclose(out);
        free(body);

        if (written != total) {
                (void)remove("game:/Metrodash.new.xex");
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: gravacao incompleta");
                return -1;
        }

        UpdateRequest ureq;
        memset(&ureq, 0, sizeof ureq);
        ureq.magic = UPDATE_MAGIC;
        snprintf(ureq.dash_path, sizeof ureq.dash_path, "game:/Metrodash.xex");
        xsdk_log_write("ota: downloaded %u bytes via TLS/HTTP, launching updater.xex", (unsigned)total);
        (void)xsdk_launch("game:/updater.xex", &ureq, sizeof ureq);
        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: updater.xex ausente na pasta");
        return -1;
}
