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

#ifndef HOLA_CODER_APP_SERVER_MODEL_H
#define HOLA_CODER_APP_SERVER_MODEL_H

#include "cJSON.h"
#include "hola/agent.h"
#include "hola/agent_config.h"
#include "hola/provider.h"
#include "hola/session_db.h"
#include "hola/tool_registry.h"
#include <pthread.h>
#include <stdbool.h>

typedef struct hola_app_thread {
    char *id;
    hola_agent_t *agent;
    hola_provider_t *provider;
    char *profile;
    char *active_turn_id;
    bool turn_active;
    struct hola_app_thread *next;
} hola_app_thread_t;

typedef struct {
    const hola_agent_config_t *config;
    hola_tool_registry_t *registry;
    hola_provider_t *provider;
    hola_session_db_t *db;
    hola_app_thread_t *threads;
    pthread_mutex_t lock;
    hola_agent_config_t *owned_config;
    char *bound_root;
    char *active_profile;
} hola_app_model_t;

int hola_app_model_init(hola_app_model_t *model,
                        const hola_agent_config_t *config,
                        hola_tool_registry_t *registry,
                        hola_provider_t *provider,
                        hola_session_db_t *db);
void hola_app_model_destroy(hola_app_model_t *model);

int hola_app_model_bind_root(hola_app_model_t *model, const char *cwd,
                             char *err, size_t err_size);

void hola_app_model_set_active_profile(hola_app_model_t *model, const char *name);

int hola_app_model_select_profile(hola_app_model_t *model, hola_app_thread_t *thread,
                                  const char *name, char *err, size_t err_size);

hola_app_thread_t *hola_app_model_start_thread(hola_app_model_t *model);
hola_app_thread_t *hola_app_model_resume_thread(hola_app_model_t *model,
                                                const char *thread_id);
hola_app_thread_t *hola_app_model_find_thread(hola_app_model_t *model,
                                              const char *thread_id);
int hola_app_model_delete_thread(hola_app_model_t *model, const char *thread_id);
int hola_app_model_set_name(hola_app_model_t *model, const char *thread_id,
                            const char *name);

bool hola_app_is_file_edit_tool(const char *name);

cJSON *hola_app_tool_call_item(const char *id, const char *tool, cJSON *args,
                               const char *status, const char *content,
                               const char *error_message);

cJSON *hola_app_model_thread_json(hola_app_model_t *model, const char *thread_id,
                                  bool include_turns);
cJSON *hola_app_model_list_threads(hola_app_model_t *model, int limit);
cJSON *hola_app_model_list_threads_in(hola_app_model_t *model, int limit, const cJSON *sources);

#endif
