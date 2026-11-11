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

#ifndef HOLA_PROFILE_H
#define HOLA_PROFILE_H

#include "hola/agent_config.h"
#include <stdbool.h>

typedef struct {
    char *name;
    char *model;
    char *provider_name;
    char *base_url;
    char *api_key;
    char *api_mode;
    unsigned max_tokens;
    bool has_max_tokens;
    float temperature;
    bool has_temperature;
    unsigned stream_read_timeout;
    bool has_stream_read_timeout;
    bool use_hpl_prompt;
    bool has_use_hpl_prompt;
    char **enabled_toolsets;
    char **disabled_toolsets;
    bool disable_thinking;
    bool has_disable_thinking;
    unsigned request_token_budget;
    unsigned context_length;
    bool skip_context_files;
    bool has_skip_context_files;
    char *reasoning_direct;
    char *loop;
    char *tool_router;
    char *reasoning_strength;
    bool cache_control;
    bool has_cache_control;
    bool prompt_cache_key;
    bool has_prompt_cache_key;
    char *extra_body;
    unsigned requests_per_minute;
    unsigned rate_limit_max_wait_s;
    bool local16g;
    bool has_local16g;
    hola_convergence_policy_t convergence_policy;
    bool has_convergence_policy;
    hola_tool_call_parser_t tool_call_parser;

    char **workers;
    char *role;
    unsigned delegate_max_turns;
    unsigned delegate_max_tokens;
    char *delegate_default_mode;
} hola_profile_t;

int hola_profile_load(const char *name, const char *project_root, hola_profile_t *out);

void hola_profile_apply_to_config(const hola_profile_t *p, hola_agent_config_t *cfg);

void hola_profile_apply_to_config_ex(const hola_profile_t *p, hola_agent_config_t *cfg,
                                     bool export_env);

void hola_profile_free(hola_profile_t *p);

char **hola_profile_list(const char *project_root, const char **default_name);
void hola_profile_list_free(char **names);

char *hola_profile_decision_name(const char *project_root);

#endif
