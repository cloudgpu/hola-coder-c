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

#ifndef HOLA_AGENT_CONFIG_H
#define HOLA_AGENT_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include "tool.h"
#include "retry_engine.h"
#include "skills.h"
#include "convergence.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_knowledge_graph hola_knowledge_graph_t;
typedef struct hola_prompt_engines hola_prompt_engines_t;

typedef enum hola_tool_call_parser {
    HOLA_TOOL_CALL_PARSER_OPENAI = 0,
    HOLA_TOOL_CALL_PARSER_XML,
    HOLA_TOOL_CALL_PARSER_JSON,
    HOLA_TOOL_CALL_PARSER_HERMES,
    HOLA_TOOL_CALL_PARSER_QWEN,
} hola_tool_call_parser_t;

typedef struct hola_agent_config {

    char *provider_name;
    char *model;
    char *base_url;
    char *api_key;
    char *api_mode;

    char *system_prompt;
    char *system_prompt_append;
    float temperature;
    unsigned max_tokens;
    unsigned max_turns;
    bool streaming;
    bool tools_enabled;

    hola_tool_call_parser_t tool_call_parser;

    bool disable_thinking;

    unsigned context_length;

    unsigned request_token_budget;

    char **enabled_toolsets;
    char **disabled_toolsets;
    char **pinned_toolsets;

    hola_failover_node_t *fallback_chain;

    bool compression_enabled;
    float compression_threshold_percent;
    unsigned compression_minimum_tokens;
    unsigned max_compression_attempts;

    char *session_source;
    char *db_path;

    hola_tool_effect_mask_t acceptable_completion_effects;

    hola_convergence_policy_t convergence_policy;

    char *soul_md_path;
    bool custom_persona;
    bool skip_context_files;
    bool use_hpl_prompt;

    char *final_response_sentinel;
    bool final_response_sentinel_preempts_tools;

    unsigned api_timeout;
    unsigned stream_read_timeout;

    bool auto_plan;
    bool plan_mode;
    bool include_active_plan;

    bool allow_sudo;
    bool allow_network;
    bool require_approval_for_writes;
    bool require_approval_for_medium_risk;
    bool require_approval_for_high_risk;
    bool block_dangerous;
    unsigned command_timeout_ms;
    size_t command_max_output_bytes;

    char *project_root;
    bool confine_to_project_root;

    hola_skills_t *skills;

    hola_knowledge_graph_t *knowledge_graph;

    hola_prompt_engines_t *prompt_engines;

    char *trace_dir;

    char **workers;
    char *agent_role;
    unsigned delegate_max_turns;
    unsigned delegate_max_tokens;
    char *delegate_default_mode;

    bool prompt_cache_key;

    char *extra_body;

    unsigned requests_per_minute;
    unsigned rate_limit_max_wait_s;
} hola_agent_config_t;

hola_agent_config_t *hola_agent_config_default(void);
void hola_agent_config_free(hola_agent_config_t *cfg);

void hola_agent_config_clear(hola_agent_config_t *cfg);

hola_agent_config_t *hola_agent_config_dup(const hola_agent_config_t *cfg);

bool hola_agent_loop_active(void);
void hola_agent_loop_env_defaults(void);
void hola_agent_loop_apply(hola_agent_config_t *cfg);

struct hola_tool_registry;
int hola_agent_config_set_toolset_enabled(hola_agent_config_t *cfg,
                                          struct hola_tool_registry *reg,
                                          const char *toolset, bool enabled);

#ifdef __cplusplus
}
#endif

#endif
