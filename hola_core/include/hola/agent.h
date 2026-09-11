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

#ifndef HOLA_AGENT_H
#define HOLA_AGENT_H

#include "agent_config.h"
#include "agent_callbacks.h"
#include "provider.h"
#include "tool_registry.h"
#include "session_db.h"
#include "message.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_agent hola_agent_t;

hola_agent_t *hola_agent_create(const hola_agent_config_t *cfg,
                                    hola_tool_registry_t *registry,
                                    hola_provider_t *provider,
                                    hola_session_db_t *session_db);

void hola_agent_destroy(hola_agent_t *agent);

void hola_agent_reset(hola_agent_t *agent);

void hola_agent_set_system_prompt(hola_agent_t *agent,
                                    const char *system_prompt);

void hola_agent_set_trace_dir(hola_agent_t *agent, const char *trace_dir);

int hola_agent_load_session(hola_agent_t *agent, const char *session_id);

const char *hola_agent_session_id(const hola_agent_t *agent);

const char *hola_agent_chat_id(const hola_agent_t *agent);

int hola_agent_run(hola_agent_t *agent,
                     const char *user_input,
                     const hola_agent_callbacks_t *callbacks,
                     void *userdata,
                     char **out_result);

int hola_agent_run_with_images(hola_agent_t *agent,
                               const char *user_input,
                               const hola_image_t *images,
                               size_t image_count,
                               const hola_agent_callbacks_t *callbacks,
                               void *userdata,
                               char **out_result);

#define HOLA_AGENT_RUN_STOPPED 2

typedef struct hola_run_summary {
    unsigned files_changed;
    const char *const *changed_paths;
    unsigned changed_path_count;
    unsigned commands;
    unsigned commands_failed;
    unsigned plan_tasks;
    unsigned plan_done;
    const char *plan_next;
} hola_run_summary_t;

void hola_agent_run_summary(const hola_agent_t *agent, hola_run_summary_t *out);

char *hola_run_summary_line(const hola_run_summary_t *summary);

#define HOLA_AGENT_IMAGES_REFUSED_TEXT \
    "This model cannot read images. Pick a vision model or remove the image."

bool hola_agent_images_refused(const hola_agent_t *agent);

int hola_agent_queue_image(hola_agent_t *agent, const char *mime,
                           const char *data_b64);

void hola_agent_interrupt(hola_agent_t *agent);

bool hola_agent_was_interrupted(const hola_agent_t *agent);

const hola_agent_config_t *hola_agent_config(const hola_agent_t *agent);

void hola_agent_set_convergence_mode(hola_agent_t *agent,
                                     hola_convergence_mode_t mode);

void hola_agent_set_allow_questions(hola_agent_t *agent, bool enabled);
int hola_agent_set_toolset_enabled(hola_agent_t *agent, const char *toolset, bool enabled);
typedef char **(*hola_tool_selector_fn)(const char *request, const cJSON *catalog, void *userdata);
void hola_agent_set_tool_selector(hola_agent_t *agent, hola_tool_selector_fn fn, void *userdata);

bool hola_agent_last_turn_asked_user(const hola_agent_t *agent);

bool hola_response_asks_user(const char *text);

bool hola_agent_run_made_progress(const hola_agent_t *agent);
bool hola_agent_run_completed_action(const hola_agent_t *agent);

void hola_agent_run_usage(const hola_agent_t *agent, unsigned *prompt_tokens,
                          unsigned *completion_tokens, unsigned *turns);

unsigned long hola_agent_run_cached_tokens(const hola_agent_t *agent);

bool hola_agent_cache_reported(const hola_agent_t *agent);

void hola_agent_last_call_usage(const hola_agent_t *agent, unsigned *prompt_tokens,
                                unsigned *completion_tokens, unsigned *cached_tokens);

unsigned hola_agent_request_budget(const hola_agent_t *agent);

const hola_message_t *hola_agent_messages(const hola_agent_t *agent);
bool hola_agent_run_project_changed(const hola_agent_t *agent);
bool hola_agent_run_verification_required(const hola_agent_t *agent);

#ifdef __cplusplus
}
#endif

#endif
