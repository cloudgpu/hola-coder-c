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

#ifndef HOLA_HPL_PROVIDER_ADAPTER_H
#define HOLA_HPL_PROVIDER_ADAPTER_H

#include <stdbool.h>
#include <stddef.h>

#include "hola/hpl_types.h"
#include "hola/hpl_compiler.h"
#include "hola/tool_registry.h"
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    cJSON *(*build_messages)(const hola_prompt_tiers_t *tiers,
                             const hola_tool_registry_t *registry,
                             const cJSON *conversation_history);
    cJSON *(*build_tools)(const hola_prompt_tiers_t *tiers,
                           const hola_tool_registry_t *registry);
    void (*apply_cache)(cJSON *messages, const hola_prompt_tiers_t *tiers);
} hpl_provider_adapter_t;

const hpl_provider_adapter_t *hpl_adapter_get(hpl_provider_t provider);

cJSON *hpl_adapter_build_messages_openai(const hola_prompt_tiers_t *tiers,
                                         const hola_tool_registry_t *registry,
                                         const cJSON *conversation_history);
cJSON *hpl_adapter_build_messages_anthropic(const hola_prompt_tiers_t *tiers,
                                             const hola_tool_registry_t *registry,
                                             const cJSON *conversation_history);
cJSON *hpl_adapter_build_messages_ollama(const hola_prompt_tiers_t *tiers,
                                         const hola_tool_registry_t *registry,
                                         const cJSON *conversation_history);

cJSON *hpl_adapter_build_tools_openai(const hola_prompt_tiers_t *tiers,
                                       const hola_tool_registry_t *registry);
cJSON *hpl_adapter_build_tools_anthropic(const hola_prompt_tiers_t *tiers,
                                          const hola_tool_registry_t *registry);
cJSON *hpl_adapter_build_tools_ollama(const hola_prompt_tiers_t *tiers,
                                      const hola_tool_registry_t *registry);

void hpl_adapter_apply_cache_openai(cJSON *messages,
                                    const hola_prompt_tiers_t *tiers);
void hpl_adapter_apply_cache_anthropic(cJSON *messages,
                                       const hola_prompt_tiers_t *tiers);
void hpl_adapter_apply_cache_ollama(cJSON *messages,
                                    const hola_prompt_tiers_t *tiers);

#ifdef __cplusplus
}
#endif

#endif
