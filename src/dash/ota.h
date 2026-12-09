#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "update_request.h"
#include "xsdk/log.h"
#include "xsdk/xam.h"

static char ota_status_msg[96] = "";

static int ota_parse_url(const char *url, char *host, size_t host_sz, uint16_t *port, char *path, size_t path_sz)
{
        if (strncmp(url, "http://", 7) != 0)
                return -1;
        const char *p = url + 7;
        const char *slash = strchr(p, '/');
        const char *colon = strchr(p, ':');
        if (colon && (!slash || colon < slash)) {
                const size_t hlen = (size_t)(colon - p);
                if (hlen == 0 || hlen >= host_sz)
                        return -1;
                memcpy(host, p, hlen);
                host[hlen] = '\0';
                const unsigned long pv = strtoul(colon + 1, NULL, 10);
                if (pv == 0 || pv > 65535)
                        return -1;
                *port = (uint16_t)pv;
        } else {
                const size_t hlen = slash ? (size_t)(slash - p) : strlen(p);
                if (hlen == 0 || hlen >= host_sz)
                        return -1;
                memcpy(host, p, hlen);
                host[hlen] = '\0';
                *port = 80;
        }
        if (slash)
                snprintf(path, path_sz, "%s", slash);
        else
                snprintf(path, path_sz, "/Metrodash.xex");
        return 0;
}

static int ota_download_and_apply(void)
{
        FILE *cfg = fopen("game:/ota.txt", "rb");
        if (!cfg) {
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: crie ota.txt com http://IP:PORTA/Metrodash.xex");
                return -1;
        }
        char url[256];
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

        char host[128], path[160];
        uint16_t port = 80;
        if (ota_parse_url(url, host, sizeof host, &port, path, sizeof path) != 0) {
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: URL invalida em ota.txt");
                return -1;
        }

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof addr);
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        unsigned a = 0, b = 0, c = 0, d = 0;
        if (sscanf(host, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a < 256 && b < 256 && c < 256 && d < 256) {
                uint8_t *oct = (uint8_t *)&addr.sin_addr.s_addr;
                oct[0] = (uint8_t)a; oct[1] = (uint8_t)b; oct[2] = (uint8_t)c; oct[3] = (uint8_t)d;
        } else {
                if (!host_address(host, &addr)) {
                        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: falha DNS em %.60s", host);
                        return -1;
                }
                addr.sin_port = htons(port);
        }

        const int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
                return -1;
        const struct timeval tv = { .tv_sec = 15, .tv_usec = 0 };
        (void)setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        (void)setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

        if (connect(s, (const struct sockaddr *)&addr, sizeof addr) != 0) {
                close(s);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: sem conexao com %.60s:%u", host, (unsigned)port);
                return -1;
        }

        char req[384];
        const int rlen = snprintf(req, sizeof req,
                "GET %s HTTP/1.0\r\nHost: %s:%u\r\nConnection: close\r\n\r\n",
                path, host, (unsigned)port);
        if (rlen <= 0 || send(s, req, (size_t)rlen, 0) != rlen) {
                close(s);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: erro ao enviar requisicao");
                return -1;
        }

        FILE *out = fopen("game:/Metrodash.new.xex", "wb");
        if (!out) {
                close(s);
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: erro ao criar Metrodash.new.xex");
                return -1;
        }

        uint8_t buf[16384];
        int header_done = 0;
        uint8_t magic[4] = { 0, 0, 0, 0 };
        size_t magic_got = 0;
        size_t total = 0;
        int http_ok = 0;

        for (;;) {
                const ssize_t n = recv(s, buf, sizeof buf - 1, 0);
                if (n <= 0)
                        break;
                uint8_t *data = buf;
                size_t len = (size_t)n;
                if (!header_done) {
                        buf[n] = '\0';
                        if (strncmp((const char *)buf, "HTTP/1.", 7) == 0 && strstr((const char *)buf, " 200 "))
                                http_ok = 1;
                        char *sep = strstr((char *)buf, "\r\n\r\n");
                        if (!sep)
                                continue;
                        header_done = 1;
                        data = (uint8_t *)(sep + 4);
                        len = (size_t)(buf + n - data);
                        if (!http_ok)
                                break;
                }
                if (len > 0) {
                        for (size_t i = 0; i < len && magic_got < 4; i++)
                                magic[magic_got++] = data[i];
                        if (fwrite(data, 1, len, out) != len) {
                                total = 0;
                                break;
                        }
                        total += len;
                }
        }

        close(s);
        fclose(out);

        if (!http_ok || total < 65536 || magic[0] != 'X' || magic[1] != 'E' || magic[2] != 'X' || magic[3] != '2') {
                (void)remove("game:/Metrodash.new.xex");
                snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: arquivo invalido (%u bytes)", (unsigned)total);
                return -1;
        }

        UpdateRequest ureq;
        memset(&ureq, 0, sizeof ureq);
        ureq.magic = UPDATE_MAGIC;
        snprintf(ureq.dash_path, sizeof ureq.dash_path, "game:/Metrodash.xex");
        xsdk_log_write("ota: downloaded %u bytes, launching updater.xex", (unsigned)total);
        (void)xsdk_launch("game:/updater.xex", &ureq, sizeof ureq);
        snprintf(ota_status_msg, sizeof ota_status_msg, "OTA: updater.xex ausente na pasta");
        return -1;
}
