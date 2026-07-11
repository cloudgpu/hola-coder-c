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

#ifndef HOLA_SKILLS_H
#define HOLA_SKILLS_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_skills hola_skills_t;

typedef struct hola_skill hola_skill_t;

hola_skills_t *hola_skills_new(void);
void hola_skills_free(hola_skills_t *skills);

hola_skills_t *hola_skills_ref(hola_skills_t *skills);

int hola_skills_load_directory(hola_skills_t *skills, const char *dir);

int hola_skills_load_search_paths(hola_skills_t *skills, const char *paths);

size_t hola_skills_count(const hola_skills_t *skills);
const hola_skill_t *hola_skills_get(const hola_skills_t *skills, size_t idx);
const hola_skill_t *hola_skills_find(const hola_skills_t *skills, const char *name);

const char *hola_skill_name(const hola_skill_t *skill);
const char *hola_skill_version(const hola_skill_t *skill);
const char *hola_skill_description(const hola_skill_t *skill);
const char *hola_skill_prompt(const hola_skill_t *skill);
const char *const *hola_skill_toolsets(const hola_skill_t *skill);
const char *const *hola_skill_mcp_servers(const hola_skill_t *skill);

int hola_skill_activate(hola_skills_t *skills, const char *name);
void hola_skill_deactivate(hola_skills_t *skills, const char *name);
bool hola_skill_is_active(const hola_skills_t *skills, const char *name);

char *hola_skills_build_active_prompt(const hola_skills_t *skills);

char *hola_skills_expand_mentions(const hola_skills_t *skills, const char *text);

char *hola_skills_list_markdown(const hola_skills_t *skills);

char *hola_skills_index_prompt(const hola_skills_t *skills);

int hola_skills_save(const char *dir, const char *name,
                     const char *prompt, const char *meta_json);

char *hola_skills_default_dir(void);

#ifdef __cplusplus
}
#endif

#endif
