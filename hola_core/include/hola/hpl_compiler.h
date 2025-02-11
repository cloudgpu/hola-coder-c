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

#ifndef HOLA_HPL_COMPILER_H
#define HOLA_HPL_COMPILER_H

#include <stdbool.h>
#include <stddef.h>
#include "agent_config.h"
#include "tool_registry.h"
#include "knowledge_graph.h"
#include "project_memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_HPL_VERSION "1.0.0"
#define HOLA_HPL_COMPILER_NAME "hola-prompt/1.0.0"

typedef struct hola_prompt_file {
    const char *path;
    const char *content;
    int start_line;
    int end_line;
} hola_prompt_file_t;

typedef struct hola_prompt_input {

    const char *user_prompt;

    const hola_agent_config_t *config;

    const hola_tool_registry_t *registry;

    const hola_prompt_file_t *files;
    size_t file_count;

    const char *session_id;
    const char *model;
    const char *provider_name;

    const hola_project_memory_t *memory;

    const char *plan_text;

    const hola_knowledge_graph_t *graph;
    unsigned graph_max_nodes;

    unsigned max_tokens;
    bool strip_comments;
    bool minimal_mode;
} hola_prompt_input_t;

typedef struct hola_prompt_budget {
    unsigned max_context;
    unsigned reserved_output;
    unsigned available_input;
    unsigned tier0_tokens;
    unsigned tier1_tokens;
    unsigned tier1_graph_tokens;
    unsigned tier2_tokens;
    unsigned conversation_tokens;
    unsigned remaining_for_files;
} hola_prompt_budget_t;

typedef struct hola_prompt_tiers {
    char *tier0;
    char *tier1;
    char *tier2;
    char *full;
    char tier0_hash[65];
    char tier1_hash[65];
    hola_prompt_budget_t budget;
} hola_prompt_tiers_t;

typedef struct hola_prompt_adapter {
    const char *name;

    cJSON *(*build_messages)(const char *hpl_prompt,
                             const hola_prompt_tiers_t *tiers,
                             const cJSON *tools_json);

    cJSON *(*build_tools)(const char *hpl_tools_section);

    void (*apply_cache)(cJSON *messages, const hola_prompt_tiers_t *tiers);
} hola_prompt_adapter_t;

hola_prompt_tiers_t *hola_hpl_compile(const hola_prompt_input_t *input,
                                       char **error_msg);

void hola_prompt_tiers_free(hola_prompt_tiers_t *tiers);

void hola_hpl_sha256_hex(const char *text, char *out_hash);

unsigned hola_hpl_estimate_tokens(const char *text);

#ifdef __cplusplus
}
#endif

#endif
