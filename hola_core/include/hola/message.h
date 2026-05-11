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

#ifndef HOLA_MESSAGE_H
#define HOLA_MESSAGE_H

#include <stddef.h>
#include <stdbool.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HOLA_ROLE_SYSTEM = 0,
    HOLA_ROLE_USER,
    HOLA_ROLE_ASSISTANT,
    HOLA_ROLE_TOOL,
} hola_role_t;

const char *hola_role_str(hola_role_t role);
hola_role_t hola_role_from_str(const char *s);

typedef struct hola_tool_call {
    char *id;
    char *name;
    cJSON *arguments;
    struct hola_tool_call *next;
} hola_tool_call_t;

hola_tool_call_t *hola_tool_call_new(const char *id,
                                         const char *name,
                                         const cJSON *arguments);
void hola_tool_call_free(hola_tool_call_t *tc);

typedef struct {
    char *mime;
    char *data_b64;
} hola_image_t;

#define HOLA_MESSAGE_MAX_IMAGES 8
#define HOLA_IMAGE_MAX_B64_BYTES (8u * 1024u * 1024u)

#define HOLA_IMAGE_MAX_FILE_BYTES (6L * 1024L * 1024L)

const char *hola_image_mime_from_magic(const unsigned char *b, size_t n);

int hola_image_load_file(const char *path, char **mime_out, char **b64_out,
                         char *err, size_t err_len);

typedef struct hola_message {
    hola_role_t role;
    char *content;
    hola_image_t *images;
    size_t image_count;
    char *tool_call_id;
    char *name;
    hola_tool_call_t *tool_calls;
    char *reasoning;
    char *finish_reason;
    unsigned token_count;

    bool volatile_tail;

    bool control;

    struct hola_message *prev;
    struct hola_message *next;
} hola_message_t;

int hola_message_add_image(hola_message_t *msg, const char *mime,
                           const char *base64_data);

char *hola_image_data_url(const hola_image_t *img);

char *hola_message_text_for_store(const hola_message_t *msg);

hola_message_t *hola_message_new(hola_role_t role, const char *content);
hola_message_t *hola_message_tool_result(const char *tool_call_id,
                                             const char *name,
                                             const char *content);

bool hola_message_tool_failed(const hola_message_t *msg);

void hola_message_free(hola_message_t *msg);

void hola_message_chain_free(hola_message_t *head);

size_t hola_message_chain_len(const hola_message_t *head);

hola_message_t *hola_message_dup(const hola_message_t *msg);

hola_message_t *hola_message_chain_dup(const hola_message_t *head);

hola_message_t *hola_message_chain_splice(hola_message_t *start,
                                               hola_message_t *end);

hola_message_t *hola_message_chain_append(hola_message_t *dst_tail,
                                               hola_message_t *src_head);

hola_message_t *hola_message_chain_tail(hola_message_t *head);

typedef struct hola_response {
    char *content;
    hola_tool_call_t *tools;
    char *finish_reason;
    char *reasoning;
    unsigned prompt_tokens;
    unsigned completion_tokens;
    unsigned cached_prompt_tokens;
    bool cache_reported;
} hola_response_t;

hola_response_t *hola_response_new(void);
void hola_response_free(hola_response_t *resp);

#ifdef __cplusplus
}
#endif

#endif
