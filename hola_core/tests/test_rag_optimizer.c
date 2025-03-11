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

#include "test_framework.h"
#include "hola/rag.h"
#include "hola/rag_optimizer.h"
#include "hola/token_estimator.h"

#include <stdlib.h>
#include <string.h>

TEST(defaults_are_conservative) {
    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    ASSERT_EQ((long)o.candidate_limit, 16L);
    ASSERT_EQ((long)o.max_results, 5L);
    ASSERT_EQ((long)o.token_budget, 1000L);
    ASSERT_EQ((long)o.per_result_token_budget, 320L);
    ASSERT_TRUE(o.max_overlap > 0.0 && o.max_overlap <= 1.0);
}

TEST(compact_query_obeys_hard_budget) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "a", "payment retry backoff provider failure circuit breaker retry retry retry with a long explanation of the complete processing path and recovery behavior"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "b", "payment retry state stores attempts and retry timing while preserving payout state across provider failures and subsequent recovery"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "c", "payment retry diagnostics record errors and failure classifications for later inspection by operators"), (int)HOLA_RAG_OK);

    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.token_budget = 48;
    o.per_result_token_budget = 24;
    o.max_overlap = 1.0;

    char *ctx = NULL;
    hola_rag_optimize_stats_t stats;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "payment retry", &o, &ctx, &stats), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(hola_estimate_tokens(ctx) <= o.token_budget);
    ASSERT_EQ((long)stats.output_tokens, (long)hola_estimate_tokens(ctx));
    ASSERT_TRUE(stats.selected >= 1);
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(excerpt_focuses_on_query_match) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    const char *text =
        "boilerplate boilerplate boilerplate boilerplate boilerplate boilerplate "
        "boilerplate boilerplate boilerplate boilerplate boilerplate boilerplate "
        "critical authentication handler validates jwt tokens and refresh state "
        "tail tail tail tail tail tail tail tail tail tail tail tail";
    ASSERT_EQ((int)hola_rag_add_text(idx, "auth", text), (int)HOLA_RAG_OK);

    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.token_budget = 45;
    o.per_result_token_budget = 28;

    char *ctx = NULL;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "authentication handler", &o, &ctx, NULL), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(strstr(ctx, "critical authentication handler") != NULL);
    ASSERT_TRUE(strlen(ctx) < strlen(text) + 32);
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(overlap_suppresses_redundant_results) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "one", "retry engine exponential backoff jitter provider failure recovery payout state"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "two", "retry engine exponential backoff jitter provider failure recovery payout state details"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "three", "retry audit log stores timestamps error codes and operator diagnostics"), (int)HOLA_RAG_OK);

    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.max_overlap = 0.70;
    o.token_budget = 300;

    char *ctx = NULL;
    hola_rag_optimize_stats_t stats;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "retry engine failure", &o, &ctx, &stats), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(stats.selected < stats.candidates);
    ASSERT_TRUE(stats.selected >= 1);
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(max_results_caps_output) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "a", "shared alpha unique_a"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "b", "shared beta unique_b"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "c", "shared gamma unique_c"), (int)HOLA_RAG_OK);

    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.max_results = 1;
    o.max_overlap = 1.0;

    char *ctx = NULL;
    hola_rag_optimize_stats_t stats;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "shared", &o, &ctx, &stats), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)stats.selected, 1L);
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(no_match_returns_empty_context) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "a", "alpha beta gamma"), (int)HOLA_RAG_OK);

    char *ctx = NULL;
    hola_rag_optimize_stats_t stats;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "unrelated omega", NULL, &ctx, &stats), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(ctx);
    ASSERT_STREQ(ctx, "");
    ASSERT_EQ((long)stats.selected, 0L);
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(stats_measure_token_savings) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    const char *text =
        "compression compression compression compression compression compression "
        "token budget retrieval context relevant excerpt source metadata repeated "
        "details details details details details details details details details details";
    ASSERT_EQ((int)hola_rag_add_text(idx, "long", text), (int)HOLA_RAG_OK);

    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.per_result_token_budget = 16;
    o.token_budget = 32;

    char *ctx = NULL;
    hola_rag_optimize_stats_t stats;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "retrieval context", &o, &ctx, &stats), (int)HOLA_RAG_OK);
    ASSERT_TRUE(stats.raw_tokens >= stats.output_tokens);
    ASSERT_EQ((long)stats.saved_tokens, (long)(stats.raw_tokens - stats.output_tokens));
    free(ctx);
    hola_rag_index_free(idx);
}

TEST(invalid_overlap_is_rejected) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "a", "alpha beta"), (int)HOLA_RAG_OK);
    hola_rag_optimize_options_t o = hola_rag_optimize_options_default();
    o.max_overlap = 1.5;
    char *ctx = NULL;
    ASSERT_EQ((int)hola_rag_query_compact(idx, "alpha", &o, &ctx, NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_NULL(ctx);
    hola_rag_index_free(idx);
}

int main(void) {
    RUN_TEST(defaults_are_conservative);
    RUN_TEST(compact_query_obeys_hard_budget);
    RUN_TEST(excerpt_focuses_on_query_match);
    RUN_TEST(overlap_suppresses_redundant_results);
    RUN_TEST(max_results_caps_output);
    RUN_TEST(no_match_returns_empty_context);
    RUN_TEST(stats_measure_token_savings);
    RUN_TEST(invalid_overlap_is_rejected);
    return REPORT();
}
