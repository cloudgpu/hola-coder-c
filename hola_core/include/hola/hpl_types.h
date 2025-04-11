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

#ifndef HOLA_HPL_TYPES_H
#define HOLA_HPL_TYPES_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HPL_SECTION_HEADER = 0,
    HPL_SECTION_IDENTITY,
    HPL_SECTION_ENV,
    HPL_SECTION_DICT,
    HPL_SECTION_TOOLS,
    HPL_SECTION_GRAPH,
    HPL_SECTION_CONTEXT,
    HPL_SECTION_FILES,
    HPL_SECTION_MEMORY,
    HPL_SECTION_PLAN,
    HPL_SECTION_SESSION,
    HPL_SECTION_TASK,
    HPL_SECTION_COUNT
} hpl_section_t;

typedef struct {
    hpl_section_t id;
    const char *name;
    int tier;
} hpl_section_meta_t;

extern const hpl_section_meta_t hpl_sections[HPL_SECTION_COUNT];

const char *hpl_section_name(hpl_section_t s);
int hpl_section_tier(hpl_section_t s);
hpl_section_t hpl_section_from_name(const char *name);

typedef enum {
    HPL_PROVIDER_OPENAI = 0,
    HPL_PROVIDER_ANTHROPIC,
    HPL_PROVIDER_OLLAMA,
    HPL_PROVIDER_VLLM
} hpl_provider_t;

typedef struct {
    char *path;
    char *content;
    int start_line;
    int end_line;
} hpl_file_ref_t;

void hpl_file_ref_init(hpl_file_ref_t *f);
void hpl_file_ref_free(hpl_file_ref_t *f);
hpl_file_ref_t *hpl_file_ref_new(const char *path, const char *content,
                                 int start_line, int end_line);

typedef struct hpl_input {
    const char *user_prompt;
    const char *identity;
    const char *model;
    const char *provider_name;
    hpl_provider_t provider;
    const char *session_id;
    const char *tool_parser;
    bool disable_thinking;

    hpl_file_ref_t *files;
    size_t file_count;

    const char *context_text;
    const char *memory_text;
    const char *plan_text;

    unsigned max_tokens;
    unsigned context_window;
    unsigned reserved_output;
    bool strip_comments;
    bool minimal_mode;
} hpl_input_t;

void hpl_input_init(hpl_input_t *in);
void hpl_input_free(hpl_input_t *in);

typedef struct {
    char *tier0;
    char *tier1;
    char *tier2;
    char *tier0_hash;
    char *tier1_hash;
} hpl_tiers_t;

void hpl_tiers_init(hpl_tiers_t *t);
void hpl_tiers_free(hpl_tiers_t *t);

#ifdef __cplusplus
}
#endif

#endif
