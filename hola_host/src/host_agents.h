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

#ifndef HOLA_HOST_AGENTS_H
#define HOLA_HOST_AGENTS_H

#include "host_backend.h"
#include "host_store.h"

#include "cJSON.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_agents hola_host_agents_t;
typedef struct hola_host_policy hola_host_policy_t;
typedef struct hola_host_client hola_host_client_t;

typedef int (*hola_host_emit_fn)(void *ctx, const char *text, size_t len);

typedef hola_host_backend_t *(*hola_host_backend_factory_fn)(void *factory_user, hola_host_backend_line_fn on_line,
                                                             hola_host_backend_exit_fn on_exit, void *cb_user);

typedef struct {
    const char *const *agent_argv;
    const char *const *agent_env;
    hola_host_backend_factory_fn backend_factory;
    void *factory_user;
    const char *version;
    int rpc_timeout_ms;
    const char *state_path;
    const char *agent_cwd;
    int project_readers;
    int agent_env_replace;
    hola_host_policy_t *policy;
} hola_host_agents_config_t;

hola_host_agents_t *hola_host_agents_new(hola_host_store_t *store, const hola_host_agents_config_t *cfg);
void hola_host_agents_free(hola_host_agents_t *a);

hola_host_client_t *hola_host_agents_client_add(hola_host_agents_t *a, hola_host_emit_fn emit, void *ctx);
void hola_host_agents_client_remove(hola_host_agents_t *a, hola_host_client_t *c);

int hola_host_agents_handle(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg);

void hola_host_agents_subscribe(hola_host_agents_t *a, hola_host_client_t *c, int kind, char sub_out[37]);

cJSON *hola_host_agents_models(hola_host_agents_t *a);

int hola_host_agents_push(hola_host_agents_t *a, hola_host_client_t *c, const char *type, cJSON *payload);

void *hola_host_agents_ext(hola_host_agents_t *a);
void hola_host_agents_set_ext(hola_host_agents_t *a, void *ext, void (*destroy)(void *));

void *hola_host_agents_terminals(hola_host_agents_t *a);
void hola_host_agents_set_terminals(hola_host_agents_t *a, void *hub, void (*destroy)(void *));

void *hola_host_agents_schedules(hola_host_agents_t *a);
void hola_host_agents_set_schedules(hola_host_agents_t *a, void *sched, void (*destroy)(void *));

const char *hola_host_agents_state_path(hola_host_agents_t *a);

int hola_host_agents_run_prompt(hola_host_agents_t *a, const char *cwd, const char *model, const char *prompt, char agent_out[37],
                                char *err, size_t errcap);

int hola_host_agents_send_prompt(hola_host_agents_t *a, const char *agent_id, const char *text, char *err, size_t errcap);

hola_host_policy_t *hola_host_agents_policy(hola_host_agents_t *a);

hola_host_store_t *hola_host_agents_store(hola_host_agents_t *a);

void hola_host_agents_persist(hola_host_agents_t *a);

int hola_host_agents_open_project(hola_host_agents_t *a, const char *dir);

long long hola_host_agents_head_seq(hola_host_agents_t *a);

cJSON *hola_host_agents_entries(hola_host_agents_t *a);

#ifdef __cplusplus
}
#endif
#endif
