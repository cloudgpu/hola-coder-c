/*
 * Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
 * SPDX-License-Identifier: GPL-3.0
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef _WIN32

#include "host_ws.h"

#include <curl/curl.h>
#include <limits.h>

#if LIBCURL_VERSION_NUM < 0x075600
struct hola_host_ws { int unused; };
hola_host_ws_t *hola_host_ws_connect(const char *url, int timeout_ms) { (void)url; (void)timeout_ms; return NULL; }
int hola_host_ws_send_text(hola_host_ws_t *ws, const char *data, size_t len) { (void)ws; (void)data; (void)len; return -1; }
int hola_host_ws_send_binary(hola_host_ws_t *ws, const uint8_t *data, size_t len) { (void)ws; (void)data; (void)len; return -1; }
int hola_host_ws_recv(hola_host_ws_t *ws, int timeout_ms, hola_host_ws_msg_t *out) { (void)ws; (void)timeout_ms; (void)out; return -1; }
int hola_host_ws_fd(hola_host_ws_t *ws) { (void)ws; return -1; }
void hola_host_ws_close(hola_host_ws_t *ws) { (void)ws; }
int hola_host_ws_ping(hola_host_ws_t *ws) { (void)ws; return -1; }
long long hola_host_ws_idle_ms(hola_host_ws_t *ws) { (void)ws; return 0; }
#else
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct hola_host_ws {
    CURL *curl;
    curl_socket_t fd;
    long long last_rx_ms;
};

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int wait_fd(curl_socket_t fd, short events, int timeout_ms) {
    struct pollfd p = {.fd = fd, .events = events};
    int r = poll(&p, 1, timeout_ms);
    if (r < 0) return -1;
    return r > 0 ? 1 : 0;
}

static int curl_has_websockets(void) {
    static int known = -1;
    if (known < 0) {
        const curl_version_info_data *v = curl_version_info(CURLVERSION_NOW);
        known = 0;
        for (const char *const *p = v ? v->protocols : NULL; p && *p; p++)
            if (strcmp(*p, "wss") == 0 || strcmp(*p, "ws") == 0) known = 1;
        if (!known)
            fprintf(stderr, "hola host: this libcurl (%s) has no WebSocket support; libcurl 8.11 or newer is needed "
                            "(Debian 13 or Ubuntu 24.10+; or build with websockets enabled)\n", v ? v->version : "unknown");
    }
    return known;
}

hola_host_ws_t *hola_host_ws_connect(const char *url, int timeout_ms) {
    if (!url || !curl_has_websockets()) return NULL;
    hola_host_ws_t *ws = calloc(1, sizeof *ws);
    if (!ws) return NULL;
    ws->curl = curl_easy_init();
    if (!ws->curl) { free(ws); return NULL; }
    curl_easy_setopt(ws->curl, CURLOPT_URL, url);
    curl_easy_setopt(ws->curl, CURLOPT_CONNECT_ONLY, 2L);
    curl_easy_setopt(ws->curl, CURLOPT_CONNECTTIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 10000));
    curl_easy_setopt(ws->curl, CURLOPT_TIMEOUT_MS, (long)(timeout_ms > 0 ? timeout_ms : 10000));
    curl_easy_setopt(ws->curl, CURLOPT_NOSIGNAL, 1L);

    curl_easy_setopt(ws->curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(ws->curl, CURLOPT_TCP_KEEPIDLE, 30L);
    curl_easy_setopt(ws->curl, CURLOPT_TCP_KEEPINTVL, 10L);
    if (curl_easy_perform(ws->curl) != CURLE_OK) {
        curl_easy_cleanup(ws->curl);
        free(ws);
        return NULL;
    }
    curl_easy_setopt(ws->curl, CURLOPT_TIMEOUT_MS, 0L);
    ws->fd = CURL_SOCKET_BAD;
    ws->last_rx_ms = now_ms();
    if (curl_easy_getinfo(ws->curl, CURLINFO_ACTIVESOCKET, &ws->fd) != CURLE_OK) ws->fd = CURL_SOCKET_BAD;
    return ws;
}

static int send_all(hola_host_ws_t *ws, const uint8_t *data, size_t len, unsigned flags) {

    size_t done = 0;
    for (int spins = 0; spins < 1000; spins++) {
        size_t sent = 0;
        CURLcode rc = curl_ws_send(ws->curl, len ? data + done : (const uint8_t *)"", len - done, &sent,
                                   done ? (curl_off_t)len : 0, done ? (flags | CURLWS_OFFSET) : flags);
        done += sent;
        if (rc == CURLE_OK && done >= len) return 0;
        if (rc == CURLE_AGAIN) {
            if (ws->fd == CURL_SOCKET_BAD || wait_fd(ws->fd, POLLOUT, 10000) <= 0) return -1;
            continue;
        }
        if (rc != CURLE_OK) return -1;
    }
    return -1;
}

int hola_host_ws_send_text(hola_host_ws_t *ws, const char *data, size_t len) {
    if (!ws || (!data && len)) return -1;
    return send_all(ws, (const uint8_t *)data, len, CURLWS_TEXT);
}

int hola_host_ws_send_binary(hola_host_ws_t *ws, const uint8_t *data, size_t len) {
    if (!ws || (!data && len)) return -1;
    return send_all(ws, data, len, CURLWS_BINARY);
}

int hola_host_ws_fd(hola_host_ws_t *ws) { return ws && ws->fd != CURL_SOCKET_BAD ? (int)ws->fd : -1; }

int hola_host_ws_ping(hola_host_ws_t *ws) {
    if (!ws) return -1;
    return send_all(ws, (const uint8_t *)"", 0, CURLWS_PING);
}

long long hola_host_ws_idle_ms(hola_host_ws_t *ws) {
    return ws ? now_ms() - ws->last_rx_ms : LLONG_MAX / 2;
}

int hola_host_ws_recv(hola_host_ws_t *ws, int timeout_ms, hola_host_ws_msg_t *out) {
    if (!ws || !out) return -1;
    memset(out, 0, sizeof *out);
    long long deadline = timeout_ms >= 0 ? now_ms() + timeout_ms : -1;
    uint8_t *msg = NULL;
    size_t msg_len = 0, msg_cap = 0;
    hola_host_ws_kind_t kind = HOLA_HOST_WS_ERROR;

    for (;;) {
        uint8_t buf[16384];
        size_t got = 0;
        const struct curl_ws_frame *meta = NULL;

        CURLcode rc = curl_ws_recv(ws->curl, buf, sizeof buf, &got, (void *)&meta);
        if (rc == CURLE_OK && meta) ws->last_rx_ms = now_ms();
        if (rc == CURLE_AGAIN) {
            int wait = -1;
            if (deadline >= 0) {
                long long left = deadline - now_ms();
                if (left <= 0) { out->kind = HOLA_HOST_WS_TIMEOUT; free(msg); return 0; }
                wait = left > 1000000 ? 1000000 : (int)left;
            }
            if (ws->fd == CURL_SOCKET_BAD) { out->kind = HOLA_HOST_WS_ERROR; free(msg); return 0; }
            int w = wait_fd(ws->fd, POLLIN, wait);
            if (w < 0) { out->kind = HOLA_HOST_WS_ERROR; free(msg); return 0; }
            continue;
        }
        if (rc != CURLE_OK || !meta) { out->kind = HOLA_HOST_WS_ERROR; free(msg); return 0; }

        if (meta->flags & CURLWS_CLOSE) {
            out->kind = HOLA_HOST_WS_CLOSE;
            if (got >= 2) out->close_code = buf[0] << 8 | buf[1];
            free(msg);
            return 0;
        }
        if (meta->flags & (CURLWS_PING | CURLWS_PONG)) continue;

        if (meta->flags & CURLWS_TEXT) kind = HOLA_HOST_WS_TEXT;
        else if (meta->flags & CURLWS_BINARY) kind = HOLA_HOST_WS_BINARY;

        if (msg_len + got > HOLA_HOST_WS_MAX_MESSAGE) { out->kind = HOLA_HOST_WS_ERROR; free(msg); return 0; }
        if (msg_len + got + 1 > msg_cap) {
            size_t cap = msg_cap ? msg_cap : 4096;
            while (cap < msg_len + got + 1) cap *= 2;
            uint8_t *n = realloc(msg, cap);
            if (!n) { out->kind = HOLA_HOST_WS_ERROR; free(msg); return 0; }
            msg = n;
            msg_cap = cap;
        }
        memcpy(msg + msg_len, buf, got);
        msg_len += got;

        if (meta->bytesleft == 0 && !(meta->flags & CURLWS_CONT)) {
            if (!msg) { msg = calloc(1, 1); }
            if (!msg) { out->kind = HOLA_HOST_WS_ERROR; return 0; }
            msg[msg_len] = '\0';
            out->kind = kind;
            out->data = msg;
            out->len = msg_len;
            return 0;
        }
    }
}

void hola_host_ws_close(hola_host_ws_t *ws) {
    if (!ws) return;
    size_t sent = 0;
    (void)curl_ws_send(ws->curl, "", 0, &sent, 0, CURLWS_CLOSE);
    curl_easy_cleanup(ws->curl);
    free(ws);
}

#endif

#endif
