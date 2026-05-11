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

#include "hola/hpl_frame.h"
#include "hola/hpl_compiler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int test_count = 0, fail_count = 0;
#define ASSERT_TRUE(c) do { test_count++; if (!(c)) { \
    fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #c); fail_count++; } } while (0)

static void test_empty_frame_is_tiny(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    char *s = hola_hpl_frame_render(f, NULL, NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(s && strncmp(s, "§state", 7) == 0);
    ASSERT_TRUE(strstr(s, "did:") == NULL);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_outcome_extraction(void) {
    char o[100];
    hola_hpl_frame_outcome("$ which firefox\n[risk: SAFE]\n[job_id: j1, state: completed, pid: 1, exit: 0, runtime: 9ms]\n/usr/bin/firefox\n\n[tool_result: run_command]", o, sizeof(o));
    ASSERT_TRUE(strcmp(o, "/usr/bin/firefox") == 0);
    hola_hpl_frame_outcome("$ make\n[risk: SAFE]\n[job_id: j2, state: completed, pid: 1, exit: 2, runtime: 9ms]\nmake: *** No rule to make target 'x'.  Stop.", o, sizeof(o));
    ASSERT_TRUE(strncmp(o, "exit 2: make: ***", 17) == 0);
    hola_hpl_frame_outcome("Successfully updated ./src/a.c Snapshot: snap-1 Diff: ---\n+++ b\n@@ x", o, sizeof(o));
    ASSERT_TRUE(strncmp(o, "Successfully updated ./src/a.c", 30) == 0);
    char big[600];
    memset(big, 'z', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
    hola_hpl_frame_outcome(big, o, sizeof(o));
    ASSERT_TRUE(strlen(o) <= HOLA_HPL_FRAME_OUTCOME_MAX + 3);
    hola_hpl_frame_outcome(NULL, o, sizeof(o));
    ASSERT_TRUE(o[0] == '\0');
}

static void test_trail_goal_now_and_changed(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    hola_hpl_frame_record(f, "read_file", "{\"path\":\"src/a.c\"}", true, "int main(void)", false, false);
    hola_hpl_frame_record(f, "search_replace", "{\"path\":\"src/a.c\"}", true, "Successfully updated ./src/a.c", true, false);
    hola_hpl_frame_record(f, "run_command", "{\"command\":\"make\\ntest\"}", false, "exit 2: no rule", false, false);
    const char *plan_tools[] = { "create_plan", "next_task", NULL };
    const char *hist_tools[] = { "context_search", NULL };
    char *s = hola_hpl_frame_render(f, "fix the parser", "now run it", NULL, plan_tools, hist_tools, 0);
    ASSERT_TRUE(strstr(s, "goal: fix the parser"));
    ASSERT_TRUE(strstr(s, "now: now run it"));
    ASSERT_TRUE(strstr(s, "changed: src/a.c"));
    ASSERT_TRUE(strstr(s, " 1 read_file src/a.c ok: int main(void)"));
    ASSERT_TRUE(strstr(s, " 3 run_command make test ERR: exit 2: no rule"));
    ASSERT_TRUE(strstr(s, "plan=create_plan,next_task"));
    ASSERT_TRUE(strstr(s, "history=context_search"));
    free(s);
    s = hola_hpl_frame_render(f, "same", "same", NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "now:") == NULL);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_changed_survives_trail_rollover(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    hola_hpl_frame_record(f, "write_file", "{\"path\":\"site/index.html\"}", true, "ok", true, false);
    for (int i = 0; i < 100; i++)
        hola_hpl_frame_record(f, i % 2 ? "grep" : "list_dir", "{\"pattern\":\"x\"}", true, "hit", false, false);
    char *s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "changed: site/index.html"));
    ASSERT_TRUE(strstr(s, " 1 write_file") == NULL);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_loop_warning(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    for (int i = 0; i < 5; i++)
        hola_hpl_frame_record(f, "run_command", "{\"command\":\"which firefox\"}", true, "/usr/bin/firefox", false, true);
    char *s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);
    hola_hpl_frame_record(f, "run_command", "{\"command\":\"which chrome\"}", true, "", false, true);
    s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn: last 6 shell calls are all run_command with no edits"));
    free(s);
    hola_hpl_frame_record(f, "write_file", "{\"path\":\"a\"}", true, "ok", true, false);
    s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_reading_many_files_is_not_a_loop(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    for (int i = 1; i <= 14; i++) {
        char args[64];
        snprintf(args, sizeof(args), "{\"path\":\"src/mod%d.c\"}", i);
        hola_hpl_frame_record(f, "read_file", args, true, "int x;", false, false);
    }
    char *s = hola_hpl_frame_render(f, "audit", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_size_is_bounded_regardless_of_task_length(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();
    unsigned at50 = 0;
    for (int i = 1; i <= 2000; i++) {
        char args[96];
        snprintf(args, sizeof(args), "{\"path\":\"src/some/long/dir/file_%d.c\"}", i);
        hola_hpl_frame_record(f, "read_file", args, true,
            "a fairly long first line of output that will be cut to the outcome limit of eighty chars", false, false);
        if (i == 50) {
            char *s = hola_hpl_frame_render(f, "task", NULL, NULL, NULL, NULL, 0);
            at50 = hola_hpl_estimate_tokens(s);
            free(s);
        }
    }
    char *s = hola_hpl_frame_render(f, "task", NULL, NULL, NULL, NULL, 0);
    unsigned at2000 = hola_hpl_estimate_tokens(s);
    ASSERT_TRUE(at2000 <= HOLA_HPL_FRAME_DEFAULT_TOKENS);
    ASSERT_TRUE(at2000 <= at50 + 30);
    ASSERT_TRUE(strstr(s, " 2000 read_file"));
    ASSERT_TRUE(strstr(s, " 1 read_file") == NULL);
    ASSERT_TRUE(strstr(s, "earlier steps archived"));
    free(s);
    s = hola_hpl_frame_render(f, "task", NULL, NULL, NULL, NULL, 120);
    ASSERT_TRUE(hola_hpl_estimate_tokens(s) <= 120);
    free(s);
    hola_hpl_frame_free(f);
}

static void test_plan_position(void) {
    hola_task_plan_t *p = hola_task_plan_create("g");
    hola_task_plan_add_task(p, "one", "d", 0, NULL);
    hola_task_plan_add_task(p, "two", "d", 0, NULL);
    p->tasks[0].status = HOLA_TASK_DONE;
    char *s = hola_hpl_frame_render(NULL, "g", NULL, p, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "plan: 1/2 done, next: two"));
    free(s);
    hola_task_plan_free(p);
}

static void test_repeated_read_warning(void) {
    hola_hpl_frame_t *f = hola_hpl_frame_new();

    hola_hpl_frame_record(f, "read_file", "{\"path\":\"a.c\",\"offset\":1}", true, "int x;", false, false);
    hola_hpl_frame_record(f, "read_file", "{ \"offset\": 1, \"path\": \"a.c\" }", true, "int x;", false, false);
    hola_hpl_frame_record(f, "read_file", "{\"path\":\"a.c\",\"offset\":1}", true, "int x;", false, false);
    char *s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);
    hola_hpl_frame_record(f, "read_file", "{\"path\":\"a.c\",\"offset\":1}", true, "int x;", false, false);
    s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn: last 4 read_file calls repeat the same arguments"));
    free(s);

    hola_hpl_frame_record(f, "read_file", "{\"path\":\"b.c\"}", true, "int y;", false, false);
    s = hola_hpl_frame_render(f, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);

    hola_hpl_frame_t *g = hola_hpl_frame_new();
    for (int i = 0; i < 3; i++)
        hola_hpl_frame_record(g, "search", "{\"query\":\"x\"}", true, "hit", false, false);
    hola_hpl_frame_record(g, "write_file", "{\"path\":\"a\"}", true, "ok", true, false);
    for (int i = 0; i < 3; i++)
        hola_hpl_frame_record(g, "search", "{\"query\":\"x\"}", true, "hit", false, false);
    s = hola_hpl_frame_render(g, "g", NULL, NULL, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "warn:") == NULL);
    free(s);
    hola_hpl_frame_free(g);
    hola_hpl_frame_free(f);
}

static void test_plan_all_done_line(void) {
    hola_task_plan_t *p = hola_task_plan_create("g");
    hola_task_plan_add_task(p, "one", "d", 0, NULL);
    hola_task_plan_add_task(p, "two", "d", 0, NULL);
    p->tasks[0].status = HOLA_TASK_DONE;
    char *s = hola_hpl_frame_render(NULL, "g", NULL, p, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "all tasks done") == NULL);
    free(s);
    p->tasks[1].status = HOLA_TASK_DONE;
    s = hola_hpl_frame_render(NULL, "g", NULL, p, NULL, NULL, 0);
    ASSERT_TRUE(strstr(s, "plan: 2/2 done"));
    ASSERT_TRUE(strstr(s, "plan: all tasks done - reply with the result and stop"));
    ASSERT_TRUE(strlen(s) < 400);
    free(s);
    hola_task_plan_free(p);
}

int main(void) {
    test_empty_frame_is_tiny();
    test_outcome_extraction();
    test_trail_goal_now_and_changed();
    test_changed_survives_trail_rollover();
    test_loop_warning();
    test_reading_many_files_is_not_a_loop();
    test_size_is_bounded_regardless_of_task_length();
    test_plan_position();
    test_repeated_read_warning();
    test_plan_all_done_line();
    printf("hpl_frame: %d assertions, %d failures\n", test_count, fail_count);
    return fail_count ? 1 : 0;
}
