#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <bearssl.h>
#include "xsdk/log.h"

typedef struct {
        const br_x509_class *vtable;
        br_x509_decoder_context decoder;
        bool pkey_ready;
} TlsX509NoDateCtx;

static void tls_x509_start_chain(const br_x509_class **ctx, const char *server_name)
{
        (void)server_name;
        TlsX509NoDateCtx *xc = (TlsX509NoDateCtx *)(void *)ctx;
        xc->pkey_ready = false;
        br_x509_decoder_init(&xc->decoder, NULL, NULL);
}

static void tls_x509_start_cert(const br_x509_class **ctx, uint32_t length)
{
        (void)ctx;
        (void)length;
}

static void tls_x509_append(const br_x509_class **ctx, const unsigned char *buf, size_t len)
{
        TlsX509NoDateCtx *xc = (TlsX509NoDateCtx *)(void *)ctx;
        if (!xc->pkey_ready)
                br_x509_decoder_push(&xc->decoder, buf, len);
}

static void tls_x509_end_cert(const br_x509_class **ctx)
{
        TlsX509NoDateCtx *xc = (TlsX509NoDateCtx *)(void *)ctx;
        if (!xc->pkey_ready && br_x509_decoder_last_error(&xc->decoder) == 0 &&
            br_x509_decoder_get_pkey(&xc->decoder) != NULL) {
                xc->pkey_ready = true;
        }
}

static unsigned tls_x509_end_chain(const br_x509_class **ctx)
{
        TlsX509NoDateCtx *xc = (TlsX509NoDateCtx *)(void *)ctx;
        return xc->pkey_ready ? 0u : (unsigned)BR_ERR_X509_EMPTY_CHAIN;
}

static const br_x509_pkey *tls_x509_get_pkey(const br_x509_class *const *ctx, unsigned *usages)
{
        TlsX509NoDateCtx *xc = (TlsX509NoDateCtx *)(void *)(uintptr_t)ctx;
        if (usages)
                *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
        return xc->pkey_ready ? br_x509_decoder_get_pkey(&xc->decoder) : NULL;
}

static const br_x509_class tls_x509_vtable = {
        sizeof(TlsX509NoDateCtx),
        tls_x509_start_chain,
        tls_x509_start_cert,
        tls_x509_append,
        tls_x509_end_cert,
        tls_x509_end_chain,
        tls_x509_get_pkey
};

static int tls_sock_read(void *ctx, unsigned char *buf, size_t len)
{
        const int fd = *(const int *)ctx;
        for (;;) {
                const ssize_t r = recv(fd, buf, len, 0);
                if (r < 0) {
                        if (errno == EINTR)
                                continue;
                        return -1;
                }
                if (r == 0)
                        return -1;
                return (int)r;
        }
}

static int tls_sock_write(void *ctx, const unsigned char *buf, size_t len)
{
        const int fd = *(const int *)ctx;
        for (;;) {
                const ssize_t w = send(fd, buf, len, 0);
                if (w < 0) {
                        if (errno == EINTR)
                                continue;
                        return -1;
                }
                if (w == 0)
                        return -1;
                return (int)w;
        }
}

static int tls_parse_full_url(const char *url, bool *use_tls, char *host, size_t host_sz, uint16_t *port, char *path, size_t path_sz)
{
        const char *p = NULL;
        uint16_t def_port = 80;
        if (strncmp(url, "https://", 8) == 0) {
                *use_tls = true;
                p = url + 8;
                def_port = 443;
        } else if (strncmp(url, "http://", 7) == 0) {
                *use_tls = false;
                p = url + 7;
                def_port = 80;
        } else {
                return -1;
        }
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
                *port = def_port;
        }
        if (slash)
                snprintf(path, path_sz, "%s", slash);
        else
                snprintf(path, path_sz, "/");
        return 0;
}

typedef struct {
        char current_url[2048];
        char host[256];
        char path[2048];
        char req[2560];
        char next_url[2048];
        br_ssl_client_context sc;
        br_x509_minimal_context dummy_xc;
        TlsX509NoDateCtx xc;
        br_sslio_context ioc;
} TlsUrlScratch;

static int tls_fetch_url_impl(TlsUrlScratch *scr, const char *initial_url, size_t max_bytes, uint8_t **out_body, size_t *out_len)
{
        *out_body = NULL;
        *out_len = 0;
        snprintf(scr->current_url, sizeof scr->current_url, "%s", initial_url);

        for (int hop = 0; hop < 6; hop++) {
                bool use_tls = false;
                uint16_t port = 80;
                if (tls_parse_full_url(scr->current_url, &use_tls, scr->host, sizeof scr->host, &port, scr->path, sizeof scr->path) != 0)
                        return -1;

                struct sockaddr_in addr;
                memset(&addr, 0, sizeof addr);
                addr.sin_family = AF_INET;
                unsigned a = 0, b = 0, c = 0, d = 0;
                if (sscanf(scr->host, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a < 256 && b < 256 && c < 256 && d < 256) {
                        uint8_t *oct = (uint8_t *)&addr.sin_addr.s_addr;
                        oct[0] = (uint8_t)a; oct[1] = (uint8_t)b; oct[2] = (uint8_t)c; oct[3] = (uint8_t)d;
                } else {
                        if (!host_address(scr->host, &addr))
                                return -1;
                }
                addr.sin_port = htons(port);

                int fd = socket(AF_INET, SOCK_STREAM, 0);
                if (fd < 0)
                        return -1;
                const struct timeval tv = { .tv_sec = 20, .tv_usec = 0 };
                (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                if (connect(fd, (const struct sockaddr *)&addr, sizeof addr) != 0) {
                        close(fd);
                        return -1;
                }

                uint8_t *iobuf = NULL;
                if (use_tls) {
                        iobuf = malloc(BR_SSL_BUFSIZE_BIDI);
                        if (!iobuf) {
                                close(fd);
                                return -1;
                        }
                        memset(&scr->sc, 0, sizeof scr->sc);
                        memset(&scr->dummy_xc, 0, sizeof scr->dummy_xc);
                        memset(&scr->xc, 0, sizeof scr->xc);
                        memset(&scr->ioc, 0, sizeof scr->ioc);
                        scr->xc.vtable = &tls_x509_vtable;
                        br_ssl_client_init_full(&scr->sc, &scr->dummy_xc, NULL, 0);
                        br_ssl_engine_set_x509(&scr->sc.eng, &scr->xc.vtable);
                        br_ssl_engine_set_buffer(&scr->sc.eng, iobuf, BR_SSL_BUFSIZE_BIDI, 1);

                        struct timespec ts;
                        clock_gettime(CLOCK_MONOTONIC, &ts);
                        uint8_t seed[32];
                        uint64_t v = (uint64_t)ts.tv_nsec ^ ((uint64_t)ts.tv_sec << 24) ^ (uintptr_t)&scr->sc;
                        for (size_t i = 0; i < sizeof seed; i++) {
                                v = v * 6364136223846793005ULL + 1442695040888963407ULL;
                                seed[i] = (uint8_t)(v >> 56);
                        }
                        br_ssl_engine_inject_entropy(&scr->sc.eng, seed, sizeof seed);
                        if (!br_ssl_client_reset(&scr->sc, scr->host, 0)) {
                                free(iobuf);
                                close(fd);
                                return -1;
                        }
                        br_sslio_init(&scr->ioc, &scr->sc.eng, tls_sock_read, &fd, tls_sock_write, &fd);
                }

                const int rlen = snprintf(scr->req, sizeof scr->req,
                        "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Metro720/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                        scr->path, scr->host);
                bool sent_ok = false;
                if (rlen > 0 && (size_t)rlen < sizeof scr->req) {
                        if (use_tls)
                                sent_ok = (br_sslio_write_all(&scr->ioc, scr->req, (size_t)rlen) == 0 && br_sslio_flush(&scr->ioc) == 0);
                        else
                                sent_ok = (send(fd, scr->req, (size_t)rlen, 0) == rlen);
                }
                if (!sent_ok) {
                        free(iobuf);
                        close(fd);
                        return -1;
                }

                uint8_t *buf = malloc(max_bytes + 1);
                if (!buf) {
                        free(iobuf);
                        close(fd);
                        return -1;
                }
                size_t total = 0;
                while (total < max_bytes) {
                        const int got = use_tls
                                ? br_sslio_read(&scr->ioc, buf + total, max_bytes - total)
                                : (int)recv(fd, buf + total, max_bytes - total, 0);
                        if (got <= 0)
                                break;
                        total += (size_t)got;
                }
                if (use_tls)
                        (void)br_sslio_close(&scr->ioc);
                free(iobuf);
                close(fd);

                if (total <= 12 || memcmp(buf, "HTTP/1.", 7) != 0) {
                        free(buf);
                        return -1;
                }
                buf[total] = '\0';
                const int status = atoi((const char *)buf + 9);
                size_t body_off = 0;
                for (size_t i = 0; i + 4 <= total; i++) {
                        if (!memcmp(buf + i, "\r\n\r\n", 4)) {
                                body_off = i + 4;
                                break;
                        }
                }
                if ((status == 301 || status == 302 || status == 307 || status == 308) && body_off > 0) {
                        memset(scr->next_url, 0, sizeof scr->next_url);
                        for (size_t i = 0; i + 10 < body_off; i++) {
                                if (!strncasecmp((const char *)buf + i, "\nLocation:", 10)) {
                                        const char *lp = (const char *)buf + i + 10;
                                        while (*lp == ' ' || *lp == '\t')
                                                lp++;
                                        size_t k = 0;
                                        while (lp[k] && lp[k] != '\r' && lp[k] != '\n' && k + 1 < sizeof scr->next_url) {
                                                scr->next_url[k] = lp[k];
                                                k++;
                                        }
                                        scr->next_url[k] = '\0';
                                        break;
                                }
                        }
                        free(buf);
                        if (!scr->next_url[0])
                                return -1;
                        if (scr->next_url[0] == '/')
                                snprintf(scr->current_url, sizeof scr->current_url, "%s://%.200s%.1800s",
                                        use_tls ? "https" : "http", scr->host, scr->next_url);
                        else
                                memcpy(scr->current_url, scr->next_url, sizeof scr->current_url);
                        continue;
                }

                if (status >= 400 && status < 500) {
                        free(buf);
                        return 1;
                }
                if (status != 200 || body_off == 0 || total <= body_off) {
                        free(buf);
                        return -1;
                }
                *out_len = total - body_off;
                memmove(buf, buf + body_off, *out_len);
                buf[*out_len] = '\0';
                *out_body = buf;
                return 0;
        }
        return -1;
}

static int tls_fetch_url(const char *initial_url, size_t max_bytes, uint8_t **out_body, size_t *out_len)
{
        TlsUrlScratch *scr = calloc(1, sizeof *scr);
        if (!scr)
                return -1;
        const int rc = tls_fetch_url_impl(scr, initial_url, max_bytes, out_body, out_len);
        free(scr);
        return rc;
}
