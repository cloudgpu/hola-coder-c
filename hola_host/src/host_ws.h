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

#ifndef HOLA_HOST_WS_H
#define HOLA_HOST_WS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_ws hola_host_ws_t;

typedef enum {
    HOLA_HOST_WS_TEXT,
    HOLA_HOST_WS_BINARY,
    HOLA_HOST_WS_CLOSE,
    HOLA_HOST_WS_TIMEOUT,
    HOLA_HOST_WS_ERROR
} hola_host_ws_kind_t;

typedef struct {
    hola_host_ws_kind_t kind;
    uint8_t *data;
    size_t len;
    int close_code;
} hola_host_ws_msg_t;

#define HOLA_HOST_WS_MAX_MESSAGE (64u * 1024u * 1024u)

hola_host_ws_t *hola_host_ws_connect(const char *url, int timeout_ms);

int hola_host_ws_send_text(hola_host_ws_t *ws, const char *data, size_t len);
int hola_host_ws_send_binary(hola_host_ws_t *ws, const uint8_t *data, size_t len);

int hola_host_ws_recv(hola_host_ws_t *ws, int timeout_ms, hola_host_ws_msg_t *out);

int hola_host_ws_fd(hola_host_ws_t *ws);

int hola_host_ws_ping(hola_host_ws_t *ws);

long long hola_host_ws_idle_ms(hola_host_ws_t *ws);

void hola_host_ws_close(hola_host_ws_t *ws);

#ifdef __cplusplus
}
#endif
#endif
