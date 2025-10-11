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

#ifndef HOLA_HOST_RELAY_H
#define HOLA_HOST_RELAY_H

#include "host_crypto.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_relay hola_host_relay_t;
typedef struct hola_host_conn hola_host_conn_t;

typedef struct {
    const char *endpoint;
    int use_tls;
    const char *server_id;
    hola_host_keypair_t keypair;
    void (*on_open)(hola_host_conn_t *c, void *user);
    void (*on_message)(hola_host_conn_t *c, const char *text, size_t len, void *user);
    void (*on_close)(hola_host_conn_t *c, void *user);
    void *user;
    void (*on_binary)(hola_host_conn_t *c, const uint8_t *data, size_t len, void *user);
} hola_host_relay_config_t;

hola_host_relay_t *hola_host_relay_start(const hola_host_relay_config_t *cfg);

void hola_host_relay_stop(hola_host_relay_t *r);

int hola_host_conn_send(hola_host_conn_t *c, const char *text, size_t len);
int hola_host_conn_can_binary(hola_host_conn_t *c);
int hola_host_conn_send_binary(hola_host_conn_t *c, const uint8_t *data, size_t len);

const char *hola_host_conn_id(hola_host_conn_t *c);

void hola_host_conn_set_data(hola_host_conn_t *c, void *data);
void *hola_host_conn_data(hola_host_conn_t *c);

#ifdef __cplusplus
}
#endif
#endif
