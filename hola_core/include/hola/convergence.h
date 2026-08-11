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

#ifndef HOLA_CONVERGENCE_H
#define HOLA_CONVERGENCE_H

#include "tool_registry.h"
#include "provider.h"
#include "agent_callbacks.h"
#include <stdbool.h>

typedef struct hola_agent_config hola_agent_config_t;

#ifdef __cplusplus
extern "C" {
#endif

typedef enum hola_convergence_mode {
    HOLA_CONVERGENCE_OFF = 0,
    HOLA_CONVERGENCE_LIGHT,
    HOLA_CONVERGENCE_BALANCED,
    HOLA_CONVERGENCE_STRICT
} hola_convergence_mode_t;

typedef enum hola_agent_phase {
    HOLA_AGENT_PHASE_DISCOVER = 0,
    HOLA_AGENT_PHASE_ACT,
    HOLA_AGENT_PHASE_VERIFY,
    HOLA_AGENT_PHASE_FINAL
} hola_agent_phase_t;

typedef struct hola_convergence_policy {
    hola_convergence_mode_t mode;

    unsigned max_visible_tools;
    unsigned max_discovery_turns;
    unsigned max_consecutive_readonly_turns;
    unsigned max_convergence_nudges;
    unsigned max_schema_repair_attempts;
    unsigned max_unrelated_paths;

    bool phase_enforcement;
    bool dynamic_tool_filtering;
    bool stable_tool_selection;
    bool defer_mcp_tools;
    bool auto_schema_repair;
    bool project_grounding;
    bool include_project_manifest;
    bool restrict_unrelated_paths;
    bool prefer_task_effect_tools;
    bool allow_all_tools_when_relevant;

    bool require_completing_action;

} hola_convergence_policy_t;

hola_convergence_policy_t hola_convergence_policy_default(void);

bool hola_convergence_policy_from_json(cJSON *obj,
                                       hola_convergence_policy_t *out);

typedef struct hola_convergence_run hola_convergence_run_t;

hola_convergence_run_t *hola_convergence_run_start(
    const hola_convergence_policy_t *policy,
    const hola_agent_config_t *cfg,
    const char *task_text);

void hola_convergence_run_free(hola_convergence_run_t *run);

bool hola_convergence_mcp_deferred(const hola_convergence_policy_t *policy);

char **hola_convergence_mcp_window(const hola_convergence_run_t *run);
void hola_convergence_adopt_mcp_window(hola_convergence_run_t *run,
                                       const char *const *names);

void hola_convergence_route(hola_convergence_run_t *run, hola_tool_registry_t *registry,
                            const char *const *window, const char *const *picks);
bool hola_convergence_routed(const hola_convergence_run_t *run);
char **hola_convergence_route_window(const hola_convergence_run_t *run);
unsigned hola_convergence_route_misses(const hola_convergence_run_t *run);

hola_agent_phase_t hola_convergence_phase(const hola_convergence_run_t *run);

char *hola_convergence_after_response(hola_convergence_run_t *run,
                                      const hola_response_t *resp);

void hola_convergence_after_tool(hola_convergence_run_t *run,
                                 const hola_tool_entry_t *entry,
                                 const hola_tool_result_t *result,
                                 const cJSON *arguments);

cJSON *hola_convergence_build_tools(hola_convergence_run_t *run,
                                    hola_tool_registry_t *registry,
                                    const char **enabled_toolsets,
                                    const char **disabled_toolsets);

bool hola_convergence_tool_search_enabled(const hola_convergence_run_t *run);
bool hola_convergence_tool_is_loaded(const hola_convergence_run_t *run,
                                     const char *tool_name);

bool hola_convergence_tool_load_exact(hola_convergence_run_t *run,
                                      const char *tool_name);
char *hola_convergence_tool_search(hola_convergence_run_t *run,
                                   hola_tool_registry_t *registry,
                                   const char **enabled_toolsets,
                                   const char **disabled_toolsets,
                                   const cJSON *arguments);

char *hola_convergence_tool_suggest(hola_convergence_run_t *run,
                                    hola_tool_registry_t *registry,
                                    const char **enabled_toolsets,
                                    const char **disabled_toolsets,
                                    const char *bad_name,
                                    unsigned limit);

char *hola_convergence_decide_nudge(hola_convergence_run_t *run,
                                    const char *missing_param_hint);

bool hola_convergence_should_stop(hola_convergence_run_t *run,
                                  const char **out_reason);

bool hola_convergence_run_made_progress(const hola_convergence_run_t *run);

void hola_convergence_set_plan_complete(hola_convergence_run_t *run, bool complete);
bool hola_convergence_run_completed_action(const hola_convergence_run_t *run);
bool hola_convergence_run_project_changed(const hola_convergence_run_t *run);
bool hola_convergence_run_external_changed(const hola_convergence_run_t *run);
bool hola_convergence_run_verification_required(const hola_convergence_run_t *run);

void hola_convergence_require_runtime_verification(hola_convergence_run_t *run);
bool hola_convergence_run_runtime_verified(const hola_convergence_run_t *run);
bool hola_convergence_requires_completing_action(const hola_convergence_run_t *run);
bool hola_convergence_task_is_explicit_read_only(const char *task_text);

void hola_convergence_enter_phase(hola_convergence_run_t *run,
                                  hola_agent_phase_t phase);

hola_agent_phase_t hola_convergence_guess_initial_phase(
    const char *task_text,
    hola_tool_effect_mask_t acceptable_completion_effects);

const char *hola_convergence_phase_name(hola_agent_phase_t phase);

#ifdef __cplusplus
}
#endif

#endif
