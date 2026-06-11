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

#ifndef HOLA_CODER_APP_SERVER_PROTOCOL_H
#define HOLA_CODER_APP_SERVER_PROTOCOL_H

#include "cJSON.h"
#include "hola/message.h"
#include <stddef.h>

typedef struct {
    cJSON *root;
    cJSON *id;
    const char *method;
    cJSON *params;
} hola_app_request_t;

int hola_app_request_parse(const char *line, hola_app_request_t *out,
                           char *err, size_t err_len);
void hola_app_request_clear(hola_app_request_t *req);

cJSON *hola_app_rpc_result(const cJSON *id, cJSON *result);
cJSON *hola_app_rpc_error(const cJSON *id, int code, const char *message);
cJSON *hola_app_notification(const char *method, cJSON *params);

cJSON *hola_app_token_usage_params(const char *thread_id, unsigned input,
                                   unsigned long cached_total, unsigned output,
                                   unsigned last_in, unsigned last_cached,
                                   unsigned last_out, unsigned context_window,
                                   unsigned calls);

char *hola_app_extract_input_text(const cJSON *params);

#define HOLA_APP_LOCAL_IMAGE_MAX HOLA_IMAGE_MAX_FILE_BYTES
int hola_app_extract_input_images(const cJSON *params, hola_message_t *msg,
                                  char *err, size_t err_len);

const char *hola_app_param_string(const cJSON *params, const char *name);
int hola_app_param_bool(const cJSON *params, const char *name, int fallback);

#endif
