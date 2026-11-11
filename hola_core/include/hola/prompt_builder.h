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

#ifndef HOLA_PROMPT_BUILDER_H
#define HOLA_PROMPT_BUILDER_H

#include <stdbool.h>
#include "agent_config.h"
#include "tool_registry.h"
#include "hpl_compiler.h"
#include "hpl_provider_adapter.h"

#ifdef __cplusplus
extern "C" {
#endif

char *hola_prompt_scan_content(const char *content, const char *filename);

char *hola_prompt_load_soul_md(void);

char *hola_prompt_load_user_md(void);

char *hola_prompt_build_context_files(const char *cwd, bool skip_soul);

char *hola_prompt_build_environment_hints(void);

hola_prompt_tiers_t hola_prompt_build_tiers(
    const hola_agent_config_t *cfg,
    const hola_tool_registry_t *registry,
    const char *session_id,
    const char *model,
    const char *provider_name);

char *hola_prompt_build_system_prompt(
    const hola_agent_config_t *cfg,
    const hola_tool_registry_t *registry,
    const char *session_id,
    const char *model,
    const char *provider_name);

char *hola_prompt_build_hpl(
    const hola_agent_config_t *cfg,
    const hola_tool_registry_t *registry,
    const char *session_id,
    const char *model,
    const char *provider_name,
    hola_knowledge_graph_t *graph);

hola_prompt_tiers_t *hola_prompt_compile_hpl(
    const hola_agent_config_t *cfg,
    const hola_tool_registry_t *registry,
    const char *session_id,
    const char *model,
    const char *provider_name,
    hola_knowledge_graph_t *graph);

#ifdef __cplusplus
}
#endif

#endif
