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

#ifndef HOLA_HOST_SESSION_INTERNAL_H
#define HOLA_HOST_SESSION_INTERNAL_H

#include "host_session.h"

#include "cJSON.h"

typedef void (*hola_host_handler_fn)(hola_host_session_t *s, const cJSON *msg, const char *request_id);

typedef struct {
    const char *request;
    hola_host_handler_fn fn;
} hola_host_handler_t;

const char *hola_host_session_server_id(const hola_host_session_t *s);
const char *hola_host_session_hostname(const hola_host_session_t *s);
const char *hola_host_session_version(const hola_host_session_t *s);
const char *hola_host_session_relay_endpoint(const hola_host_session_t *s);
int hola_host_session_relay_use_tls(const hola_host_session_t *s);
const char *hola_host_session_pairing_url(const hola_host_session_t *s);

cJSON *hola_host_file_version(const char *cwd, const char *rel);

int hola_host_poller_watch_file(hola_host_session_t *s, const char *cwd, const char *rel, const char *sub_id, const cJSON *initial);
void hola_host_poller_unwatch_file(hola_host_session_t *s, const char *sub_id);
void hola_host_session_reply(hola_host_session_t *s, const char *reply_type, const char *request_id, cJSON *fields);

void hola_host_session_emit(hola_host_session_t *s, const char *type, cJSON *payload);

typedef struct hola_host_store hola_host_store_t;
void hola_host_session_attach_store(hola_host_session_t *s, hola_host_store_t *store);
hola_host_store_t *hola_host_session_store(const hola_host_session_t *s);
const char *hola_host_session_generation(const hola_host_session_t *s);

typedef struct hola_host_agents hola_host_agents_t;
typedef struct hola_host_client hola_host_client_t;
void hola_host_session_attach_agents(hola_host_session_t *s, hola_host_agents_t *agents);
hola_host_agents_t *hola_host_session_agents(const hola_host_session_t *s);
hola_host_client_t *hola_host_session_client(const hola_host_session_t *s);

void hola_host_uuid(char out[37]);

extern const hola_host_handler_t HOLA_HOST_UI_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_DATA_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_AGENT_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_FILES_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_GIT_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_TERMINAL_HANDLERS[];
extern const hola_host_handler_t HOLA_HOST_SCHEDULE_HANDLERS[];

void hola_host_terminal_nowait(hola_host_session_t *s, const cJSON *msg, const char *type);
void hola_host_terminal_binary(hola_host_session_t *s, const uint8_t *data, size_t len);
void hola_host_terminal_session_closed(hola_host_session_t *s);

void hola_host_git_drop_subscription(hola_host_session_t *s, const char *subscription_id);

#endif
