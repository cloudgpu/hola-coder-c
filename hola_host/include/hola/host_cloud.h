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

#ifndef HOLA_HOST_CLOUD_H
#define HOLA_HOST_CLOUD_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_CLOUD_DEFAULT_URL "https://work.cloudgpu.io"

#ifndef HOLA_CLOUD_DEFAULT_ENV
#define HOLA_CLOUD_DEFAULT_ENV "prod"
#endif

typedef struct {
    const char *name;
    const char *guc_url;
    const char *app_url;
    const char *relay;
    int relay_tls;
} hola_cloud_env_t;

const hola_cloud_env_t *hola_cloud_env_find(const char *name);
const hola_cloud_env_t *hola_cloud_env_default(void);

typedef struct {
    char device_code[160];
    char user_code[24];
    char verification_uri[300];
    char verification_uri_complete[340];
    int expires_in;
    int interval;
} hola_cloud_code_t;

typedef struct {
    char base_url[300];
    char token[300];
    char email[300];
    char api_base[340];
    char env[24];
    char app_url[300];
    char relay[200];
    int relay_tls;
} hola_cloud_creds_t;

int hola_cloud_request_code(const char *base_url, const char *client_name, hola_cloud_code_t *out, char *err, size_t errcap);

int hola_cloud_wait_for_token(const char *base_url, const hola_cloud_code_t *code, hola_cloud_creds_t *out,
                              int (*should_abort)(void *), void *user, char *err, size_t errcap);

int hola_cloud_register_host(const hola_cloud_creds_t *creds, const char *server_id, const char *public_key_b64,
                             const char *name, const char *relay_endpoint, int relay_tls, char *err, size_t errcap);

struct cJSON;
long hola_cloud_http_json(const char *method, const char *url, const char *bearer, const struct cJSON *body,
                          struct cJSON **resp, char *err, size_t errcap);

int hola_cloud_creds_load(const char *dir, hola_cloud_creds_t *out);
int hola_cloud_creds_save(const char *dir, const hola_cloud_creds_t *creds);
int hola_cloud_creds_clear(const char *dir);

#ifdef __cplusplus
}
#endif
#endif
