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

#ifndef HOLA_HOST_SESSION_H
#define HOLA_HOST_SESSION_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_session hola_host_session_t;

typedef struct {
    const char *server_id;
    const char *hostname;
    const char *version;
    const char *relay_endpoint;
    int relay_use_tls;
    const char *pairing_url;
} hola_host_info_t;

typedef int (*hola_host_send_fn)(void *ctx, const char *text, size_t len);

hola_host_session_t *hola_host_session_new(const hola_host_info_t *info,
                                           hola_host_send_fn send, void *ctx);

typedef int (*hola_host_send_binary_fn)(void *ctx, const uint8_t *data, size_t len);
void hola_host_session_set_binary_sink(hola_host_session_t *s, hola_host_send_binary_fn send, int (*can)(void *ctx), void *ctx);
int hola_host_session_can_binary(const hola_host_session_t *s);
int hola_host_session_send_binary(hola_host_session_t *s, const uint8_t *data, size_t len);

void hola_host_session_free(hola_host_session_t *s);

int hola_host_session_handle(hola_host_session_t *s, const char *text, size_t len);

int hola_host_session_handle_binary(hola_host_session_t *s, const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
#endif
