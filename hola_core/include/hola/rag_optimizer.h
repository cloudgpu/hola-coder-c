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

#ifndef HOLA_RAG_OPTIMIZER_H
#define HOLA_RAG_OPTIMIZER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "hola/rag.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    size_t candidate_limit;
    size_t max_results;
    unsigned token_budget;
    unsigned per_result_token_budget;
    double min_score;
    double max_overlap;
    bool include_ids;
} hola_rag_optimize_options_t;

typedef struct {
    size_t candidates;
    size_t selected;
    unsigned raw_tokens;
    unsigned output_tokens;
    unsigned saved_tokens;
} hola_rag_optimize_stats_t;

hola_rag_optimize_options_t hola_rag_optimize_options_default(void);

hola_rag_status_t hola_rag_query_compact(
    const hola_rag_index_t *index,
    const char *query,
    const hola_rag_optimize_options_t *options,
    char **out_context,
    hola_rag_optimize_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif
