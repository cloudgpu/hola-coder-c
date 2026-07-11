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

#ifndef HOLA_PROVIDER_H
#define HOLA_PROVIDER_H

#include "message.h"
#include <signal.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_provider hola_provider_t;
typedef struct hola_provider_capabilities hola_provider_capabilities_t;

typedef struct hola_provider_vtable {

    int (*chat)(hola_provider_t *provider,
                const char *model,
                const hola_message_t *messages,
                const cJSON *tools,
                float temperature,
                unsigned max_tokens,
                hola_response_t **out_resp);

    int (*chat_stream)(hola_provider_t *provider,
                       const char *model,
                       const hola_message_t *messages,
                       const cJSON *tools,
                       float temperature,
                       unsigned max_tokens,
                       hola_response_t **out_resp,
                       void (*on_delta)(const char *text, void *ud),
                       void (*on_reasoning)(const char *text, void *ud),
                       void *userdata);

    void (*destroy)(hola_provider_t *provider);

    long (*last_http_status)(const hola_provider_t *provider);

    const char *(*last_error)(const hola_provider_t *provider);

    void (*capabilities)(hola_provider_t *provider,
                         hola_provider_capabilities_t *caps);
} hola_provider_vtable_t;

struct hola_provider {
    const hola_provider_vtable_t *vt;
    char *provider_name;
    char *model;
    char *base_url;
    char *api_key;
    unsigned stream_read_timeout;

    const volatile sig_atomic_t *cancel_flag;

    const char *reasoning_effort;

    const char *prompt_cache_key;

    const char *extra_body;

    const char *trace_path;
};

static inline int hola_provider_chat(hola_provider_t *p,
                                       const char *model,
                                       const hola_message_t *msgs,
                                       const cJSON *tools,
                                       float temperature,
                                       unsigned max_tokens,
                                       hola_response_t **out) {
    return p && p->vt && p->vt->chat ? p->vt->chat(p, model, msgs, tools, temperature, max_tokens, out) : -1;
}

static inline int hola_provider_chat_stream(hola_provider_t *p,
                                              const char *model,
                                              const hola_message_t *msgs,
                                              const cJSON *tools,
                                              float temperature,
                                              unsigned max_tokens,
                                              hola_response_t **out,
                                              void (*on_delta)(const char*, void*),
                                              void (*on_reasoning)(const char*, void*),
                                              void *ud) {
    return p && p->vt && p->vt->chat_stream ? p->vt->chat_stream(p, model, msgs, tools, temperature, max_tokens, out, on_delta, on_reasoning, ud) : -1;
}

static inline void hola_provider_destroy(hola_provider_t *p) {
    if (p && p->vt && p->vt->destroy) p->vt->destroy(p);
}

static inline void hola_provider_set_stream_timeout(hola_provider_t *p,
                                                     unsigned seconds) {
    if (p) p->stream_read_timeout = seconds;
}

static inline void hola_provider_set_trace_path(hola_provider_t *p,
                                                const char *path) {
    if (p) p->trace_path = path;
}

static inline void hola_provider_set_cancel_flag(hola_provider_t *p,
                                                  const volatile sig_atomic_t *flag) {
    if (p) p->cancel_flag = flag;
}

static inline long hola_provider_last_http_status(const hola_provider_t *p) {
    return p && p->vt && p->vt->last_http_status ? p->vt->last_http_status(p) : 0;
}

static inline const char *hola_provider_last_error(const hola_provider_t *p) {
    return p && p->vt && p->vt->last_error ? p->vt->last_error(p) : "";
}

static inline void hola_provider_capabilities_query(
    hola_provider_t *p,
    hola_provider_capabilities_t *caps) {
    if (p && p->vt && p->vt->capabilities) p->vt->capabilities(p, caps);
}

hola_provider_t *hola_provider_create(const char *provider_name,
                                          const char *model,
                                          const char *base_url,
                                          const char *api_key,
                                          const char *api_mode);

void hola_provider_set_account_id(hola_provider_t *provider, const char *account_id);

const char *hola_provider_api_name(const hola_provider_t *provider);

const char *hola_reasoning_level_valid(const char *level);

cJSON *hola_provider_build_responses_input(const hola_message_t *messages,
                                           char **out_instructions);

cJSON *hola_provider_build_chat_body(const char *model,
                                     const hola_message_t *messages,
                                     const cJSON *tools,
                                     float temperature,
                                     unsigned max_tokens,
                                     bool stream,
                                     bool cache_control,
                                     const char *reasoning_override);
cJSON *hola_provider_build_anthropic_body(const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens);

#ifdef __cplusplus
}
#endif

#endif
