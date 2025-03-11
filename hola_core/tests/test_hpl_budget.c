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

#include "hola/hpl_budget.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int test_count = 0;
static int fail_count = 0;

#define ASSERT_TRUE(cond) do { \
    test_count++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        fail_count++; \
    } \
} while (0)

#define ASSERT_STR_EQ(a, b) ASSERT_TRUE(strcmp((a), (b)) == 0)

static void test_allocation_default_sums_to_100(void) {
    hpl_budget_allocation_t a;
    hpl_budget_allocation_default(&a);
    double sum = a.tier0_pct + a.tier1_pct + a.tier2_pct + a.conversation_pct;
    ASSERT_TRUE(fabs(sum - 1.0) < 0.001);
    double t1 = a.tier1_graph_pct + a.tier1_context_pct + a.tier1_files_pct;
    ASSERT_TRUE(fabs(t1 - a.tier1_pct) < 0.001);
}

static void test_allocation_small_context_sums_to_100(void) {
    hpl_budget_allocation_t a;
    hpl_budget_allocation_small_context(&a);
    double sum = a.tier0_pct + a.tier1_pct + a.tier2_pct + a.conversation_pct;
    ASSERT_TRUE(fabs(sum - 1.0) < 0.001);
    double t1 = a.tier1_graph_pct + a.tier1_context_pct + a.tier1_files_pct;
    ASSERT_TRUE(fabs(t1 - a.tier1_pct) < 0.001);
}

static void test_allocation_small_context_smaller_tier1(void) {
    hpl_budget_allocation_t d, s;
    hpl_budget_allocation_default(&d);
    hpl_budget_allocation_small_context(&s);
    ASSERT_TRUE(s.tier1_pct < d.tier1_pct);
    ASSERT_TRUE(s.conversation_pct > d.conversation_pct);
}

static void test_budget_compute_basic(void) {
    hpl_budget_t b = hpl_budget_compute(32768, 2048, 1000, 500, 200, 300);
    ASSERT_TRUE(b.max_context == 32768);
    ASSERT_TRUE(b.reserved_output == 2048);
    ASSERT_TRUE(b.available_input == 32768 - 2048);
    ASSERT_TRUE(b.remaining_for_files == 32768 - 2048 - 1000 - 500 - 200 - 300);
}

static void test_budget_compute_zero_context(void) {
    hpl_budget_t b = hpl_budget_compute(0, 2048, 100, 50, 20, 30);
    ASSERT_TRUE(b.available_input == 0);
    ASSERT_TRUE(b.remaining_for_files == 0);
}

static void test_budget_compute_negative_remaining(void) {
    hpl_budget_t b = hpl_budget_compute(4096, 1024, 9000, 500, 200, 300);
    ASSERT_TRUE(b.available_input == 3072);
    ASSERT_TRUE(b.remaining_for_files == 0);
}

static void test_budget_max_for_files(void) {
    hpl_budget_t b = hpl_budget_compute(16384, 1024, 1000, 500, 200, 300);
    ASSERT_TRUE(hpl_budget_max_for_files(&b) == b.remaining_for_files);
    ASSERT_TRUE(hpl_budget_max_for_files(&b) > 0);
    ASSERT_TRUE(hpl_budget_max_for_files(NULL) == 0);
}

static void test_budget_is_small_context(void) {
    ASSERT_TRUE(hpl_budget_is_small_context(8192));
    ASSERT_TRUE(hpl_budget_is_small_context(4096));
    ASSERT_TRUE(!hpl_budget_is_small_context(32768));
    ASSERT_TRUE(!hpl_budget_is_small_context(16384));
}

static void test_budget_estimate_tokens(void) {
    ASSERT_TRUE(hpl_budget_estimate_tokens("hello world") > 0);
    ASSERT_TRUE(hpl_budget_estimate_tokens("") == 0);
    ASSERT_TRUE(hpl_budget_estimate_tokens(NULL) == 0);
}

static void test_budget_print(void) {
    hpl_budget_t b = hpl_budget_compute(32768, 2048, 1000, 500, 200, 300);
    char out[512];
    hpl_budget_print(&b, out, sizeof(out));
    ASSERT_TRUE(out[0] != '\0');
    ASSERT_TRUE(strstr(out, "max_context=32768") != NULL);
    ASSERT_TRUE(strstr(out, "remaining_for_files=") != NULL);
    ASSERT_TRUE(strstr(out, "tier0=500") != NULL);
    hpl_budget_print(NULL, out, sizeof(out));
    ASSERT_TRUE(strstr(out, "null") != NULL);
}

static void test_allocation_default_graph_10pct(void) {
    hpl_budget_allocation_t a;
    hpl_budget_allocation_default(&a);
    ASSERT_TRUE(fabs(a.tier1_graph_pct - 0.10) < 0.001);
}

static void test_allocation_default_files_20pct(void) {
    hpl_budget_allocation_t a;
    hpl_budget_allocation_default(&a);
    ASSERT_TRUE(fabs(a.tier1_files_pct - 0.20) < 0.001);
}

int main(void) {
    test_allocation_default_sums_to_100();
    test_allocation_small_context_sums_to_100();
    test_allocation_small_context_smaller_tier1();
    test_budget_compute_basic();
    test_budget_compute_zero_context();
    test_budget_compute_negative_remaining();
    test_budget_max_for_files();
    test_budget_is_small_context();
    test_budget_estimate_tokens();
    test_budget_print();
    test_allocation_default_graph_10pct();
    test_allocation_default_files_20pct();
    printf("test_hpl_budget: %d checks, %d failures\n", test_count, fail_count);
    return fail_count ? 1 : 0;
}
