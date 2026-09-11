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
#include "hola/convergence.h"
#include "hola/str.h"
#include "hola/agent_config.h"
#include "hola/env.h"
#include "hola/tool_registry.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

TEST(policy_defaults_are_light) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    ASSERT_EQ(p.mode, HOLA_CONVERGENCE_LIGHT);
    ASSERT_EQ(p.max_visible_tools, 0);
    ASSERT_EQ(p.max_discovery_turns, 0);
    ASSERT_EQ(p.max_consecutive_readonly_turns, 8);
    ASSERT_EQ(p.max_convergence_nudges, 3);
    ASSERT_EQ(p.max_schema_repair_attempts, 0);
    ASSERT_EQ(p.max_unrelated_paths, 0);
    ASSERT_FALSE(p.phase_enforcement);
    ASSERT_FALSE(p.dynamic_tool_filtering);
    ASSERT_FALSE(p.stable_tool_selection);
    ASSERT_FALSE(p.auto_schema_repair);
    ASSERT_TRUE(p.project_grounding);
    ASSERT_FALSE(p.include_project_manifest);
    ASSERT_FALSE(p.restrict_unrelated_paths);
    ASSERT_TRUE(p.prefer_task_effect_tools);
    ASSERT_TRUE(p.allow_all_tools_when_relevant);
}

TEST(policy_from_json_parses_all_fields) {
    cJSON *j = cJSON_Parse(
        "{"
        "\"mode\":\"strict\","
        "\"max_visible_tools\":12,"
        "\"max_discovery_turns\":3,"
        "\"max_consecutive_readonly_turns\":4,"
        "\"max_convergence_nudges\":2,"
        "\"max_schema_repair_attempts\":2,"
        "\"max_unrelated_paths\":3,"
        "\"phase_enforcement\":true,"
        "\"dynamic_tool_filtering\":true,"
        "\"stable_tool_selection\":true,"
        "\"auto_schema_repair\":true,"
        "\"project_grounding\":false,"
        "\"include_project_manifest\":true,"
        "\"restrict_unrelated_paths\":true,"
        "\"prefer_task_effect_tools\":false,"
        "\"allow_all_tools_when_relevant\":false"
        "}");
    ASSERT_NOT_NULL(j);
    hola_convergence_policy_t p;
    ASSERT_TRUE(hola_convergence_policy_from_json(j, &p));
    ASSERT_EQ(p.mode, HOLA_CONVERGENCE_STRICT);
    ASSERT_EQ(p.max_visible_tools, 12);
    ASSERT_EQ(p.max_discovery_turns, 3);
    ASSERT_EQ(p.max_consecutive_readonly_turns, 4);
    ASSERT_EQ(p.max_convergence_nudges, 2);
    ASSERT_EQ(p.max_schema_repair_attempts, 2);
    ASSERT_EQ(p.max_unrelated_paths, 3);
    ASSERT_TRUE(p.phase_enforcement);
    ASSERT_TRUE(p.dynamic_tool_filtering);
    ASSERT_TRUE(p.stable_tool_selection);
    ASSERT_TRUE(p.auto_schema_repair);
    ASSERT_FALSE(p.project_grounding);
    ASSERT_TRUE(p.include_project_manifest);
    ASSERT_TRUE(p.restrict_unrelated_paths);
    ASSERT_FALSE(p.prefer_task_effect_tools);
    ASSERT_FALSE(p.allow_all_tools_when_relevant);
    cJSON_Delete(j);
}

TEST(phase_guessing) {
    hola_tool_effect_mask_t coding = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);
    ASSERT_EQ(hola_convergence_guess_initial_phase("add a function", coding),
              HOLA_AGENT_PHASE_ACT);
    ASSERT_EQ(hola_convergence_guess_initial_phase("what is 2+3?", coding),
              HOLA_AGENT_PHASE_DISCOVER);
    ASSERT_EQ(hola_convergence_guess_initial_phase("explain this file", 0),
              HOLA_AGENT_PHASE_FINAL);
}

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success("ok");
}

static hola_tool_registry_t *make_registry(void) {
    hola_tool_registry_t *reg = malloc(sizeof(*reg));
    hola_tool_registry_init(reg);
    return reg;
}

static void register_tool(hola_tool_registry_t *reg, const char *name,
                          const char *toolset, hola_tool_effect_t effect,
                          bool progress, bool completion) {
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[]}");
    hola_tool_schema_t schema = { .name = (char *)name,
                                  .description = (char *)name,
                                  .parameters = params };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(effect, HOLA_TOOL_RISK_LOW, progress, completion, false);
    hola_tool_registry_register(reg, name, toolset, &schema, &meta,
                                dummy_handler, NULL, false, "🔧", 0);
    cJSON_Delete(params);
}

TEST(reply_wording_is_never_nudged) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "check if freebsd-vm is running");
    ASSERT_NOT_NULL(run);

    hola_response_t resp = {0};
    resp.content = "I will compute this now.";
    resp.finish_reason = "stop";
    ASSERT_NULL(hola_convergence_after_response(run, &resp));

    resp.content = "Done.";
    resp.reasoning = "I need to use write_file to update index.html.";
    ASSERT_NULL(hola_convergence_after_response(run, &resp));

    resp.content = "**Yes, it's running.** freebsd15.0 is up.";
    resp.reasoning = "Let me check the output. I should answer now.";
    ASSERT_NULL(hola_convergence_after_response(run, &resp));

    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(empty_response_gets_nudge) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "what is 2+3?");
    ASSERT_NOT_NULL(run);

    hola_response_t resp = {0};
    resp.content = "";
    resp.finish_reason = "stop";
    char *nudge = hola_convergence_after_response(run, &resp);
    ASSERT_NOT_NULL(nudge);
    ASSERT_TRUE(strstr(nudge, "empty") != NULL);
    free(nudge);

    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(tool_progress_and_completion_tracking) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "writer", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);

    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const hola_tool_entry_t *writer = hola_tool_registry_lookup(reg, "writer");

    hola_tool_result_t *r1 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, r1, NULL);
    ASSERT_FALSE(hola_convergence_run_made_progress(run));
    ASSERT_FALSE(hola_convergence_run_completed_action(run));
    ASSERT_FALSE(hola_convergence_run_project_changed(run));

    hola_tool_result_t *r2 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, writer, r2, NULL);
    ASSERT_TRUE(hola_convergence_run_made_progress(run));
    ASSERT_TRUE(hola_convergence_run_completed_action(run));
    ASSERT_TRUE(hola_convergence_run_project_changed(run));

    hola_tool_result_free(r1);
    hola_tool_result_free(r2);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static void register_tool_meta(hola_tool_registry_t *reg, const char *name,
                               const char *toolset, hola_tool_effect_t effect,
                               bool progress, bool completion,
                               bool requires_verification);

static void register_tool_meta(hola_tool_registry_t *reg, const char *name,
                               const char *toolset, hola_tool_effect_t effect,
                               bool progress, bool completion,
                               bool requires_verification) {
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t schema = { .name = (char *)name,
                                  .description = (char *)name,
                                  .parameters = params };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(effect, HOLA_TOOL_RISK_LOW, progress, completion,
                       requires_verification);
    hola_tool_registry_register(reg, name, toolset, &schema, &meta,
                                dummy_handler, NULL, false, "test", 0);
    cJSON_Delete(params);
}

TEST(runtime_verification_rejects_build_evidence) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "TypeError in ChartPanel");
    hola_convergence_require_runtime_verification(run);
    hola_tool_registry_t *reg = make_registry();
    register_tool_meta(reg, "run_command", "exec", HOLA_TOOL_EFFECT_SHELL_EXEC,
                       true, false, false);
    const hola_tool_entry_t *tool = hola_tool_registry_lookup(reg, "run_command");
    hola_tool_result_t *r = hola_tool_result_new_success("[state: completed, exit: 0]\nbuild succeeded");
    cJSON *args = cJSON_Parse("{\"command\":\"npm run build\"}");
    hola_convergence_after_tool(run, tool, r, args);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));
    ASSERT_FALSE(hola_convergence_run_runtime_verified(run));
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_VERIFY);
    cJSON_Delete(args);
    hola_tool_result_free(r);

    args = cJSON_Parse("{\"command\":\"npx playwright test chart.spec.ts\"}");
    r = hola_tool_result_new_success("[state: completed, exit: 1]\n1 failed");
    hola_convergence_after_tool(run, tool, r, args);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));
    ASSERT_FALSE(hola_convergence_run_runtime_verified(run));
    hola_tool_result_free(r);

    r = hola_tool_result_new_success("[state: completed, exit: 0]\n1 passed");
    hola_convergence_after_tool(run, tool, r, args);
    ASSERT_FALSE(hola_convergence_run_verification_required(run));
    ASSERT_TRUE(hola_convergence_run_runtime_verified(run));
    cJSON_Delete(args);
    hola_tool_result_free(r);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(verification_phase_closes_and_reopens) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool_meta(reg, "writer", "edit", HOLA_TOOL_EFFECT_PROJECT_WRITE,
                       true, true, true);
    register_tool_meta(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ,
                       false, false, false);
    register_tool_meta(reg, "verify", "exec", HOLA_TOOL_EFFECT_SHELL_EXEC,
                       true, false, false);
    register_tool_meta(reg, "job_status", "exec", HOLA_TOOL_EFFECT_READ,
                       true, false, false);

    const hola_tool_entry_t *writer = hola_tool_registry_lookup(reg, "writer");
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const hola_tool_entry_t *verify = hola_tool_registry_lookup(reg, "verify");
    const hola_tool_entry_t *monitor = hola_tool_registry_lookup(reg, "job_status");

    hola_tool_result_t *r = hola_tool_result_new_success("edited");
    hola_convergence_after_tool(run, writer, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_VERIFY);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success("contents");
    hola_convergence_after_tool(run, reader, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_VERIFY);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success(
        "[job_id: job-1, state: running, pid: 10, exit: -1]\n"
        "[STILL RUNNING: process alive]");
    hola_convergence_after_tool(run, verify, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_VERIFY);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success(
        "[job_id: job-1, state: completed, pid: 10, exit: 0]\nall tests passed");
    hola_convergence_after_tool(run, monitor, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_FINAL);
    ASSERT_FALSE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success("edited again");
    hola_convergence_after_tool(run, writer, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_VERIFY);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success(
        "[job_id: job-2, state: completed, pid: 11, exit: 2]\nFAILED");
    hola_convergence_after_tool(run, monitor, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_ACT);
    ASSERT_TRUE(hola_convergence_run_verification_required(run));

    r = hola_tool_result_new_success("make test: ok");
    hola_convergence_after_tool(run, verify, r, NULL);
    hola_tool_result_free(r);
    ASSERT_EQ(hola_convergence_phase(run), HOLA_AGENT_PHASE_FINAL);
    ASSERT_FALSE(hola_convergence_run_verification_required(run));

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(skill_write_does_not_complete_project_task) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "skill_save", "skills", HOLA_TOOL_EFFECT_SKILL_WRITE,
                  true, true);
    const hola_tool_entry_t *e = hola_tool_registry_lookup(reg, "skill_save");

    hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, e, r, NULL);
    ASSERT_TRUE(hola_convergence_run_made_progress(run));
    ASSERT_FALSE(hola_convergence_run_completed_action(run));
    ASSERT_FALSE(hola_convergence_run_project_changed(run));

    hola_tool_result_free(r);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(success_no_change_does_not_count_as_progress_or_completion) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_SUCCESS_NO_CHANGE,
                       HOLA_TOOL_RISK_LOW, false, false, false);
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t schema = { .name = "noop", .description = "noop", .parameters = params };
    hola_tool_registry_register(reg, "noop", "test", &schema, &meta,
                                dummy_handler, NULL, false, "🔧", 0);
    cJSON_Delete(params);

    const hola_tool_entry_t *e = hola_tool_registry_lookup(reg, "noop");
    hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, e, r, NULL);
    ASSERT_FALSE(hola_convergence_run_made_progress(run));
    ASSERT_FALSE(hola_convergence_run_completed_action(run));
    ASSERT_FALSE(hola_convergence_run_project_changed(run));

    hola_tool_result_free(r);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(unknown_effect_tool_does_not_mask_a_spin_loop) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 1;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "poll", "test", HOLA_TOOL_EFFECT_UNKNOWN, false, false);
    const hola_tool_entry_t *unknown = hola_tool_registry_lookup(reg, "poll");
    cJSON *args = cJSON_Parse("{\"symbol\":\"SOLUSDT\"}");

    for (int i = 0; i < 3; i++) {
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, unknown, r, args);
        hola_tool_result_free(r);
    }
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    ASSERT_TRUE(strstr(nudge, "repeating") != NULL || strstr(nudge, "read-only") != NULL);
    free(nudge);

    hola_tool_result_t *r_after = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, unknown, r_after, args);
    hola_tool_result_free(r_after);
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "new evidence") != NULL);

    cJSON_Delete(args);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(long_distinct_read_run_without_output_is_nudged_then_stopped) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.max_consecutive_readonly_turns = 4;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "write the report");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *rd = hola_tool_registry_lookup(reg, "read_file");
    const char *reason = NULL;
    char argbuf[64];

    for (int i = 0; i < 11; i++) {
        snprintf(argbuf, sizeof(argbuf), "{\"path\":\"/f%d\"}", i);
        cJSON *a = cJSON_Parse(argbuf);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, rd, r, a);
        hola_tool_result_free(r); cJSON_Delete(a);
    }

    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *n0 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(n0 == NULL || strstr(n0, "read-only calls without gaining new evidence") == NULL);
    free(n0);

    cJSON *a12 = cJSON_Parse("{\"path\":\"/f11\"}");
    hola_tool_result_t *r12 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, rd, r12, a12);
    hola_tool_result_free(r12); cJSON_Delete(a12);

    char *n1 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n1);
    ASSERT_TRUE(strstr(n1, "read-only calls without gaining new evidence") != NULL);
    free(n1);
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 6; i++) {
            snprintf(argbuf, sizeof(argbuf), "{\"path\":\"/g%d_%d\"}", round, i);
            cJSON *a = cJSON_Parse(argbuf);
            hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
            hola_convergence_after_tool(run, rd, r, a);
            hola_tool_result_free(r); cJSON_Delete(a);
        }
        if (round == 0) {
            char *n2 = hola_convergence_decide_nudge(run, NULL);
            ASSERT_NOT_NULL(n2);
            free(n2);
            ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
        }
    }
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "without producing output") != NULL);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static void feed(hola_convergence_run_t *run, hola_tool_registry_t *reg,
                 const char *tool, const char *path) {
    const hola_tool_entry_t *e = hola_tool_registry_lookup(reg, tool);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "path", path);
    hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, e, r, a);
    hola_tool_result_free(r);
    cJSON_Delete(a);
}

TEST(plan_bookkeeping_does_not_reset_the_no_output_budget) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_consecutive_readonly_turns = 4;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "explain the scheduler");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "next_task", "plan", HOLA_TOOL_EFFECT_PLAN_WRITE, false, false);
    char path[32];
    for (int i = 0; i < 8; i++) {
        snprintf(path, sizeof(path), "/p%d", i);
        feed(run, reg, "reader", path);
    }
    ASSERT_NULL(hola_convergence_decide_nudge(run, NULL));
    feed(run, reg, "next_task", "/plan");
    feed(run, reg, "next_task", "/plan");
    for (int i = 8; i < 12; i++) {
        snprintf(path, sizeof(path), "/p%d", i);
        feed(run, reg, "reader", path);
    }
    char *n = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n);
    ASSERT_TRUE(strstr(n, "read-only calls without gaining new evidence") != NULL);
    free(n);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(read_only_question_gets_a_finite_no_output_budget) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_consecutive_readonly_turns = 4;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg,
        "Read the file x.png with read_file. Do not run any other tools.");
    ASSERT_FALSE(hola_convergence_requires_completing_action(run));
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    char path[32];
    const char *reason = NULL;
    int n = 0;
    for (int i = 0; i < 12; i++, n++) {
        snprintf(path, sizeof(path), "/r%d", n);
        feed(run, reg, "read_file", path);
    }
    char *n1 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n1);
    ASSERT_TRUE(strstr(n1, "read-only calls without gaining new evidence") != NULL);
    free(n1);
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    for (int i = 0; i < 6; i++, n++) {
        snprintf(path, sizeof(path), "/r%d", n);
        feed(run, reg, "read_file", path);
    }
    char *n2 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n2);
    free(n2);
    for (int i = 0; i < 6; i++, n++) {
        snprintf(path, sizeof(path), "/r%d", n);
        feed(run, reg, "read_file", path);
    }
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "without producing output") != NULL);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(novel_reads_after_loop_nudges_escalate_to_stop) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect the parser");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const char *reason = NULL;

    feed(run, reg, "reader", "/same");
    feed(run, reg, "reader", "/same");
    feed(run, reg, "reader", "/same");
    char *n1 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n1);
    free(n1);
    feed(run, reg, "reader", "/same");
    feed(run, reg, "reader", "/same");
    char *n2 = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n2);
    free(n2);
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    feed(run, reg, "reader", "/novel_a");
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "new evidence") != NULL);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(plan_done_nudge_is_not_rearmed_by_plan_tools) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mark_task_done", "plan", HOLA_TOOL_EFFECT_PLAN_WRITE, false, false);
    char path[32];

    hola_convergence_set_plan_complete(run, true);
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "/d%d", i);
        feed(run, reg, "reader", path);
    }
    char *n = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n);
    ASSERT_TRUE(strstr(n, "plan task is done") != NULL);
    free(n);

    hola_convergence_set_plan_complete(run, false);
    feed(run, reg, "mark_task_done", "/plan");
    hola_convergence_set_plan_complete(run, true);
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "/e%d", i);
        feed(run, reg, "reader", path);
    }
    char *again = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(again == NULL || strstr(again, "plan task is done") == NULL);
    free(again);

    hola_convergence_run_t *run2 = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_convergence_set_plan_complete(run2, true);
    feed(run2, reg, "reader", "/f0");
    feed(run2, reg, "reader", "/f1");
    feed(run2, reg, "mark_task_done", "/plan");
    feed(run2, reg, "reader", "/f2");
    char *n2 = hola_convergence_decide_nudge(run2, NULL);
    ASSERT_NOT_NULL(n2);
    ASSERT_TRUE(strstr(n2, "plan task is done") != NULL);
    free(n2);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_convergence_run_free(run2);
    hola_agent_config_free(cfg);
}

TEST(progress_action_resets_long_read_budget) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_consecutive_readonly_turns = 4;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "write the report");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "write_file", "edit", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    const hola_tool_entry_t *rd = hola_tool_registry_lookup(reg, "read_file");
    const hola_tool_entry_t *wr = hola_tool_registry_lookup(reg, "write_file");
    char argbuf[64];
    for (int cycle = 0; cycle < 3; cycle++) {
        for (int i = 0; i < 10; i++) {
            snprintf(argbuf, sizeof(argbuf), "{\"path\":\"/c%d_%d\"}", cycle, i);
            cJSON *a = cJSON_Parse(argbuf);
            hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
            hola_convergence_after_tool(run, rd, r, a);
            hola_tool_result_free(r); cJSON_Delete(a);
        }
        cJSON *wa = cJSON_Parse("{\"path\":\"/out\"}");
        hola_tool_result_t *wres = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, wr, wres, wa);
        hola_tool_result_free(wres); cJSON_Delete(wa);
    }
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *n = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(n == NULL || strstr(n, "read-only calls without gaining new evidence") == NULL);
    free(n);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(shell_exploration_counts_toward_the_no_output_budget) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.max_consecutive_readonly_turns = 4;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "write the report");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "run_command", "exec", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    const hola_tool_entry_t *sh = hola_tool_registry_lookup(reg, "run_command");
    char argbuf[64];
    for (int i = 0; i < 12; i++) {
        snprintf(argbuf, sizeof(argbuf), "{\"path\":\"cmd%d\"}", i);
        cJSON *a = cJSON_Parse(argbuf);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, sh, r, a);
        hola_tool_result_free(r); cJSON_Delete(a);
    }
    char *n = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(n);
    ASSERT_TRUE(strstr(n, "read-only calls without gaining new evidence") != NULL);
    free(n);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(distinct_reads_are_productive_exploration) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 1;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect a large codebase");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");

    for (int i = 0; i < 11; i++) {
        char path[64];
        snprintf(path, sizeof(path), "src/module_%02d.py", i);
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", path);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        cJSON_Delete(args);
        const char *reason = NULL;
        ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
        char *nudge = hola_convergence_decide_nudge(run, NULL);
        ASSERT_NULL(nudge);
    }

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(alternating_recent_reads_are_detected_as_a_cycle) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 1;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect source files");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");

    const char *paths[] = {"src/a.c", "src/b.c", "src/a.c", "src/b.c"};
    for (size_t i = 0; i < 4; i++) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", paths[i]);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        cJSON_Delete(args);
    }
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    free(nudge);

    cJSON *again = cJSON_CreateObject();
    cJSON_AddStringToObject(again, "path", paths[0]);
    hola_tool_result_t *again_r = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, again_r, again);
    hola_tool_result_free(again_r);
    cJSON_Delete(again);
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(progress_clears_old_exploration_cycle) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.max_convergence_nudges = 1;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "writer", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const hola_tool_entry_t *writer = hola_tool_registry_lookup(reg, "writer");
    cJSON *args = cJSON_Parse("{\"path\":\"src/a.c\"}");

    for (int i = 0; i < 3; i++) {
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
    }
    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    free(nudge);

    hola_tool_result_t *w = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, writer, w, args);
    hola_tool_result_free(w);

    hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, r, args);
    hola_tool_result_free(r);
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    cJSON_Delete(args);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static bool tools_contain(const cJSON *tools, const char *wanted);

TEST(capped_selection_keeps_tool_families_together) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.dynamic_tool_filtering = true;
    p.max_visible_tools = 2;
    p.allow_all_tools_when_relevant = false;
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "run the backtest");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "list_dir", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "job_status", "shell", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "job_stop", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, false, false);
    register_tool(reg, "schedule_next_check", "scheduling", HOLA_TOOL_EFFECT_SUCCESS_NO_CHANGE, false, false);
    register_tool(reg, "create_plan", "planning", HOLA_TOOL_EFFECT_SUCCESS_NO_CHANGE, false, false);
    register_tool(reg, "next_task", "planning", HOLA_TOOL_EFFECT_SUCCESS_NO_CHANGE, false, false);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(tools_contain(tools, "run_command"));
    ASSERT_TRUE(tools_contain(tools, "job_status"));
    ASSERT_TRUE(tools_contain(tools, "job_stop"));
    ASSERT_TRUE(tools_contain(tools, "schedule_next_check"));

    ASSERT_FALSE(tools_contain(tools, "create_plan"));
    ASSERT_FALSE(tools_contain(tools, "next_task"));

    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(capped_selection_keeps_pinned_toolsets) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.dynamic_tool_filtering = true;
    p.max_visible_tools = 2;
    p.allow_all_tools_when_relevant = false;
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    cfg->pinned_toolsets = calloc(2, sizeof(char *));
    cfg->pinned_toolsets[0] = strdup("mcp:browser");
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "write_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "list_dir", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_browser_open", "mcp:browser", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_browser_click", "mcp:browser", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_trade_order", "mcp:trade", HOLA_TOOL_EFFECT_READ, false, false);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(tools_contain(tools, "mcp_browser_open"));
    ASSERT_TRUE(tools_contain(tools, "mcp_browser_click"));
    ASSERT_FALSE(tools_contain(tools, "mcp_trade_order"));

    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(convergence_off_never_nudges_or_stops) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    cfg->convergence_policy.max_consecutive_readonly_turns = 2;
    cfg->convergence_policy.max_convergence_nudges = 1;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    cJSON *args = cJSON_Parse("{\"path\":\"src/a.c\"}");
    int nudges = 0;
    const char *reason = NULL;
    for (int i = 0; i < 30; i++) {
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        char *n = hola_convergence_decide_nudge(run, NULL);
        if (n) nudges++;
        free(n);
        ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    }
    ASSERT_EQ(nudges, 0);
    cJSON_Delete(args);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(convergence_off_sends_every_tool) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    cfg->convergence_policy.dynamic_tool_filtering = true;
    cfg->convergence_policy.max_visible_tools = 2;
    cfg->convergence_policy.allow_all_tools_when_relevant = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "writer", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "lister", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "runner", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 4);
    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(agent_loop_env_defaults_keep_explicit_settings) {
    const char *const vars[] = { "HOLA_TOKEN_EFFICIENT", "HOLA_HPL_FRAME", "HOLA_REPEAT_STUBS",
                                 "HOLA_READ_DELTA", "HOLA_ADAPTIVE_TOOLS", "HOLA_ADAPTIVE_REASONING",
                                 "HOLA_AUTO_PLAN", "HOLA_CONTEXT_SEARCH", "HOLA_LOCAL16G_DISABLE", NULL };
    setenv("HOLA_LOOP", "agent", 1);
    setenv("HOLA_HPL_FRAME", "1", 1);
    unsetenv("HOLA_REPEAT_STUBS");
    hola_agent_loop_env_defaults();
    ASSERT_STREQ(hola_env_get("HOLA_HPL_FRAME"), "1");
    ASSERT_STREQ(hola_env_get("HOLA_REPEAT_STUBS"), "0");
    ASSERT_TRUE(getenv("HOLA_REPEAT_STUBS") == NULL);
    ASSERT_FALSE(hola_env_bool("HOLA_TOKEN_EFFICIENT", true));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_BALANCED;
    hola_agent_loop_apply(cfg);
    ASSERT_EQ(cfg->convergence_policy.mode, HOLA_CONVERGENCE_OFF);
    ASSERT_TRUE(hola_toolset_allowed("plan", (const char **)cfg->enabled_toolsets,
                                     (const char **)cfg->disabled_toolsets));
    hola_agent_config_free(cfg);
    setenv("HOLA_LOOP", "guided", 1);
    cfg = hola_agent_config_default();
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_BALANCED;
    hola_agent_loop_apply(cfg);
    ASSERT_EQ(cfg->convergence_policy.mode, HOLA_CONVERGENCE_BALANCED);
    hola_agent_config_free(cfg);
    for (int i = 0; vars[i]; i++) {
        hola_env_set_default(vars[i], NULL);
        unsetenv(vars[i]);
    }
    unsetenv("HOLA_LOOP");
    ASSERT_TRUE(hola_env_get("HOLA_REPEAT_STUBS") == NULL);
}

TEST(routed_window_only_grows_and_keeps_core_tools) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "ask_user", "default", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "project_search", "knowledge", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "edit_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_tool(reg, "secret_tool", "danger", HOLA_TOOL_EFFECT_READ, false, false);

    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "fix it");
    const char *picks1[] = { "read_file", "edit_file", "secret_tool", "invented", NULL };
    hola_convergence_route(run, reg, NULL, picks1);
    const char *disabled[] = { "danger", NULL };
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, disabled);
    ASSERT_TRUE(tools_contain(tools, "tool_search"));
    ASSERT_TRUE(tools_contain(tools, "ask_user"));
    ASSERT_TRUE(tools_contain(tools, "project_search"));
    ASSERT_TRUE(tools_contain(tools, "read_file"));
    ASSERT_TRUE(tools_contain(tools, "edit_file"));
    ASSERT_FALSE(tools_contain(tools, "run_command"));
    ASSERT_FALSE(tools_contain(tools, "secret_tool"));
    ASSERT_FALSE(tools_contain(tools, "invented"));
    cJSON_Delete(tools);

    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "run_command"));
    ASSERT_TRUE(hola_convergence_tool_load_exact(run, "run_command"));
    ASSERT_EQ(hola_convergence_route_misses(run), 1);
    char **window = hola_convergence_route_window(run);
    hola_convergence_run_free(run);

    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "now run tests");
    hola_convergence_route(run, reg, (const char *const *)window, NULL);
    tools = hola_convergence_build_tools(run, reg, NULL, disabled);
    ASSERT_TRUE(tools_contain(tools, "run_command"));
    ASSERT_TRUE(tools_contain(tools, "edit_file"));
    int edit_at = -1, run_at = -1, i = 0;
    const cJSON *it;
    cJSON_ArrayForEach(it, tools) {
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)it, "function");
        const char *n = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name")->valuestring;
        if (strcmp(n, "edit_file") == 0) edit_at = i;
        if (strcmp(n, "run_command") == 0) run_at = i;
        i++;
    }
    ASSERT_TRUE(edit_at >= 0 && run_at > edit_at);
    cJSON_Delete(tools);
    hola_str_array_free(window);
    hola_convergence_run_free(run);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_agent_config_free(cfg);
}

TEST(dynamic_tool_filtering_ranks_by_phase) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.dynamic_tool_filtering = true;
    p.max_visible_tools = 2;
    p.allow_all_tools_when_relevant = false;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    cfg->acceptable_completion_effects = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);

    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_convergence_enter_phase(run, HOLA_AGENT_PHASE_ACT);

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "writer", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "lister", "fs", HOLA_TOOL_EFFECT_READ, false, false);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_NOT_NULL(tools);
    ASSERT_EQ(cJSON_GetArraySize(tools), 2);
    cJSON *first = cJSON_GetArrayItem(tools, 0);

    cJSON *func = cJSON_GetObjectItemCaseSensitive(first, "function");
    ASSERT_NOT_NULL(func);
    cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
    ASSERT_NOT_NULL(name);
    ASSERT_STREQ(name->valuestring, "writer");

    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(stable_tool_selection_preserves_wire_schema_across_phases) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.dynamic_tool_filtering = true;
    p.stable_tool_selection = true;
    p.max_visible_tools = 2;
    p.allow_all_tools_when_relevant = false;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    cfg->acceptable_completion_effects = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "write_file", "edit", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "run_command", "exec", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);

    hola_convergence_enter_phase(run, HOLA_AGENT_PHASE_ACT);
    cJSON *first = hola_convergence_build_tools(run, reg, NULL, NULL);
    char *first_wire = cJSON_PrintUnformatted(first);
    ASSERT_NOT_NULL(first_wire);
    ASSERT_TRUE(strstr(first_wire, "read_file") != NULL);
    ASSERT_TRUE(strstr(first_wire, "run_command") != NULL);

    hola_convergence_enter_phase(run, HOLA_AGENT_PHASE_VERIFY);
    cJSON *second = hola_convergence_build_tools(run, reg, NULL, NULL);
    char *second_wire = cJSON_PrintUnformatted(second);
    ASSERT_NOT_NULL(second_wire);
    ASSERT_STREQ(first_wire, second_wire);

    free(first_wire);
    free(second_wire);
    cJSON_Delete(first);
    cJSON_Delete(second);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(schema_repair_keeps_nudging_past_max_attempts) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.auto_schema_repair = true;
    p.max_schema_repair_attempts = 3;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "edit a file");

    const char *hint = "missing required parameter 'old_string'";

    for (int i = 0; i < 3; i++) {
        char *nudge = hola_convergence_decide_nudge(run, hint);
        ASSERT_NOT_NULL(nudge);
        ASSERT_TRUE(strstr(nudge, hint) != NULL);
        ASSERT_TRUE(strstr(nudge, "Fix the parameters and call the tool again.") != NULL);
        free(nudge);
    }

    char *nudge4 = hola_convergence_decide_nudge(run, hint);
    ASSERT_NOT_NULL(nudge4);
    ASSERT_TRUE(strstr(nudge4, hint) != NULL);
    ASSERT_TRUE(strstr(nudge4, "failed repeatedly") != NULL);
    free(nudge4);

    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(schema_repair_off_gives_no_nudge) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.auto_schema_repair = false;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "edit a file");

    char *nudge = hola_convergence_decide_nudge(run, "missing required parameter 'path'");
    ASSERT_NULL(nudge);
    free(nudge);

    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(path_drift_detection) {
    hola_convergence_policy_t p = hola_convergence_policy_default();
    p.restrict_unrelated_paths = true;
    p.max_unrelated_paths = 1;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy = p;
    cfg->project_root = strdup("/tmp/hola-conv-root");

    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "writer", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);

    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const hola_tool_entry_t *writer = hola_tool_registry_lookup(reg, "writer");

    cJSON *read_args = cJSON_Parse("{\"path\":\"/tmp/hola-conv-root/src/main.c\"}");
    hola_tool_result_t *r1 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, r1, read_args);

    cJSON *write_args = cJSON_Parse("{\"path\":\"/tmp/hola-conv-root/README.md\"}");
    hola_tool_result_t *r2 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, writer, r2, write_args);

    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    cJSON *bad_args = cJSON_Parse("{\"path\":\"/etc/passwd\"}");
    hola_tool_result_t *r3 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, writer, r3, bad_args);

    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "unrelated") != NULL);

    cJSON_Delete(read_args);
    cJSON_Delete(write_args);
    cJSON_Delete(bad_args);
    hola_tool_result_free(r1);
    hola_tool_result_free(r2);
    hola_tool_result_free(r3);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(read_only_negations_and_whole_words_classify_requests) {
    hola_tool_effect_mask_t coding = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);
    const char *ro = "Read the file x.png with read_file, then describe the image "
                     "in one short sentence. Do not run any other tools.";
    ASSERT_TRUE(hola_convergence_task_is_explicit_read_only(ro));
    ASSERT_EQ(hola_convergence_guess_initial_phase(ro, coding), HOLA_AGENT_PHASE_DISCOVER);

    const char *q = "what is the latest address format?";
    ASSERT_FALSE(hola_convergence_task_is_explicit_read_only(q));
    ASSERT_EQ(hola_convergence_guess_initial_phase(q, coding), HOLA_AGENT_PHASE_DISCOVER);

    ASSERT_EQ(hola_convergence_guess_initial_phase("run the tests and fix it", coding),
              HOLA_AGENT_PHASE_ACT);

    ASSERT_FALSE(hola_convergence_task_is_explicit_read_only(
        "This is not a test. Run the build and fix the warning."));
    ASSERT_FALSE(hola_convergence_task_is_explicit_read_only(
        "Never commit, but fix the typo in README"));
}

TEST(negated_fix_is_read_only_not_act) {
    hola_tool_effect_mask_t coding = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);
    ASSERT_TRUE(hola_convergence_task_is_explicit_read_only(
        "find a real bug and report back don't fix"));
    ASSERT_EQ(hola_convergence_guess_initial_phase(
        "find a real bug and report back don't fix", coding),
        HOLA_AGENT_PHASE_DISCOVER);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg,
        "find a real bug and report back don't fix");
    ASSERT_FALSE(hola_convergence_requires_completing_action(run));
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(task_intent_prefers_matching_toolset) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = true;
    cfg->convergence_policy.max_visible_tools = 1;
    cfg->convergence_policy.allow_all_tools_when_relevant = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect this source file for a bug");

    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "memory_lookup", "memory", HOLA_TOOL_EFFECT_READ, false, false);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 1);
    cJSON *first = cJSON_GetArrayItem(tools, 0);
    cJSON *fn = cJSON_GetObjectItemCaseSensitive(first, "function");
    cJSON *name = cJSON_GetObjectItemCaseSensitive(fn, "name");
    ASSERT_TRUE(cJSON_IsString(name));
    ASSERT_STREQ(name->valuestring, "read_file");

    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(large_registry_uses_deferred_tool_search_even_without_dynamic_filtering) {
    setenv("HOLA_TOOL_SEARCH", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    cfg->convergence_policy.max_visible_tools = 0;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect source code for a bug");
    hola_tool_registry_t *reg = make_registry();

    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "list_dir", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "search_code", "search", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_tool(reg, "edit_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "write_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "apply_patch", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "git_diff", "git", HOLA_TOOL_EFFECT_READ, false, false);
    for (int i = 0; i < 35; i++) {
        char name[64];
        snprintf(name, sizeof(name), "unrelated_tool_%02d", i);
        register_tool(reg, name, "misc", HOLA_TOOL_EFFECT_READ, false, false);
    }
    register_tool(reg, "binance_market_data", "mcp:binance", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "binance_create_order", "mcp:binance", HOLA_TOOL_EFFECT_EXTERNAL_WRITE, true, true);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 9);
    cJSON *first = cJSON_GetArrayItem(tools, 0);
    cJSON *first_fn = cJSON_GetObjectItemCaseSensitive(first, "function");
    cJSON *first_name = cJSON_GetObjectItemCaseSensitive(first_fn, "name");
    ASSERT_TRUE(cJSON_IsString(first_name));
    ASSERT_STREQ(first_name->valuestring, "tool_search");
    cJSON_Delete(tools);

    cJSON *args = cJSON_Parse("{\"query\":\"binance market order\",\"limit\":2}");
    char *result = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "binance") != NULL);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "binance_market_data") ||
                hola_convergence_tool_is_loaded(run, "binance_create_order"));
    free(result);
    cJSON_Delete(args);

    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 11);
    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_TOOL_SEARCH");
}

TEST(used_searched_tool_keeps_its_lease) {

    setenv("HOLA_TOOL_SEARCH", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    setenv("HOLA_TOOL_SEARCH_LEASE_TURNS", "2", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect source code for a bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "list_dir", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "search_code", "search", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_tool(reg, "edit_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "write_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "apply_patch", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "git_diff", "git", HOLA_TOOL_EFFECT_READ, false, false);
    for (int i = 0; i < 35; i++) {
        char name[64];
        snprintf(name, sizeof(name), "unrelated_tool_%02d", i);
        register_tool(reg, name, "misc", HOLA_TOOL_EFFECT_READ, false, false);
    }
    register_tool(reg, "binance_market_data", "mcp:binance", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *bm = hola_tool_registry_lookup(reg, "binance_market_data");

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    cJSON_Delete(tools);
    cJSON *args = cJSON_Parse("{\"query\":\"binance market\",\"limit\":1}");
    char *res = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    free(res); cJSON_Delete(args);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "binance_market_data"));

    cJSON *call = cJSON_Parse("{\"path\":\"x\"}");
    for (int i = 0; i < 6; i++) {
        tools = hola_convergence_build_tools(run, reg, NULL, NULL);
        cJSON_Delete(tools);
        ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "binance_market_data"));
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, bm, r, call);
        hola_tool_result_free(r);
    }

    for (int i = 0; i < 4; i++) {
        tools = hola_convergence_build_tools(run, reg, NULL, NULL);
        cJSON_Delete(tools);
    }
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "binance_market_data"));

    cJSON_Delete(call);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_TOOL_SEARCH");
    unsetenv("HOLA_TOOL_SEARCH_LEASE_TURNS");
}

TEST(tool_search_lists_mcp_servers_and_bounds_loaded_window) {
    setenv("HOLA_TOOL_SEARCH", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    setenv("HOLA_TOOL_SEARCH_LEASE_TURNS", "2", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect source code for a bug");
    hola_tool_registry_t *reg = make_registry();

    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "list_dir", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "search_code", "search", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_tool(reg, "edit_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "write_file", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "apply_patch", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, true, true);
    register_tool(reg, "git_diff", "git", HOLA_TOOL_EFFECT_READ, false, false);
    for (int i = 0; i < 30; i++) {
        char name[64];
        snprintf(name, sizeof(name), "misc_%02d", i);
        register_tool(reg, name, "misc", HOLA_TOOL_EFFECT_READ, false, false);
    }
    register_tool(reg, "mcp_github_fetch_pr", "mcp:github", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_github_search_code", "mcp:github", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_binance_market", "mcp:binance", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "mcp_binance_order", "mcp:binance", HOLA_TOOL_EFFECT_EXTERNAL_WRITE, true, true);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 9);
    cJSON_Delete(tools);

    cJSON *args = cJSON_Parse("{\"query\":\"mcp servers\"}");
    char *result = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "mcp_servers") != NULL);
    ASSERT_TRUE(strstr(result, "github") != NULL);
    ASSERT_TRUE(strstr(result, "binance") != NULL);
    ASSERT_TRUE(strstr(result, "\"loaded_count\":0") != NULL);
    free(result); cJSON_Delete(args);

    args = cJSON_Parse("{\"query\":\"github pull request\",\"limit\":2}");
    result = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "github") != NULL);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_github_fetch_pr") ||
                hola_convergence_tool_is_loaded(run, "mcp_github_search_code"));
    free(result); cJSON_Delete(args);

    args = cJSON_Parse("{\"query\":\"binance market\",\"limit\":2}");
    result = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "binance") != NULL);
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_github_fetch_pr"));
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_github_search_code"));
    free(result); cJSON_Delete(args);

    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 11);
    cJSON_Delete(tools);
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 11);
    cJSON_Delete(tools);
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(cJSON_GetArraySize(tools) <= 9);
    cJSON_Delete(tools);
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_binance_market"));
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_binance_order"));

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_TOOL_SEARCH");
    unsetenv("HOLA_TOOL_SEARCH_LEASE_TURNS");
}

TEST(deferred_exact_tool_can_be_auto_loaded) {
    setenv("HOLA_TOOL_SEARCH", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "inspect project files");
    hola_tool_registry_t *reg = make_registry();

    for (int i = 0; i < 40; i++) {
        char name[64];
        snprintf(name, sizeof(name), "seed_%02d", i);
        register_tool(reg, name, "misc", HOLA_TOOL_EFFECT_READ, false, false);
    }
    register_tool(reg, "zz_hidden_exact_tool", "misc", HOLA_TOOL_EFFECT_READ, false, false);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));
    cJSON_Delete(tools);
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "zz_hidden_exact_tool"));
    ASSERT_TRUE(hola_convergence_tool_load_exact(run, "zz_hidden_exact_tool"));
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "zz_hidden_exact_tool"));

    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "zz_hidden_exact_tool"));
    cJSON_Delete(tools);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_TOOL_SEARCH");
}

TEST(large_registry_keeps_full_catalog_visible_by_default) {
    unsetenv("HOLA_TOOL_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    cfg->convergence_policy.dynamic_tool_filtering = false;
    cfg->convergence_policy.max_visible_tools = 0;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "use the configured plugin tools");
    hola_tool_registry_t *reg = make_registry();
    for (int i = 0; i < 40; i++) {
        char name[64];
        snprintf(name, sizeof(name), "plugin_tool_%02d", i);
        register_tool(reg, name, "plugin", HOLA_TOOL_EFFECT_READ, false, false);
    }

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_FALSE(hola_convergence_tool_search_enabled(run));
    ASSERT_EQ(cJSON_GetArraySize(tools), 40);

    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(tool_search_can_be_disabled_for_legacy_compatibility) {
    setenv("HOLA_TOOL_SEARCH", "0", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "generic task");
    hola_tool_registry_t *reg = make_registry();
    for (int i = 0; i < 40; i++) {
        char name[64];
        snprintf(name, sizeof(name), "legacy_tool_%02d", i);
        register_tool(reg, name, "legacy", HOLA_TOOL_EFFECT_READ, false, false);
    }
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_FALSE(hola_convergence_tool_search_enabled(run));
    ASSERT_EQ(cJSON_GetArraySize(tools), 40);
    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_TOOL_SEARCH");
}

static void add_mcp_fixture(hola_tool_registry_t *reg, int builtins, int mcp) {
    for (int i = 0; i < builtins; i++) {
        char name[64];
        snprintf(name, sizeof(name), "builtin_%02d", i);
        register_tool(reg, name, "core", HOLA_TOOL_EFFECT_READ, false, false);
    }
    for (int i = 0; i < mcp; i++) {
        char name[64];
        snprintf(name, sizeof(name), "mcp_exchange_op_%02d", i);
        register_tool(reg, name, "mcp:exchange", HOLA_TOOL_EFFECT_READ, false, false);
    }
}

static bool tools_contain(const cJSON *tools, const char *wanted) {
    const cJSON *t;
    cJSON_ArrayForEach(t, tools) {
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)t, "function");
        const cJSON *n = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name");
        if (cJSON_IsString(n) && strcmp(n->valuestring, wanted) == 0) return true;
    }
    return false;
}

static void register_described(hola_tool_registry_t *reg, const char *name, const char *toolset,
                               const char *description) {
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t schema = { .name = (char *)name,
                                  .description = (char *)description,
                                  .parameters = params };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false);
    hola_tool_registry_register(reg, name, toolset, &schema, &meta, dummy_handler, NULL, false, "🔧", 0);
    cJSON_Delete(params);
}

TEST(tool_search_points_to_loaded_builtin_matches) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "find symbols");
    hola_tool_registry_t *reg = make_registry();
    register_described(reg, "project_search", "knowledge",
                       "Search the knowledge graph for symbols, files and docs");
    add_mcp_fixture(reg, 0, 10);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_03"));
    cJSON_Delete(tools);

    cJSON *args = cJSON_Parse("{\"query\":\"knowledge graph\"}");
    char *res = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(res);
    cJSON *parsed = cJSON_Parse(res);
    ASSERT_NOT_NULL(parsed);
    cJSON *already = cJSON_GetObjectItemCaseSensitive(parsed, "already_loaded");
    ASSERT_TRUE(cJSON_IsArray(already));
    ASSERT_EQ(cJSON_GetArraySize(already), 1);
    cJSON *row = cJSON_GetArrayItem(already, 0);
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(row, "name")->valuestring, "project_search");
    ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(row, "description"));
    ASSERT_EQ(cJSON_GetObjectItemCaseSensitive(parsed, "loaded_count")->valueint, 0);
    ASSERT_TRUE(strstr(res, "already available; call them directly") != NULL);
    cJSON_Delete(parsed);
    free(res);
    cJSON_Delete(args);

    args = cJSON_Parse("{\"query\":\"exchange op_03\",\"limit\":2}");
    res = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(strstr(res, "mcp_exchange_op_03") != NULL);
    ASSERT_TRUE(strstr(res, "already_loaded") == NULL);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_03"));
    free(res);
    cJSON_Delete(args);

    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(reg);
    free(reg);
}

TEST(mcp_window_only_grows_and_carries_to_the_next_run) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 2, 20);

    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "trade");
    cJSON_Delete(hola_convergence_build_tools(run, reg, NULL, NULL));
    cJSON *args = cJSON_Parse("{\"query\":\"exchange op_03\",\"limit\":1}");
    free(hola_convergence_tool_search(run, reg, NULL, NULL, args));
    cJSON_Delete(args);

    args = cJSON_Parse("{\"query\":\"exchange op_05\",\"limit\":1}");
    free(hola_convergence_tool_search(run, reg, NULL, NULL, args));
    cJSON_Delete(args);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(tools_contain(tools, "mcp_exchange_op_03"));
    ASSERT_TRUE(tools_contain(tools, "mcp_exchange_op_05"));
    char *first = cJSON_PrintUnformatted(tools);
    cJSON_Delete(tools);
    char **window = hola_convergence_mcp_window(run);
    ASSERT_NOT_NULL(window);
    hola_convergence_run_free(run);

    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "and now?");
    hola_convergence_adopt_mcp_window(run, (const char *const *)window);
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    char *second = cJSON_PrintUnformatted(tools);
    ASSERT_STREQ(first, second);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_05"));
    cJSON_Delete(tools);
    free(first);
    free(second);
    hola_str_array_free(window);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(reg);
    free(reg);
}

TEST(mcp_tools_are_deferred_by_default_and_builtins_stay) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 20, 30);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));
    ASSERT_EQ(cJSON_GetArraySize(tools), 21);
    ASSERT_TRUE(tools_contain(tools, "builtin_07"));
    ASSERT_TRUE(tools_contain(tools, "tool_search"));
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_03"));
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "builtin_07"));
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_03"));
    cJSON_Delete(tools);

    cJSON *args = cJSON_Parse("{\"query\":\"exchange op_03\",\"limit\":2}");
    char *found = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    ASSERT_TRUE(found && strstr(found, "mcp_exchange_op_03"));
    ASSERT_TRUE(found && !strstr(found, "builtin_"));
    free(found);
    cJSON_Delete(args);
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_03"));
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_TRUE(tools_contain(tools, "mcp_exchange_op_03"));
    ASSERT_TRUE(tools_contain(tools, "builtin_00"));
    cJSON_Delete(tools);

    ASSERT_TRUE(hola_convergence_tool_load_exact(run, "mcp_exchange_op_19"));
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_19"));

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static void register_described_tool(hola_tool_registry_t *reg, const char *name,
                                    const char *toolset, const char *description,
                                    const char *params_json) {
    cJSON *params = cJSON_Parse(params_json);
    hola_tool_schema_t schema = { .name = (char *)name,
                                  .description = (char *)description,
                                  .parameters = params };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false);
    hola_tool_registry_register(reg, name, toolset, &schema, &meta,
                                dummy_handler, NULL, false, "🔧", 0);
    cJSON_Delete(params);
}

static cJSON *tool_search_response(hola_convergence_run_t *run,
                                   hola_tool_registry_t *reg,
                                   const char *query, int limit) {
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    cJSON_Delete(tools);
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "query", query);
    cJSON_AddNumberToObject(args, "limit", limit);
    char *res = hola_convergence_tool_search(run, reg, NULL, NULL, args);
    cJSON *resp = res ? cJSON_Parse(res) : NULL;
    free(res);
    cJSON_Delete(args);
    return resp;
}

static const char *loaded_name_at(const cJSON *resp, int i) {
    cJSON *loaded = cJSON_GetObjectItemCaseSensitive((cJSON *)resp, "loaded_tools");
    cJSON *row = cJSON_GetArrayItem(loaded, i);
    cJSON *name = row ? cJSON_GetObjectItemCaseSensitive(row, "name") : NULL;
    return cJSON_IsString(name) ? name->valuestring : "";
}

static bool loaded_has(const cJSON *resp, const char *name) {
    cJSON *loaded = cJSON_GetObjectItemCaseSensitive((cJSON *)resp, "loaded_tools");
    cJSON *row;
    cJSON_ArrayForEach(row, loaded) {
        cJSON *n = cJSON_GetObjectItemCaseSensitive(row, "name");
        if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0) return true;
    }
    return false;
}

TEST(tool_cards_rank_mcp_tools_by_description_and_parameters) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "trade on the exchange");
    hola_tool_registry_t *reg = make_registry();

    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "run_command", "shell", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    register_described_tool(reg, "price_check", "fs",
                            "price change statistics for local files", "{\"type\":\"object\",\"properties\":{}}");

    static const char *sym = "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\",\"description\":\"trading pair such as BTCUSDT\"}}}";
    static const char *none = "{\"type\":\"object\",\"properties\":{}}";
    static const char *order = "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\",\"description\":\"trading pair\"},\"side\":{\"type\":\"string\",\"description\":\"buy or sell\"},\"quantity\":{\"type\":\"number\",\"description\":\"amount to trade\"}}}";
    static const char *xfer = "{\"type\":\"object\",\"properties\":{\"from_account\":{\"type\":\"string\",\"description\":\"source wallet\"},\"to_account\":{\"type\":\"string\",\"description\":\"destination wallet\"},\"asset\":{\"type\":\"string\"}}}";
    register_described_tool(reg, "mcp_exchange_ticker_24h", "mcp:exchange", "24 hour rolling window price change statistics for a symbol", sym);
    register_described_tool(reg, "mcp_exchange_new_order", "mcp:exchange", "place a new spot or futures order", order);
    register_described_tool(reg, "mcp_exchange_cancel_order", "mcp:exchange", "cancel an open order", sym);
    register_described_tool(reg, "mcp_exchange_open_orders", "mcp:exchange", "list currently open orders", sym);
    register_described_tool(reg, "mcp_exchange_order_book", "mcp:exchange", "current bids and asks depth for a market", sym);
    register_described_tool(reg, "mcp_exchange_wallet_transfer", "mcp:exchange", "transfer assets between wallets", xfer);
    register_described_tool(reg, "mcp_exchange_wallet_balance", "mcp:exchange", "show balances across wallets", none);
    register_described_tool(reg, "mcp_exchange_deposit_address", "mcp:exchange", "generate a deposit address for an asset", sym);
    register_described_tool(reg, "mcp_exchange_withdraw", "mcp:exchange", "withdraw crypto to an external address", sym);
    register_described_tool(reg, "mcp_exchange_loan_borrow_history", "mcp:exchange", "history of loan borrow and repay events", none);
    register_described_tool(reg, "mcp_exchange_loan_borrow", "mcp:exchange", "borrow an asset against collateral", sym);
    register_described_tool(reg, "mcp_exchange_klines", "mcp:exchange", "candlestick chart history with open high low close", sym);
    register_described_tool(reg, "mcp_exchange_account_trades", "mcp:exchange", "list trades executed on the account", sym);
    register_described_tool(reg, "mcp_exchange_funding_rate", "mcp:exchange", "current and historical perpetual funding rate", sym);
    register_described_tool(reg, "mcp_exchange_open_interest", "mcp:exchange", "open interest for a futures contract", sym);
    register_described_tool(reg, "mcp_exchange_price_ticker", "mcp:exchange", "latest price for a symbol", sym);
    register_described_tool(reg, "mcp_exchange_exchange_info", "mcp:exchange", "trading rules and symbol filters", none);
    register_described_tool(reg, "mcp_exchange_server_time", "mcp:exchange", "exchange server time", none);
    register_described_tool(reg, "mcp_exchange_api_key_permissions", "mcp:exchange", "show permissions of the api key", none);
    register_described_tool(reg, "mcp_exchange_sub_account_list", "mcp:exchange", "list sub accounts under the master account", none);
    register_described_tool(reg, "mcp_exchange_asset_dividend", "mcp:exchange", "dividend records for held assets", none);

    cJSON *resp = tool_search_response(run, reg, "price change statistics", 3);
    ASSERT_TRUE(resp != NULL);
    ASSERT_TRUE(strcmp(loaded_name_at(resp, 0), "mcp_exchange_ticker_24h") == 0);
    ASSERT_FALSE(loaded_has(resp, "price_check") || loaded_has(resp, "read_file"));
    cJSON_Delete(resp);

    resp = tool_search_response(run, reg, "buy sell", 3);
    ASSERT_TRUE(resp != NULL);
    ASSERT_TRUE(loaded_has(resp, "mcp_exchange_new_order"));
    ASSERT_FALSE(loaded_has(resp, "read_file") || loaded_has(resp, "price_check"));
    cJSON_Delete(resp);

    resp = tool_search_response(run, reg, "send funds between accounts", 6);
    ASSERT_TRUE(resp != NULL);
    ASSERT_TRUE(loaded_has(resp, "mcp_exchange_wallet_transfer"));
    ASSERT_FALSE(loaded_has(resp, "read_file") || loaded_has(resp, "run_command"));
    cJSON_Delete(resp);

    resp = tool_search_response(run, reg, "ticker_24h", 1);
    ASSERT_TRUE(resp != NULL);
    ASSERT_TRUE(strcmp(loaded_name_at(resp, 0), "mcp_exchange_ticker_24h") == 0);
    cJSON_Delete(resp);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(query_expansion_finds_plain_language_mcp_tools) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "trade on the exchange");
    hola_tool_registry_t *reg = make_registry();

    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    static const char *sym = "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\",\"description\":\"trading pair such as BTCUSDT\"}}}";
    static const char *none = "{\"type\":\"object\",\"properties\":{}}";
    static const char *order = "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\",\"description\":\"trading pair\"},\"side\":{\"type\":\"string\",\"description\":\"buy or sell\"},\"quantity\":{\"type\":\"number\",\"description\":\"amount to trade\"}}}";
    register_described_tool(reg, "mcp_exchange_open_orders", "mcp:exchange", "Return all open orders for one symbol or the whole account (signed)", sym);
    register_described_tool(reg, "mcp_exchange_cancel_order", "mcp:exchange", "Cancel a single open order by order_id (signed)", sym);
    register_described_tool(reg, "mcp_exchange_commission_rate", "mcp:exchange", "Return this account's maker/taker commission rate for a symbol (signed)", sym);
    register_described_tool(reg, "mcp_exchange_ping", "mcp:exchange", "Test connectivity to the REST API", none);
    register_described_tool(reg, "mcp_exchange_exchange_info", "mcp:exchange", "Return exchange trading rules and filters", none);
    register_described_tool(reg, "mcp_exchange_depth", "mcp:exchange", "Return the order book for a symbol", sym);
    register_described_tool(reg, "mcp_exchange_ticker_price", "mcp:exchange", "Return the latest price for one symbol", sym);
    register_described_tool(reg, "mcp_exchange_klines", "mcp:exchange", "Return candlestick data", sym);
    register_described_tool(reg, "mcp_exchange_server_time", "mcp:exchange", "Return the server time in milliseconds", none);
    register_described_tool(reg, "mcp_exchange_new_order", "mcp:exchange", "Place a real order", order);
    register_described_tool(reg, "mcp_exchange_all_orders", "mcp:exchange", "Return all orders (active, canceled, filled) for a symbol", sym);
    register_described_tool(reg, "mcp_exchange_account", "mcp:exchange", "Return the account snapshot", none);

    struct { const char *query; const char *want; } top1[] = {
        { "list my active orders", "mcp_exchange_open_orders" },
        { "stop an order", "mcp_exchange_cancel_order" },
        { "what are the fees I pay", "mcp_exchange_commission_rate" },
        { "latency check", "mcp_exchange_ping" },
        { "which pairs can I trade", "mcp_exchange_exchange_info" },

        { "ticker_price", "mcp_exchange_ticker_price" },
        { "klines", "mcp_exchange_klines" },
    };
    for (size_t i = 0; i < sizeof(top1) / sizeof(top1[0]); i++) {
        cJSON *resp = tool_search_response(run, reg, top1[i].query, 1);
        ASSERT_TRUE(resp != NULL);
        ASSERT_TRUE(strcmp(loaded_name_at(resp, 0), top1[i].want) == 0);
        cJSON_Delete(resp);
    }

    {
        cJSON *resp = tool_search_response(run, reg, "liquidity at each price level", 3);
        ASSERT_TRUE(resp != NULL);
        ASSERT_TRUE(loaded_has(resp, "mcp_exchange_depth"));
        cJSON_Delete(resp);
    }

    cJSON *resp = tool_search_response(run, reg, "zxqvb plorf", 3);
    ASSERT_TRUE(resp != NULL);
    cJSON *count = cJSON_GetObjectItemCaseSensitive(resp, "loaded_count");
    ASSERT_TRUE(cJSON_IsNumber(count) && count->valueint == 0);
    cJSON_Delete(resp);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static int suggest_name_count(const char *list) {
    if (!list || !*list) return 0;
    int n = 1;
    for (const char *p = list; *p; p++) {
        if (*p == ',') n++;
    }
    return n;
}

TEST(tool_suggest_ranks_the_closest_mcp_names_and_loads_nothing) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "check the price on the exchange");
    hola_tool_registry_t *reg = make_registry();

    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    static const char *sym = "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\",\"description\":\"trading pair such as BTCUSDT\"}}}";
    static const char *none = "{\"type\":\"object\",\"properties\":{}}";
    register_described_tool(reg, "mcp_exchange_ticker_price", "mcp:exchange", "latest price for a symbol", sym);
    register_described_tool(reg, "mcp_exchange_ticker_24h", "mcp:exchange", "24 hour rolling window price change statistics", sym);
    register_described_tool(reg, "mcp_exchange_new_order", "mcp:exchange", "place a new spot or futures order", sym);
    register_described_tool(reg, "mcp_exchange_order_book", "mcp:exchange", "current bids and asks depth for a market", sym);
    register_described_tool(reg, "mcp_exchange_wallet_balance", "mcp:exchange", "show balances across wallets", none);
    register_described_tool(reg, "mcp_exchange_open_orders", "mcp:exchange", "list currently open orders", none);
    register_described_tool(reg, "mcp_exchange_klines", "mcp:exchange", "candlestick chart history with open high low close", sym);
    register_described_tool(reg, "mcp_exchange_server_time", "mcp:exchange", "exchange server time", none);
    register_described_tool(reg, "mcp_exchange_funding_rate", "mcp:exchange", "current and historical perpetual funding rate", sym);
    register_described_tool(reg, "mcp_exchange_withdraw", "mcp:exchange", "withdraw crypto to an external address", sym);

    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    cJSON_Delete(tools);
    ASSERT_TRUE(hola_convergence_tool_search_enabled(run));

    static const char *names[] = {
        "read_file", "mcp_exchange_ticker_price", "mcp_exchange_ticker_24h",
        "mcp_exchange_new_order", "mcp_exchange_withdraw",
    };
    const size_t n_names = sizeof(names) / sizeof(names[0]);
    bool before[sizeof(names) / sizeof(names[0])];
    for (size_t i = 0; i < n_names; i++)
        before[i] = hola_convergence_tool_is_loaded(run, names[i]);

    char *s = hola_convergence_tool_suggest(run, reg, NULL, NULL,
                                            "mcp_exchange_tikcer_price", 3);
    ASSERT_NOT_NULL(s);
    ASSERT_TRUE(strncmp(s, "mcp_exchange_ticker_price,", 26) == 0 ||
                strcmp(s, "mcp_exchange_ticker_price") == 0);
    ASSERT_EQ(suggest_name_count(s), 3);
    ASSERT_TRUE(strstr(s, "read_file") == NULL);
    free(s);

    s = hola_convergence_tool_suggest(run, reg, NULL, NULL,
                                      "mcp_exchange_tikcer_price", 1);
    ASSERT_NOT_NULL(s);
    ASSERT_STREQ(s, "mcp_exchange_ticker_price");
    free(s);

    s = hola_convergence_tool_suggest(run, reg, NULL, NULL,
                                      "mcp_exchange_tikcer_price", 50);
    ASSERT_NOT_NULL(s);
    ASSERT_TRUE(suggest_name_count(s) <= 5);
    free(s);

    s = hola_convergence_tool_suggest(run, reg, NULL, NULL, "mcp_qwxzv_bbnm", 3);
    ASSERT_NULL(s);

    for (size_t i = 0; i < n_names; i++)
        ASSERT_EQ(hola_convergence_tool_is_loaded(run, names[i]), before[i]);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(mcp_deferral_has_an_off_switch_and_a_threshold) {
    unsetenv("HOLA_TOOL_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->convergence_policy.dynamic_tool_filtering = false;
    cfg->convergence_policy.max_visible_tools = 0;

    setenv("HOLA_MCP_DEFER", "0", 1);
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 5, 30);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_FALSE(hola_convergence_tool_search_enabled(run));
    ASSERT_EQ(cJSON_GetArraySize(tools), 35);
    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    setenv("HOLA_MCP_DEFER", "1", 1);

    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    reg = make_registry();
    add_mcp_fixture(reg, 5, 6);
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_FALSE(hola_convergence_tool_search_enabled(run));
    ASSERT_EQ(cJSON_GetArraySize(tools), 11);
    cJSON_Delete(tools);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

static void usage_call_mcp(hola_convergence_run_t *run, hola_tool_registry_t *reg,
                           const char *name, int times, bool ok) {
    const hola_tool_entry_t *entry = hola_tool_registry_lookup(reg, name);
    for (int i = 0; i < times; i++) {
        hola_tool_result_t *r = ok ? hola_tool_result_new_success("ok")
                                   : hola_tool_result_new_error("failed", 1);
        hola_convergence_after_tool(run, entry, r, NULL);
        hola_tool_result_free(r);
    }
}

static int usage_file_count(const char *root, const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/.hola/mcp_usage.json", root);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    cJSON *doc = cJSON_Parse(buf);
    if (!doc) return -2;
    cJSON *row = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(doc, "tools"), name);
    int count = cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(row, "count"))
        ? cJSON_GetObjectItemCaseSensitive(row, "count")->valueint : -3;
    cJSON_Delete(doc);
    return count;
}

static void remove_tree(const char *dir) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    (void)system(cmd);
}

static hola_agent_config_t *usage_config(const char *root) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->project_root = strdup(root);
    cfg->convergence_policy.dynamic_tool_filtering = false;
    return cfg;
}

TEST(mcp_usage_seeds_the_next_run_of_the_same_project) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_MCP_SEED");
    unsetenv("HOLA_MCP_SEED_MIN");
    char dir[] = "/tmp/hola-mcp-usage-XXXXXX";
    ASSERT_TRUE(mkdtemp(dir) != NULL);
    char hola_dir[512];
    snprintf(hola_dir, sizeof(hola_dir), "%s/.hola", dir);
    ASSERT_EQ(mkdir(hola_dir, 0700), 0);

    hola_agent_config_t *cfg = usage_config(dir);
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 5, 30);
    usage_call_mcp(run, reg, "mcp_exchange_op_05", 3, true);
    usage_call_mcp(run, reg, "mcp_exchange_op_06", 1, false);
    hola_convergence_run_free(run);
    ASSERT_EQ(usage_file_count(dir, "mcp_exchange_op_05"), 3);
    ASSERT_EQ(usage_file_count(dir, "mcp_exchange_op_06"), 1);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_agent_config_free(cfg);

    cfg = usage_config(dir);
    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    reg = make_registry();
    add_mcp_fixture(reg, 5, 30);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 7);
    ASSERT_TRUE(tools_contain(tools, "mcp_exchange_op_05"));
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_06"));
    ASSERT_TRUE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_05"));
    ASSERT_FALSE(hola_convergence_tool_is_loaded(run, "mcp_exchange_op_06"));
    cJSON_Delete(tools);
    hola_convergence_run_free(run);

    setenv("HOLA_MCP_SEED", "0", 1);
    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 6);
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_05"));
    cJSON_Delete(tools);
    hola_convergence_run_free(run);
    unsetenv("HOLA_MCP_SEED");

    setenv("HOLA_MCP_SEED_MIN", "4", 1);
    run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_05"));
    cJSON_Delete(tools);
    hola_convergence_run_free(run);
    unsetenv("HOLA_MCP_SEED_MIN");

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_agent_config_free(cfg);
    remove_tree(dir);
}

TEST(mcp_usage_without_hola_dir_writes_nothing) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char dir[] = "/tmp/hola-mcp-usage-XXXXXX";
    ASSERT_TRUE(mkdtemp(dir) != NULL);

    hola_agent_config_t *cfg = usage_config(dir);
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 5, 30);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 6);
    cJSON_Delete(tools);
    usage_call_mcp(run, reg, "mcp_exchange_op_05", 3, true);
    hola_convergence_run_free(run);

    char path[512];
    struct stat st;
    snprintf(path, sizeof(path), "%s/.hola", dir);
    ASSERT_FALSE(stat(path, &st) == 0);
    snprintf(path, sizeof(path), "%s/.hola/mcp_usage.json", dir);
    ASSERT_FALSE(stat(path, &st) == 0);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_agent_config_free(cfg);
    remove_tree(dir);
}

TEST(mcp_usage_corrupt_file_is_ignored) {
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_MCP_DEFER", "1", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char dir[] = "/tmp/hola-mcp-usage-XXXXXX";
    ASSERT_TRUE(mkdtemp(dir) != NULL);
    char path[512];
    snprintf(path, sizeof(path), "%s/.hola", dir);
    ASSERT_EQ(mkdir(path, 0700), 0);
    snprintf(path, sizeof(path), "%s/.hola/mcp_usage.json", dir);
    FILE *f = fopen(path, "w");
    ASSERT_TRUE(f != NULL);
    fputs("{\"version\":1,\"tools\":{\"mcp_exchange_op_05\":{\"count\":", f);
    fclose(f);

    hola_agent_config_t *cfg = usage_config(dir);
    hola_convergence_run_t *run = hola_convergence_run_start(&cfg->convergence_policy, cfg, "inspect files");
    hola_tool_registry_t *reg = make_registry();
    add_mcp_fixture(reg, 5, 30);
    cJSON *tools = hola_convergence_build_tools(run, reg, NULL, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 6);
    ASSERT_FALSE(tools_contain(tools, "mcp_exchange_op_05"));
    cJSON_Delete(tools);

    usage_call_mcp(run, reg, "mcp_exchange_op_05", 1, true);
    hola_convergence_run_free(run);
    ASSERT_EQ(usage_file_count(dir, "mcp_exchange_op_05"), 1);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_agent_config_free(cfg);
    remove_tree(dir);
}

TEST(overlapping_file_ranges_nudge_then_stop_until_new_lines_arrive) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "implement the chart");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "run_command", "exec", HOLA_TOOL_EFFECT_SHELL_EXEC, true, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "read_file");
    const hola_tool_entry_t *shell = hola_tool_registry_lookup(reg, "run_command");
    cJSON *args = cJSON_Parse("{\"path\":\"src/App.jsx\"}");
    const char *ranges[] = {"1-200", "201-400", "100-300"};
    for (int i = 0; i < 3; i++) {
        char text[128];
        snprintf(text, sizeof(text), "=== src/App.jsx (lines %s; bytes 0-1) ===\ncontent", ranges[i]);
        hola_tool_result_t *r = hola_tool_result_new_success(text);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
    }
    for (int i = 0; i < 3; i++) {
        hola_tool_result_t *r = hola_tool_result_new_success(
            "=== src/App.jsx (lines 100-300; bytes 0-1) ===\ncontent");
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
    }
    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    ASSERT_TRUE(strstr(nudge, "already") != NULL);
    free(nudge);
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    hola_tool_result_t *shell_result = hola_tool_result_new_success("build succeeded");
    hola_convergence_after_tool(run, shell, shell_result, NULL);
    hola_tool_result_free(shell_result);

    hola_tool_result_t *fresh = hola_tool_result_new_success(
        "=== src/App.jsx (lines 401-500; bytes 0-1) ===\nnew lines");
    hola_convergence_after_tool(run, reader, fresh, args);
    hola_tool_result_free(fresh);
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    for (int i = 0; i < 7; i++) {
        hola_tool_result_t *r = hola_tool_result_new_success(
            "=== src/App.jsx (lines 100-300; bytes 0-1) ===\ncontent");
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        if (i == 3) { nudge = hola_convergence_decide_nudge(run, NULL); free(nudge); }
    }
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));

    cJSON_Delete(args);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(interleaved_novel_ranges_cannot_hide_redundant_reads) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the chart error");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "read_file", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "read_file");
    cJSON *args = cJSON_Parse("{\"path\":\"src/ChartPanel.jsx\"}");
    const char *covered =
        "=== src/ChartPanel.jsx (lines 1-100; bytes 0-1) ===\nold lines";
    hola_tool_result_t *r = hola_tool_result_new_success(covered);
    hola_convergence_after_tool(run, reader, r, args);
    hola_tool_result_free(r);

    for (unsigned i = 0; i < 4; i++) {
        r = hola_tool_result_new_success(covered);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        char text[128];
        snprintf(text, sizeof(text),
                 "=== src/ChartPanel.jsx (lines %u-%u; bytes 0-1) ===\nnew lines",
                 101 + i * 100, 200 + i * 100);
        r = hola_tool_result_new_success(text);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
    }
    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    ASSERT_TRUE(strstr(nudge, "already") != NULL);
    free(nudge);
    const char *reason = NULL;
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    for (unsigned i = 0; i < 3; i++) {
        char text[128];
        snprintf(text, sizeof(text),
                 "=== src/ChartPanel.jsx (lines %u-%u; bytes 0-1) ===\nnew lines",
                 501 + i * 100, 600 + i * 100);
        r = hola_tool_result_new_success(text);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        r = hola_tool_result_new_success(covered);
        hola_convergence_after_tool(run, reader, r, args);
        hola_tool_result_free(r);
        ASSERT_EQ(hola_convergence_should_stop(run, &reason), i == 2);
    }

    cJSON_Delete(args);
    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(plan_complete_caps_read_only_calls_then_stops) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    register_tool(reg, "editor", "fs", HOLA_TOOL_EFFECT_PROJECT_WRITE, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const hola_tool_entry_t *editor = hola_tool_registry_lookup(reg, "editor");
    const char *reason = NULL;
    char argbuf[64];

    hola_convergence_set_plan_complete(run, true);
    cJSON *w = cJSON_Parse("{\"path\":\"/src\"}");
    hola_tool_result_t *rw = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, editor, rw, w);
    hola_tool_result_free(rw); cJSON_Delete(w);

    for (int i = 0; i < 2; i++) {
        snprintf(argbuf, sizeof(argbuf), "{\"path\":\"/a%d\"}", i);
        cJSON *a = cJSON_Parse(argbuf);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, a);
        hola_tool_result_free(r); cJSON_Delete(a);
    }
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *none = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(none == NULL);
    free(none);

    cJSON *a3 = cJSON_Parse("{\"path\":\"/a2\"}");
    hola_tool_result_t *r3 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, r3, a3);
    hola_tool_result_free(r3); cJSON_Delete(a3);

    char *nudge = hola_convergence_decide_nudge(run, NULL);
    ASSERT_NOT_NULL(nudge);
    ASSERT_TRUE(strstr(nudge, "plan task is done") != NULL);
    free(nudge);

    char *again = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(again == NULL || strstr(again, "plan task is done") == NULL);
    free(again);
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));

    cJSON *a4 = cJSON_Parse("{\"path\":\"/a3\"}");
    hola_tool_result_t *r4 = dummy_handler(NULL, NULL, NULL, NULL);
    hola_convergence_after_tool(run, reader, r4, a4);
    hola_tool_result_free(r4); cJSON_Delete(a4);
    ASSERT_TRUE(hola_convergence_should_stop(run, &reason));
    ASSERT_TRUE(strstr(reason, "every plan task") != NULL);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

TEST(open_plan_read_run_keeps_the_normal_budget) {

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_convergence_run_t *run = hola_convergence_run_start(
        &cfg->convergence_policy, cfg, "fix the bug");
    hola_tool_registry_t *reg = make_registry();
    register_tool(reg, "reader", "fs", HOLA_TOOL_EFFECT_READ, false, false);
    const hola_tool_entry_t *reader = hola_tool_registry_lookup(reg, "reader");
    const char *reason = NULL;
    char argbuf[64];

    hola_convergence_set_plan_complete(run, false);
    for (int i = 0; i < 5; i++) {
        snprintf(argbuf, sizeof(argbuf), "{\"path\":\"/b%d\"}", i);
        cJSON *a = cJSON_Parse(argbuf);
        hola_tool_result_t *r = dummy_handler(NULL, NULL, NULL, NULL);
        hola_convergence_after_tool(run, reader, r, a);
        hola_tool_result_free(r); cJSON_Delete(a);
    }
    ASSERT_FALSE(hola_convergence_should_stop(run, &reason));
    char *n = hola_convergence_decide_nudge(run, NULL);
    ASSERT_TRUE(n == NULL || strstr(n, "plan task is done") == NULL);
    free(n);

    hola_tool_registry_destroy(reg);
    free(reg);
    hola_convergence_run_free(run);
    hola_agent_config_free(cfg);
}

int main(void) {
    RUN_TEST(runtime_verification_rejects_build_evidence);
    RUN_TEST(policy_defaults_are_light);
    RUN_TEST(policy_from_json_parses_all_fields);
    RUN_TEST(phase_guessing);
    RUN_TEST(reply_wording_is_never_nudged);
    RUN_TEST(empty_response_gets_nudge);
    RUN_TEST(tool_progress_and_completion_tracking);
    RUN_TEST(verification_phase_closes_and_reopens);
    RUN_TEST(skill_write_does_not_complete_project_task);
    RUN_TEST(success_no_change_does_not_count_as_progress_or_completion);
    RUN_TEST(unknown_effect_tool_does_not_mask_a_spin_loop);
    RUN_TEST(long_distinct_read_run_without_output_is_nudged_then_stopped);
    RUN_TEST(plan_bookkeeping_does_not_reset_the_no_output_budget);
    RUN_TEST(read_only_question_gets_a_finite_no_output_budget);
    RUN_TEST(novel_reads_after_loop_nudges_escalate_to_stop);
    RUN_TEST(plan_done_nudge_is_not_rearmed_by_plan_tools);
    RUN_TEST(progress_action_resets_long_read_budget);
    RUN_TEST(shell_exploration_counts_toward_the_no_output_budget);
    RUN_TEST(distinct_reads_are_productive_exploration);
    RUN_TEST(alternating_recent_reads_are_detected_as_a_cycle);
    RUN_TEST(progress_clears_old_exploration_cycle);
    RUN_TEST(capped_selection_keeps_tool_families_together);
    RUN_TEST(capped_selection_keeps_pinned_toolsets);
    RUN_TEST(convergence_off_never_nudges_or_stops);
    RUN_TEST(convergence_off_sends_every_tool);
    RUN_TEST(routed_window_only_grows_and_keeps_core_tools);
    RUN_TEST(agent_loop_env_defaults_keep_explicit_settings);
    RUN_TEST(dynamic_tool_filtering_ranks_by_phase);
    RUN_TEST(stable_tool_selection_preserves_wire_schema_across_phases);
    RUN_TEST(schema_repair_keeps_nudging_past_max_attempts);
    RUN_TEST(schema_repair_off_gives_no_nudge);
    RUN_TEST(path_drift_detection);
    RUN_TEST(read_only_negations_and_whole_words_classify_requests);
    RUN_TEST(negated_fix_is_read_only_not_act);
    RUN_TEST(task_intent_prefers_matching_toolset);
    RUN_TEST(large_registry_uses_deferred_tool_search_even_without_dynamic_filtering);
    RUN_TEST(tool_search_lists_mcp_servers_and_bounds_loaded_window);
    RUN_TEST(used_searched_tool_keeps_its_lease);
    RUN_TEST(deferred_exact_tool_can_be_auto_loaded);
    RUN_TEST(large_registry_keeps_full_catalog_visible_by_default);
    RUN_TEST(tool_search_can_be_disabled_for_legacy_compatibility);
    RUN_TEST(mcp_window_only_grows_and_carries_to_the_next_run);
    RUN_TEST(mcp_tools_are_deferred_by_default_and_builtins_stay);
    RUN_TEST(tool_search_points_to_loaded_builtin_matches);
    RUN_TEST(mcp_deferral_has_an_off_switch_and_a_threshold);
    RUN_TEST(mcp_usage_seeds_the_next_run_of_the_same_project);
    RUN_TEST(mcp_usage_without_hola_dir_writes_nothing);
    RUN_TEST(mcp_usage_corrupt_file_is_ignored);
    RUN_TEST(tool_cards_rank_mcp_tools_by_description_and_parameters);
    RUN_TEST(query_expansion_finds_plain_language_mcp_tools);
    RUN_TEST(tool_suggest_ranks_the_closest_mcp_names_and_loads_nothing);
    RUN_TEST(overlapping_file_ranges_nudge_then_stop_until_new_lines_arrive);
    RUN_TEST(interleaved_novel_ranges_cannot_hide_redundant_reads);
    RUN_TEST(plan_complete_caps_read_only_calls_then_stops);
    RUN_TEST(open_plan_read_run_keeps_the_normal_budget);
    return REPORT();
}
