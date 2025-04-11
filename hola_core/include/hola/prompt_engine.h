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

#ifndef HOLA_PROMPT_ENGINE_H
#define HOLA_PROMPT_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include "agent_config.h"
#include "tool_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum hola_prompt_kind {
    HOLA_PROMPT_KIND_AGENT_SYSTEM = 0,
    HOLA_PROMPT_KIND_TASK,
    HOLA_PROMPT_KIND_IMAGE,
    HOLA_PROMPT_KIND_VIDEO,
    HOLA_PROMPT_KIND_FOTO_KIT
} hola_prompt_kind_t;

typedef struct hola_prompt_request {
    hola_prompt_kind_t kind;
    const char *brief;
    const char *engine_name;
    const char *foto_kind;
    const char *foto_mode;
    const char *foto_title;
    const char *foto_refs;
} hola_prompt_request_t;

typedef struct hola_prompt_engines hola_prompt_engines_t;

hola_prompt_engines_t *hola_prompt_engines_new(void);
void hola_prompt_engines_free(hola_prompt_engines_t *engines);

int hola_prompt_engines_load_builtin(hola_prompt_engines_t *engines);

int hola_prompt_engines_load_directory(hola_prompt_engines_t *engines, const char *dir);

int hola_prompt_engines_load_search_paths(hola_prompt_engines_t *engines, const char *paths);

const char *hola_prompt_engines_find_media(const hola_prompt_engines_t *engines, const char *name);
const char *hola_prompt_engines_find_guidance(const hola_prompt_engines_t *engines, const char *name);
bool hola_prompt_engines_has(const hola_prompt_engines_t *engines, const char *name);

void hola_prompt_engines_adopt(hola_prompt_engines_t *engines, const char *name,
                               const char *media, const char *guidance);

void hola_prompt_engines_list(const hola_prompt_engines_t *engines,
                              void (*cb)(const char *name, const char *media, void *ud),
                              void *ud);

char *hola_prompt_engines_default_dir(void);

bool hola_prompt_engine_is_hola_foto_model_id(const char *name);

const char *hola_prompt_engine_hola_foto_model_media(const char *name);

char *hola_prompt_engine_build(const hola_agent_config_t *cfg,
                                const hola_tool_registry_t *registry,
                                const hola_prompt_engines_t *engines,
                                const hola_prompt_request_t *req,
                                char **out_error);

char *hola_prompt_engine_build_user_message(const hola_prompt_request_t *req,
                                            const char *engine_name_or_auto);

#ifdef __cplusplus
}
#endif

#endif
