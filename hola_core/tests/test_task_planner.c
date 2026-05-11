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
#include "hola/hola_dir.h"
#include "hola/task_planner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static char tmpdir[256];
static char orig_cwd[256];

static int setup(void) {
    if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) return -1;
    strcpy(tmpdir, "/tmp/hola-test-planner-XXXXXX");
    if (!mkdtemp(tmpdir)) return -1;
    if (chdir(tmpdir) != 0) return -1;
    mkdir(".git", 0755);
    hola_dir_ensure(tmpdir);
    return 0;
}

static void teardown(void) {
    if (chdir(orig_cwd) != 0)
        fprintf(stderr, "warning: failed to restore cwd during task planner teardown\n");
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
    int rc = system(cmd);
    if (rc == -1)
        fprintf(stderr, "warning: failed to remove task planner test directory\n");
}

TEST(create_and_add) {
    hola_task_plan_t *plan = hola_task_plan_create("implement feature X");
    ASSERT_NOT_NULL(plan);
    ASSERT_NOT_NULL(plan->id);
    ASSERT_STREQ(plan->goal, "implement feature X");
    const char *t1 = hola_task_plan_add_task(plan, "Explore code", "Find relevant files", 1, NULL);
    ASSERT_NOT_NULL(t1);
    ASSERT_EQ(plan->task_count, 1);
    hola_task_plan_free(plan);
}

TEST(save_and_load) {
    hola_task_plan_t *plan = hola_task_plan_create("test persistence");
    hola_task_plan_add_task(plan, "Task A", "desc A", 0, NULL);
    hola_task_plan_add_task(plan, "Task B", "desc B", 0, NULL);
    ASSERT_EQ(hola_task_plan_save(tmpdir, plan), 0);

    hola_task_plan_t *loaded = hola_task_plan_load(tmpdir, plan->id);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STREQ(loaded->goal, "test persistence");
    ASSERT_EQ(loaded->task_count, 2);
    ASSERT_STREQ(loaded->tasks[1].title, "Task B");
    hola_task_plan_free(loaded);
    hola_task_plan_free(plan);
}

TEST(mark_done_and_next) {
    hola_task_plan_t *plan = hola_task_plan_create("workflow");
    const char *t1 = hola_task_plan_add_task(plan, "First", "do first", 0, NULL);
    hola_task_plan_add_task(plan, "Second", "do second", 0, NULL);
    hola_task_plan_save(tmpdir, plan);

    ASSERT_EQ(hola_task_plan_mark_status(tmpdir, plan->id, t1, HOLA_TASK_DONE), 0);
    hola_task_plan_t *loaded = hola_task_plan_load(tmpdir, plan->id);
    ASSERT_NOT_NULL(loaded);
    hola_task_t *next = hola_task_plan_next_pending(loaded);
    ASSERT_NOT_NULL(next);
    ASSERT_STREQ(next->title, "Second");
    ASSERT_TRUE(next->status == HOLA_TASK_ACTIVE);
    hola_task_plan_free(loaded);
    hola_task_plan_free(plan);
}

TEST(load_current_returns_latest) {
    hola_task_plan_t *p1 = hola_task_plan_create("older");
    hola_task_plan_add_task(p1, "x", "x", 0, NULL);
    hola_task_plan_save(tmpdir, p1);
    sleep(1);
    hola_task_plan_t *p2 = hola_task_plan_create("newer");
    hola_task_plan_add_task(p2, "y", "y", 0, NULL);
    hola_task_plan_save(tmpdir, p2);

    hola_task_plan_t *cur = hola_task_plan_load_current(tmpdir, NULL);
    ASSERT_NOT_NULL(cur);
    ASSERT_STREQ(cur->goal, "newer");
    hola_task_plan_free(cur);
    hola_task_plan_free(p1);
    hola_task_plan_free(p2);
}

TEST(to_markdown) {
    hola_task_plan_t *plan = hola_task_plan_create("md test");
    hola_task_plan_add_task(plan, "One", "step one", 0, NULL);
    hola_task_plan_add_task(plan, "Two", "step two", 0, NULL);
    char *md = hola_task_plan_to_markdown(plan);
    ASSERT_NOT_NULL(md);
    ASSERT_TRUE(strstr(md, "# Plan: md test") != NULL);
    ASSERT_TRUE(strstr(md, "One") != NULL);
    ASSERT_TRUE(strstr(md, "Two") != NULL);
    free(md);
    hola_task_plan_free(plan);
}

TEST(simple_planner) {
    hola_task_plan_t *plan = hola_task_planner_plan_simple("fix bug");
    ASSERT_NOT_NULL(plan);
    ASSERT_EQ(plan->task_count, 1);
    ASSERT_TRUE(strstr(plan->tasks[0].title, "Complete task") != NULL);
    hola_task_plan_free(plan);
}

static void project_dir(const char *name, char *out, size_t cap) {
    snprintf(out, cap, "%s/%s", tmpdir, name);
    mkdir(out, 0755);
}

static hola_task_plan_t *save_bound_plan(const char *root, const char *goal,
                                         const char *session) {
    hola_task_plan_t *p = hola_task_plan_create(goal);
    hola_task_plan_add_task(p, "step", "d", 0, NULL);
    hola_task_plan_set_session(p, session);
    hola_task_plan_save(root, p);
    return p;
}

TEST(session_plans_are_isolated) {
    char root[320];
    project_dir("iso", root, sizeof(root));
    hola_task_plan_t *a = save_bound_plan(root, "chat A plan", "sess-a");
    sleep(1);
    hola_task_plan_t *b = save_bound_plan(root, "chat B plan", "sess-b");

    hola_task_plan_t *cur = hola_task_plan_load_current(root, "sess-a");
    ASSERT_NOT_NULL(cur);
    ASSERT_STREQ(cur->goal, "chat A plan");
    ASSERT_STREQ(cur->session, "sess-a");
    hola_task_plan_free(cur);

    cur = hola_task_plan_load_current(root, "sess-b");
    ASSERT_NOT_NULL(cur);
    ASSERT_STREQ(cur->goal, "chat B plan");
    hola_task_plan_free(cur);

    hola_task_plan_free(a);
    hola_task_plan_free(b);
}

TEST(new_session_sees_no_other_chats_plan) {
    char root[320];
    project_dir("newsess", root, sizeof(root));
    hola_task_plan_t *a = save_bound_plan(root, "older chat", "sess-old");
    ASSERT_TRUE(hola_task_plan_load_current(root, "sess-new") == NULL);
    hola_task_plan_free(a);
}

TEST(legacy_unbound_plan_is_not_adopted) {
    char root[320];
    project_dir("legacy", root, sizeof(root));
    hola_task_plan_t *legacy = save_bound_plan(root, "old unbound plan", NULL);
    ASSERT_TRUE(hola_task_plan_load_current(root, "sess-x") == NULL);

    ASSERT_TRUE(hola_task_plan_load_current(root, "") != NULL);
    hola_task_plan_free(legacy);
}

TEST(null_session_keeps_legacy_behaviour) {
    char root[320];
    project_dir("nullsess", root, sizeof(root));
    hola_task_plan_t *a = save_bound_plan(root, "bound", "sess-a");
    sleep(1);
    hola_task_plan_t *u = save_bound_plan(root, "unbound newest", NULL);

    hola_task_plan_t *cur = hola_task_plan_load_current(root, NULL);
    ASSERT_NOT_NULL(cur);
    ASSERT_STREQ(cur->goal, "unbound newest");
    hola_task_plan_free(cur);

    cur = hola_task_plan_load_current(root, "");
    ASSERT_NOT_NULL(cur);
    ASSERT_STREQ(cur->goal, "unbound newest");
    hola_task_plan_free(cur);

    hola_task_plan_free(a);
    hola_task_plan_free(u);
}

TEST(session_binding_round_trips_through_disk) {
    char root[320];
    project_dir("roundtrip", root, sizeof(root));
    hola_task_plan_t *p = save_bound_plan(root, "rt", "sess-rt");
    hola_task_plan_t *loaded = hola_task_plan_load(root, p->id);
    ASSERT_NOT_NULL(loaded);
    ASSERT_STREQ(loaded->session, "sess-rt");
    hola_task_plan_free(loaded);

    hola_task_plan_set_session(p, NULL);
    ASSERT_TRUE(p->session == NULL);
    hola_task_plan_free(p);
}

TEST(reset_active_returns_interrupted_tasks_to_pending) {
    hola_task_plan_t *plan = hola_task_plan_create("interrupted run");
    hola_task_plan_add_task(plan, "Step A", NULL, 0, NULL);
    hola_task_plan_add_task(plan, "Step B", NULL, 0, NULL);
    hola_task_plan_add_task(plan, "Step C", NULL, 0, NULL);
    ASSERT_EQ(hola_task_plan_save(tmpdir, plan), 0);

    hola_task_t *active = hola_task_plan_next_pending(plan);
    ASSERT_NOT_NULL(active);
    ASSERT_EQ(hola_task_plan_save(tmpdir, plan), 0);
    char *id = strdup(plan->id);
    hola_task_plan_free(plan);

    ASSERT_EQ(hola_task_plan_reset_active(tmpdir, id), 1);
    hola_task_plan_t *loaded = hola_task_plan_load(tmpdir, id);
    ASSERT_NOT_NULL(loaded);
    for (size_t i = 0; i < loaded->task_count; i++)
        ASSERT_EQ(loaded->tasks[i].status, HOLA_TASK_PENDING);
    hola_task_plan_free(loaded);

    ASSERT_EQ(hola_task_plan_reset_active(tmpdir, id), 0);
    ASSERT_EQ(hola_task_plan_reset_active(tmpdir, "no-such-plan"), -1);
    free(id);
}

TEST(done_tasks_are_kept_by_reset_active) {
    hola_task_plan_t *plan = hola_task_plan_create("mixed");
    hola_task_plan_add_task(plan, "Done already", NULL, 0, NULL);
    hola_task_plan_add_task(plan, "In flight", NULL, 0, NULL);
    ASSERT_EQ(hola_task_plan_save(tmpdir, plan), 0);
    ASSERT_EQ(hola_task_plan_mark_status(tmpdir, plan->id, plan->tasks[0].id,
                                         HOLA_TASK_DONE), 0);
    ASSERT_EQ(hola_task_plan_mark_status(tmpdir, plan->id, plan->tasks[1].id,
                                         HOLA_TASK_ACTIVE), 0);
    char *id = strdup(plan->id);
    hola_task_plan_free(plan);

    ASSERT_EQ(hola_task_plan_reset_active(tmpdir, id), 1);
    hola_task_plan_t *loaded = hola_task_plan_load(tmpdir, id);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(loaded->tasks[0].status, HOLA_TASK_DONE);
    ASSERT_EQ(loaded->tasks[1].status, HOLA_TASK_PENDING);
    hola_task_plan_free(loaded);
    free(id);
}

int main(void) {
    if (setup() != 0) { fprintf(stderr, "setup failed\n"); return 1; }
    RUN_TEST(create_and_add);
    RUN_TEST(reset_active_returns_interrupted_tasks_to_pending);
    RUN_TEST(done_tasks_are_kept_by_reset_active);
    RUN_TEST(save_and_load);
    RUN_TEST(mark_done_and_next);
    RUN_TEST(load_current_returns_latest);
    RUN_TEST(to_markdown);
    RUN_TEST(simple_planner);
    RUN_TEST(session_plans_are_isolated);
    RUN_TEST(new_session_sees_no_other_chats_plan);
    RUN_TEST(legacy_unbound_plan_is_not_adopted);
    RUN_TEST(null_session_keeps_legacy_behaviour);
    RUN_TEST(session_binding_round_trips_through_disk);
    teardown();
    return REPORT();
}
