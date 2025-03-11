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

#include "hola/hpl_dict.h"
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

static void test_dict_init_free(void) {
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(d.count == 0);
    hpl_dict_free(&d);
    hpl_dict_free(NULL);
}

static void test_dict_build_basic(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    ASSERT_TRUE(d.count == 1);
    ASSERT_STR_EQ(d.entries[0].full, "search_code");
    ASSERT_TRUE(d.entries[0].frequency == 3);
    hpl_dict_free(&d);
}

static void test_dict_build_below_threshold(void) {
    const char *texts[2] = {"alpha_word here", "alpha_word there"};
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 2) == 0);
    ASSERT_TRUE(d.count == 0);
    hpl_dict_free(&d);
}

static void test_dict_build_too_short(void) {
    const char *texts[5] = {"abc", "abc", "abc", "abc", "abc"};
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 5) == 0);
    ASSERT_TRUE(d.count == 0);
    hpl_dict_free(&d);
}

static void test_dict_build_max_entries(void) {
    static char texts[3][1200];
    const char *tp[3];
    hpl_dict_t d;
    hpl_dict_init(&d);
    for (int i = 0; i < 3; i++) {
        size_t off = 0;
        for (int j = 0; j < 100; j++) {
            off += (size_t)snprintf(texts[i] + off, sizeof(texts[i]) - off,
                                    " tok%03d", j);
        }
        tp[i] = texts[i];
    }
    ASSERT_TRUE(hpl_dict_build(&d, tp, 3) == 0);
    ASSERT_TRUE(d.count == HPL_DICT_MAX_ENTRIES);
    hpl_dict_free(&d);
}

static void test_dict_emit_format(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    char *s;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    s = hpl_dict_emit(&d);
    ASSERT_TRUE(s != NULL);
    ASSERT_STR_EQ(s, "AA = search_code\n");
    free(s);
    hpl_dict_free(&d);
}

static void test_dict_emit_sorted_by_savings(void) {
    const char *texts[1] = {
        "alpha_token one alpha_token two alpha_token three"
        " gamma_x a gamma_x b gamma_x c"
    };
    hpl_dict_t d;
    char *s;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 1) == 0);
    ASSERT_TRUE(d.count == 2);
    s = hpl_dict_emit(&d);
    ASSERT_TRUE(s != NULL);
    ASSERT_STR_EQ(s, "AA = alpha_token\nAB = gamma_x\n");
    free(s);
    hpl_dict_free(&d);
}

static void test_dict_apply_replaces(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    char *r;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    r = hpl_dict_apply(&d, "please search_code now");
    ASSERT_TRUE(r != NULL);
    ASSERT_STR_EQ(r, "please $AA now");
    free(r);
    hpl_dict_free(&d);
}

static void test_dict_apply_no_match(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    char *r;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    r = hpl_dict_apply(&d, "nothing relevant here");
    ASSERT_TRUE(r != NULL);
    ASSERT_STR_EQ(r, "nothing relevant here");
    free(r);
    hpl_dict_free(&d);
}

static void test_dict_resolve_roundtrip(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    char *a, *r;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    a = hpl_dict_apply(&d, "please search_code now");
    ASSERT_TRUE(a != NULL);
    r = hpl_dict_resolve(&d, a);
    ASSERT_TRUE(r != NULL);
    ASSERT_STR_EQ(r, "please search_code now");
    free(a);
    free(r);
    hpl_dict_free(&d);
}

static void test_dict_lookup_found(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    const hpl_dict_entry_t *e;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    e = hpl_dict_lookup(&d, "AA");
    ASSERT_TRUE(e != NULL);
    ASSERT_STR_EQ(e->full, "search_code");
    ASSERT_TRUE(e->frequency == 3);
    hpl_dict_free(&d);
}

static void test_dict_lookup_not_found(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    ASSERT_TRUE(hpl_dict_lookup(&d, "ZZ") == NULL);
    ASSERT_TRUE(hpl_dict_lookup(&d, "") == NULL);
    ASSERT_TRUE(hpl_dict_lookup(&d, NULL) == NULL);
    ASSERT_TRUE(hpl_dict_lookup(NULL, "AA") == NULL);
    hpl_dict_free(&d);
}

static void test_dict_apply_preserves_short(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    char *r;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    r = hpl_dict_apply(&d, "search for it");
    ASSERT_TRUE(r != NULL);
    ASSERT_STR_EQ(r, "search for it");
    free(r);
    hpl_dict_free(&d);
}

static void test_dict_build_empty_texts(void) {
    const char *empty[1] = {""};
    const char *nulls[2] = {NULL, NULL};
    hpl_dict_t d;
    char *s;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, NULL, 0) == 0);
    ASSERT_TRUE(d.count == 0);
    ASSERT_TRUE(hpl_dict_build(&d, empty, 1) == 0);
    ASSERT_TRUE(d.count == 0);
    ASSERT_TRUE(hpl_dict_build(&d, nulls, 2) == 0);
    ASSERT_TRUE(d.count == 0);
    s = hpl_dict_emit(&d);
    ASSERT_TRUE(s != NULL);
    ASSERT_STR_EQ(s, "");
    free(s);
    hpl_dict_free(&d);
}

static void test_dict_assigns_2char_first(void) {
    const char *texts[3] = {
        "call search_code ok",
        "run search_code now",
        "use search_code here"
    };
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(&d, texts, 3) == 0);
    ASSERT_TRUE(d.count >= 1);
    ASSERT_TRUE(strlen(d.entries[0].abbrev) == 2);
    ASSERT_STR_EQ(d.entries[0].abbrev, "AA");
    hpl_dict_free(&d);
}

static void test_dict_null_safety(void) {
    hpl_dict_t d;
    hpl_dict_init(&d);
    ASSERT_TRUE(hpl_dict_build(NULL, NULL, 0) == -1);
    ASSERT_TRUE(hpl_dict_emit(NULL) == NULL);
    ASSERT_TRUE(hpl_dict_apply(NULL, "x") == NULL);
    ASSERT_TRUE(hpl_dict_apply(&d, NULL) == NULL);
    ASSERT_TRUE(hpl_dict_resolve(NULL, "x") == NULL);
    ASSERT_TRUE(hpl_dict_resolve(&d, NULL) == NULL);
    {
        char *r = hpl_dict_resolve(&d, "$ZZ");
        ASSERT_TRUE(r != NULL);
        free(r);
    }
    hpl_dict_free(&d);
}

int main(void) {
    test_dict_init_free();
    test_dict_build_basic();
    test_dict_build_below_threshold();
    test_dict_build_too_short();
    test_dict_build_max_entries();
    test_dict_emit_format();
    test_dict_emit_sorted_by_savings();
    test_dict_apply_replaces();
    test_dict_apply_no_match();
    test_dict_resolve_roundtrip();
    test_dict_lookup_found();
    test_dict_lookup_not_found();
    test_dict_apply_preserves_short();
    test_dict_build_empty_texts();
    test_dict_assigns_2char_first();
    test_dict_null_safety();
    printf("test_hpl_dict: %d checks, %d failures\n", test_count, fail_count);
    return fail_count ? 1 : 0;
}
