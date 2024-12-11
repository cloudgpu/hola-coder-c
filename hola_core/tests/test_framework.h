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

#ifndef HOLA_TEST_FRAMEWORK_H
#define HOLA_TEST_FRAMEWORK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int __test_run = 0;
static int __test_fail = 0;
static const char *__current_test = NULL;

#define TEST(name) \
    static void test_##name(void)

#define ASSERT_TRUE(cond) do { \
    __test_run++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        __test_fail++; \
    } \
} while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))

#define ASSERT_EQ(a, b) do { \
    __test_run++; \
    if ((a) != (b)) { \
        fprintf(stderr, "FAIL: %s:%d: %s == %s  (got %ld wanted %ld)\n", \
                __FILE__, __LINE__, #a, #b, (long)(a), (long)(b)); \
        __test_fail++; \
    } \
} while (0)

#define ASSERT_STREQ(a, b) do { \
    __test_run++; \
    if (! (a) || ! (b) || strcmp((a), (b)) != 0) { \
        fprintf(stderr, "FAIL: %s:%d: %s == %s  (\"%s\" vs \"%s\")\n", \
                __FILE__, __LINE__, #a, #b, (a)?(a):"(null)", (b)?(b):"(null)"); \
        __test_fail++; \
    } \
} while (0)

#define ASSERT_NOT_NULL(p) ASSERT_TRUE((p) != NULL)

#define ASSERT_NULL(p) ASSERT_TRUE((p) == NULL)

#define RUN_TEST(name) do { \
    __current_test = #name; \
    printf("  test %s\n", #name); \
    test_##name(); \
} while (0)

static inline int REPORT(void) {
    printf("%d checks, %d failures\n", __test_run, __test_fail);
    return __test_fail ? 1 : 0;
}

#endif
