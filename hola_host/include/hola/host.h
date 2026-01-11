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

#ifndef HOLA_HOST_H
#define HOLA_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host hola_host_t;

typedef struct {
    const char *home_dir;
    const char *relay_endpoint;
    int relay_use_tls;
    const char *app_base_url;
    const char *hostname;
    const char *version;
    const char *const *agent_argv;
    int sandboxed;
} hola_host_config_t;

hola_host_t *hola_host_create(const hola_host_config_t *cfg);
int hola_host_start(hola_host_t *h);
void hola_host_stop(hola_host_t *h);
void hola_host_destroy(hola_host_t *h);
const char *hola_host_server_id(const hola_host_t *h);
const char *hola_host_public_key_b64(const hola_host_t *h);
const char *hola_host_hostname(const hola_host_t *h);
const char *hola_host_relay_endpoint(const hola_host_t *h);
int hola_host_relay_use_tls(const hola_host_t *h);
const char *hola_host_pairing_url(const hola_host_t *h);

int hola_host_open_project(hola_host_t *h, const char *dir);

int hola_host_process_open_requests(hola_host_t *h);

#ifdef __cplusplus
}
#endif
#endif
