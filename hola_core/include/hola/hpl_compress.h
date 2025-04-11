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

#ifndef HOLA_HPL_COMPRESS_H
#define HOLA_HPL_COMPRESS_H

#include <stdbool.h>
#include <stddef.h>

#include "hola/hpl_types.h"
#include "hola/hpl_dict.h"
#include "hola/knowledge_graph.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HPL_CONTEXT_FILE_MAX_CHARS 20000

typedef struct {
    bool strip_comments;
    bool elide_signatures;
    bool elide_imports;
    bool normalize_whitespace;
    bool apply_dictionary;
    unsigned max_tokens;
    unsigned context_window;
    bool minimal_mode;
} hpl_compress_opts_t;

typedef struct {
    int truncations_applied;
    unsigned tokens_before;
    unsigned tokens_after;
    bool minimal_mode_triggered;
} hpl_compress_result_t;

void hpl_compress_opts_default(hpl_compress_opts_t *opts);

char *hpl_compress_files(const hpl_file_ref_t *files,
                        size_t file_count,
                        const hola_knowledge_graph_t *graph,
                        const hpl_dict_t *dict,
                        const hpl_compress_opts_t *opts,
                        hpl_compress_result_t *result);

char *hpl_compress_context(const char *context_text,
                           const hpl_file_ref_t *files,
                           size_t file_count,
                           const hpl_compress_opts_t *opts,
                           hpl_compress_result_t *result);

char *hpl_compress_section(const char *text,
                           const hpl_dict_t *dict,
                           const hpl_compress_opts_t *opts);

int hpl_dedup_files(hpl_file_ref_t *files,
                    size_t *file_count,
                    const char *context_text);

#ifdef __cplusplus
}
#endif

#endif
