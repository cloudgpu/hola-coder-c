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
#include "hola/context_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

TEST(context_store_persists_searches_and_gets) {
    char root[] = "/tmp/hola-context-store-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    hola_context_store_t *store = hola_context_store_open(root);
    ASSERT_NOT_NULL(store);
    char *a = hola_context_store_add(store, "decision", "agent.c", "scope-a",
        "Keep provider wire format stable because llama.cpp depends on it.");
    char *b = hola_context_store_add(store, "test", "make test", "scope-a",
        "test_tool_budget failed because the full schema catalog was still visible.");
    char *c = hola_context_store_add(store, "other", "old task", "scope-b",
        "unrelated banana context from a different task");
    ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b); ASSERT_NOT_NULL(c);

    char *search = hola_context_store_search(store, "provider wire format", "scope-a", 5, 256);
    ASSERT_NOT_NULL(search);
    ASSERT_TRUE(strstr(search, a) != NULL);
    ASSERT_TRUE(strstr(search, "banana") == NULL);
    free(search);

    char *get = hola_context_store_get(store, b, 4096);
    ASSERT_NOT_NULL(get);
    ASSERT_TRUE(strstr(get, "full schema catalog") != NULL);
    free(get);
    hola_context_store_close(store);

    store = hola_context_store_open(root);
    ASSERT_NOT_NULL(store);
    search = hola_context_store_search(store, "tool budget schema", "scope-a", 5, 256);
    ASSERT_NOT_NULL(search);
    ASSERT_TRUE(strstr(search, b) != NULL);
    free(search);
    hola_context_store_close(store);

    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    free(a); free(b); free(c);
}

TEST(context_search_prefers_tool_output_over_assistant_reasoning) {
    char root[] = "/tmp/hola-context-store-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_context_store_t *store = hola_context_store_open(root);
    ASSERT_NOT_NULL(store);

    char *r = hola_context_store_add(store, "assistant", "assistant", "s",
        "role=assistant\n\n[reasoning]\nThe linker failed with ld returned 1 exit status while linking liblaya.so, "
        "so the linker error needs investigating further.");

    char *t = hola_context_store_add(store, "tool_result", "run_command", "s",
        "/usr/bin/ld: undefined reference to laya_forward\ncollect2: error: ld returned 1 exit status");

    char *v = hola_context_store_add(store, "assistant", "assistant", "s",
        "role=assistant\nDecided to pin CUDA architectures to sm_89 for the build.\n\n[reasoning]\nthinking privately");
    ASSERT_NOT_NULL(r); ASSERT_NOT_NULL(t); ASSERT_NOT_NULL(v);

    char *res = hola_context_store_search(store, "linker error ld returned 1 exit status liblaya.so", "s", 5, 256);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(strstr(res, t) != NULL);
    ASSERT_TRUE(strstr(res, r) == NULL);
    free(res);

    res = hola_context_store_search(store, "pin CUDA architectures sm_89", "s", 5, 256);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(strstr(res, v) != NULL);
    free(res);

    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    hola_context_store_close(store);
    free(r); free(t); free(v);
}

TEST(context_search_excerpt_shows_match_inside_long_record) {
    char root[] = "/tmp/hola-context-store-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_context_store_t *store = hola_context_store_open(root);
    ASSERT_NOT_NULL(store);
    char body[2401];
    memset(body, 'a', sizeof(body) - 1);
    body[sizeof(body) - 1] = '\0';
    memcpy(body + 1100, "bezier curve requested", 22);
    char *id = hola_context_store_add(store, "tool_result", "read_file", "s", body);
    ASSERT_NOT_NULL(id);
    char *json = hola_context_store_search(store, "bezier", "s", 1, 256);
    ASSERT_NOT_NULL(json);
    ASSERT_TRUE(strstr(json, "bezier curve requested") != NULL);
    free(json);
    free(id);
    hola_context_store_close(store);
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
}

int main(void) { RUN_TEST(context_store_persists_searches_and_gets); RUN_TEST(context_search_prefers_tool_output_over_assistant_reasoning); RUN_TEST(context_search_excerpt_shows_match_inside_long_record); return REPORT(); }
