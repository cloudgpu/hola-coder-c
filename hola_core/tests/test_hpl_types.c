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

#include "hola/hpl_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void test_section_order(void) {
    ASSERT_TRUE(hpl_sections[0].id == HPL_SECTION_HEADER);
    ASSERT_TRUE(hpl_sections[1].id == HPL_SECTION_IDENTITY);
    ASSERT_TRUE(hpl_sections[2].id == HPL_SECTION_ENV);
    ASSERT_TRUE(hpl_sections[3].id == HPL_SECTION_DICT);
    ASSERT_TRUE(hpl_sections[4].id == HPL_SECTION_TOOLS);
    ASSERT_TRUE(hpl_sections[5].id == HPL_SECTION_GRAPH);
    ASSERT_TRUE(hpl_sections[6].id == HPL_SECTION_CONTEXT);
    ASSERT_TRUE(hpl_sections[7].id == HPL_SECTION_FILES);
    ASSERT_TRUE(hpl_sections[8].id == HPL_SECTION_MEMORY);
    ASSERT_TRUE(hpl_sections[9].id == HPL_SECTION_PLAN);
    ASSERT_TRUE(hpl_sections[10].id == HPL_SECTION_SESSION);
    ASSERT_TRUE(hpl_sections[11].id == HPL_SECTION_TASK);
    ASSERT_TRUE(HPL_SECTION_COUNT == 12);
}

static void test_section_name_roundtrip(void) {
    for (int i = 0; i < HPL_SECTION_COUNT; i++) {
        const char *name = hpl_section_name((hpl_section_t)i);
        ASSERT_TRUE(name != NULL);
        hpl_section_t back = hpl_section_from_name(name);
        ASSERT_TRUE(back == (hpl_section_t)i);
    }
}

static void test_section_tier_values(void) {
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_HEADER) == 0);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_IDENTITY) == 0);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_ENV) == 0);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_DICT) == 0);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_TOOLS) == 0);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_GRAPH) == 1);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_CONTEXT) == 1);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_FILES) == 1);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_MEMORY) == 2);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_PLAN) == 2);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_SESSION) == 2);
    ASSERT_TRUE(hpl_section_tier(HPL_SECTION_TASK) == 2);
}

static void test_section_from_unknown_name(void) {
    ASSERT_TRUE(hpl_section_from_name("nope") == HPL_SECTION_COUNT);
    ASSERT_TRUE(hpl_section_from_name(NULL) == HPL_SECTION_COUNT);
    ASSERT_TRUE(hpl_section_name((hpl_section_t)999) == NULL);
    ASSERT_TRUE(hpl_section_tier((hpl_section_t)999) == -1);
}

static void test_file_ref_new_free(void) {
    hpl_file_ref_t *f = hpl_file_ref_new("src/main.c", "int main(){}", 1, 10);
    ASSERT_TRUE(f != NULL);
    ASSERT_STR_EQ(f->path, "src/main.c");
    ASSERT_STR_EQ(f->content, "int main(){}");
    ASSERT_TRUE(f->start_line == 1);
    ASSERT_TRUE(f->end_line == 10);
    free(f->path);
    free(f->content);
    free(f);

    hpl_file_ref_t g;
    hpl_file_ref_init(&g);
    ASSERT_TRUE(g.path == NULL && g.content == NULL);
    ASSERT_TRUE(g.start_line == 0 && g.end_line == 0);
    g.path = strdup("x");
    g.content = strdup("y");
    hpl_file_ref_free(&g);
    ASSERT_TRUE(g.path == NULL && g.content == NULL);
}

static void test_input_init_free(void) {
    hpl_input_t in;
    hpl_input_init(&in);
    ASSERT_TRUE(in.user_prompt == NULL);
    ASSERT_TRUE(in.provider == HPL_PROVIDER_OPENAI);
    ASSERT_TRUE(in.files == NULL);
    ASSERT_TRUE(in.file_count == 0);

    in.files = calloc(2, sizeof(hpl_file_ref_t));
    in.file_count = 2;
    in.files[0].path = strdup("a.c");
    in.files[0].content = strdup("x");
    in.files[1].path = strdup("b.c");
    hpl_input_free(&in);
    ASSERT_TRUE(in.files == NULL);
    ASSERT_TRUE(in.file_count == 0);
}

static void test_tiers_init_free(void) {
    hpl_tiers_t t;
    hpl_tiers_init(&t);
    ASSERT_TRUE(t.tier0 == NULL && t.tier1 == NULL && t.tier2 == NULL);
    t.tier0 = strdup("a");
    t.tier1 = strdup("b");
    t.tier2 = strdup("c");
    t.tier0_hash = strdup("h0");
    t.tier1_hash = strdup("h1");
    hpl_tiers_free(&t);
    ASSERT_TRUE(t.tier0 == NULL && t.tier1 == NULL && t.tier2 == NULL);
    ASSERT_TRUE(t.tier0_hash == NULL && t.tier1_hash == NULL);
}

int main(void) {
    fprintf(stderr, "RUN test_hpl_types\n");
    test_section_order();
    test_section_name_roundtrip();
    test_section_tier_values();
    test_section_from_unknown_name();
    test_file_ref_new_free();
    test_input_init_free();
    test_tiers_init_free();
    fprintf(stderr, "  %d checks, %d failures\n", test_count, fail_count);
    if (fail_count > 0) return 1;
    fprintf(stderr, "All HPL types tests passed.\n");
    return 0;
}
