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

#include "hola/hola.h"
#include "hola/subagent.h"
#include "hola/profile.h"
#include "test_framework.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { int calls; const char *tool; const char *args; const char *final; } script_t;

static int script_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                       const cJSON *tools, float temperature, unsigned max_tokens,
                       hola_response_t **out) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    script_t *st = (script_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (st->calls == 0 && st->tool) {
        r->finish_reason = strdup("tool_calls");
        cJSON *a = cJSON_Parse(st->args);
        r->tools = hola_tool_call_new("c1", st->tool, a);
        cJSON_Delete(a);
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup(st->final);
    }
    r->prompt_tokens = 100;
    r->completion_tokens = 10;
    st->calls++;
    *out = r;
    return 0;
}
static int script_stream(hola_provider_t *p, const char *m, const hola_message_t *ms, const cJSON *t,
                         float te, unsigned mt, hola_response_t **o,
                         void (*d)(const char *, void *), void (*re)(const char *, void *), void *ud) {
    (void)d; (void)re; (void)ud;
    return script_chat(p, m, ms, t, te, mt, o);
}
static void script_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->provider_name); free(p->model); free(p->api_key); free(p);
}
static long st200(const hola_provider_t *p) { (void)p; return 200; }
static const char *st_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_scripted(script_t *st, const char *model) {
    static const hola_provider_vtable_t vt = {
        .chat = script_chat, .chat_stream = script_stream, .destroy = script_destroy,
        .last_http_status = st200, .last_error = st_err
    };
    hola_provider_t *p = calloc(1, sizeof(*p));
    p->vt = &vt;
    p->provider_name = strdup("mock");
    p->model = strdup(model);
    p->base_url = (char *)st;
    return p;
}

static int g_writes;
static char g_last_write_path[256];

static hola_tool_result_t *tool_write(const char *n, const cJSON *a, const char *t, void *u) {
    (void)n; (void)t; (void)u;
    cJSON *p = cJSON_GetObjectItemCaseSensitive(a, "path");
    snprintf(g_last_write_path, sizeof(g_last_write_path), "%s", cJSON_IsString(p) ? p->valuestring : "?");
    g_writes++;
    return hola_tool_result_new_success("ok");
}

static char *g_master_saw;
static script_t g_worker_script;
static char g_worker_model_seen[64];
static bool g_worker_plan_off;

static hola_provider_t *worker_factory(const hola_agent_config_t *cfg, void *ud) {
    (void)ud;
    snprintf(g_worker_model_seen, sizeof(g_worker_model_seen), "%s", cfg->model ? cfg->model : "");
    bool plan_disabled = false;
    for (char **t = cfg->disabled_toolsets; t && *t; t++)
        if (strcmp(*t, "plan") == 0) plan_disabled = true;
    g_worker_plan_off = plan_disabled && !cfg->auto_plan && !cfg->include_active_plan;
    g_worker_script = (script_t){ .tool = "write_file",
                                  .args = "{\"path\":\"calc.py\",\"content\":\"x\"}",
                                  .final = "FINAL_RESPONSE: CHANGED: calc.py added mul\nVERIFIED: none\nNOT DONE: none" };
    return make_scripted(&g_worker_script, cfg->model ? cfg->model : "?");
}

static hola_tool_result_t *tool_delegate(const char *n, const cJSON *a, const char *t, void *u) {
    (void)n; (void)t; (void)u;
    const hola_subagent_parent_t *parent = hola_subagent_parent();
    hola_subagent_request_t req = {0};
    cJSON *task = cJSON_GetObjectItemCaseSensitive(a, "task");
    req.task = cJSON_IsString(task) ? task->valuestring : NULL;
    hola_subagent_result_t res;
    if (hola_subagent_run(parent, &req, &res) != 0) {
        hola_tool_result_t *r = hola_tool_result_new_error(res.error ? res.error : "delegate failed", 0);
        hola_subagent_result_free(&res);
        return r;
    }
    char *json = hola_subagent_result_to_json(&res);
    free(g_master_saw);
    g_master_saw = strdup(json);
    hola_tool_result_t *r = hola_tool_result_new_success(json);
    free(json);
    hola_subagent_result_free(&res);
    return r;
}

static bool always(void) { return true; }

static void register_tools(hola_tool_registry_t *reg) {
    cJSON *wp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"content\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "w", .parameters = wp };
    hola_tool_registry_register(reg, "write_file", "edit", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_LOW, false, false, true),
        tool_write, always, false, "w", 0);
    cJSON_Delete(wp);
    cJSON *dp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"task\":{\"type\":\"string\"}},\"required\":[\"task\"]}");
    hola_tool_schema_t ds = { .name = "delegate", .description = "d", .parameters = dp };
    hola_tool_registry_register(reg, "delegate", "delegate", &ds,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_LOW, false, false, true),
        tool_delegate, always, false, "d", 0);
    cJSON_Delete(dp);
}

static char g_home[256];

static void write_profiles(void) {
    snprintf(g_home, sizeof(g_home), "/tmp/hola-subagent-test-%d", (int)getpid());
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/.hola", g_home);
    char cmd[400];
    snprintf(cmd, sizeof(cmd), "mkdir -p %s", dir);
    ASSERT_EQ(system(cmd), 0);
    char path[320];
    snprintf(path, sizeof(path), "%s/profiles.json", dir);
    FILE *f = fopen(path, "w");
    ASSERT_NOT_NULL(f);
    fputs("{\"profiles\":{"
          "\"master\":{\"model\":\"big\",\"workers\":[\"cheap\"],\"delegate\":{\"max_turns\":6,\"max_tokens\":5000}},"
          "\"cheap\":{\"model\":\"small\",\"base_url\":\"http://worker.local/v1\",\"role\":\"worker\"}"
          "}}", f);
    fclose(f);
    setenv("HOME", g_home, 1);
}

TEST(profile_parses_delegation_fields) {
    write_profiles();
    hola_profile_t p = {0};
    ASSERT_EQ(hola_profile_load("master", NULL, &p), 0);
    ASSERT_NOT_NULL(p.workers);
    ASSERT_STREQ(p.workers[0], "cheap");
    ASSERT_TRUE(p.workers[1] == NULL);
    ASSERT_EQ(p.delegate_max_turns, 6);
    ASSERT_EQ(p.delegate_max_tokens, 5000);
    hola_profile_free(&p);

    ASSERT_EQ(hola_profile_load("cheap", NULL, &p), 0);
    ASSERT_STREQ(p.role, "worker");
    ASSERT_TRUE(p.workers == NULL);
    hola_profile_free(&p);
}

TEST(apply_ex_does_not_touch_env) {
    write_profiles();
    unsetenv("HOLA_MODEL");
    setenv("OPENAI_BASE_URL", "http://master.local/v1", 1);
    hola_profile_t p = {0};
    ASSERT_EQ(hola_profile_load("cheap", NULL, &p), 0);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_profile_apply_to_config_ex(&p, cfg, false);
    ASSERT_STREQ(cfg->model, "small");
    ASSERT_STREQ(cfg->base_url, "http://worker.local/v1");
    ASSERT_TRUE(getenv("HOLA_MODEL") == NULL);
    ASSERT_STREQ(getenv("OPENAI_BASE_URL"), "http://master.local/v1");
    hola_agent_config_free(cfg);
    hola_profile_free(&p);
}

TEST(master_delegates_and_sees_only_report) {
    write_profiles();
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tools(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->skip_context_files = true;
    free(cfg->system_prompt);
    cfg->system_prompt = strdup("You are the master.");
    free(cfg->session_source);
    cfg->session_source = strdup("test");
    hola_profile_t mp = {0};
    ASSERT_EQ(hola_profile_load("master", NULL, &mp), 0);
    hola_profile_apply_to_config_ex(&mp, cfg, false);
    hola_profile_free(&mp);

    char dbp[300];
    snprintf(dbp, sizeof(dbp), "%s/t.db", g_home);
    hola_session_db_t *db = hola_session_db_open(dbp);
    ASSERT_NOT_NULL(db);

    script_t master_script = { .tool = "delegate",
                               .args = "{\"task\":\"add mul to calc.py\"}",
                               .final = "FINAL_RESPONSE: delegated and validated" };
    hola_provider_t *mprov = make_scripted(&master_script, "big");
    hola_agent_t *master = hola_agent_create(cfg, &reg, mprov, db);
    ASSERT_NOT_NULL(master);

    hola_subagent_parent_t parent = {
        .cfg = hola_agent_config(master),
        .registry = &reg,
        .db = db,
        .session_id = hola_agent_session_id(master),
        .make_provider = worker_factory,
    };
    hola_subagent_set_parent(&parent);

    g_writes = 0;
    char *result = NULL;
    int rc = hola_agent_run(master, "add mul", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "delegated") != NULL);

    ASSERT_TRUE(strcmp(g_worker_model_seen, "small") == 0);
    ASSERT_TRUE(g_worker_plan_off);
    ASSERT_EQ(g_writes, 1);
    ASSERT_TRUE(strcmp(g_last_write_path, "calc.py") == 0);
    ASSERT_EQ(g_worker_script.calls, 2);

    ASSERT_NOT_NULL(g_master_saw);
    cJSON *rep = cJSON_Parse(g_master_saw);
    ASSERT_NOT_NULL(rep);
    ASSERT_STREQ(cJSON_GetObjectItem(rep, "status")->valuestring, "ok");
    ASSERT_STREQ(cJSON_GetObjectItem(rep, "worker")->valuestring, "cheap");
    ASSERT_TRUE(strstr(cJSON_GetObjectItem(rep, "report")->valuestring, "CHANGED: calc.py") != NULL);
    ASSERT_TRUE(strstr(cJSON_GetObjectItem(rep, "report")->valuestring, "FINAL_RESPONSE") == NULL);
    cJSON *files = cJSON_GetObjectItem(rep, "files");
    ASSERT_EQ(cJSON_GetArraySize(files), 1);
    ASSERT_STREQ(cJSON_GetArrayItem(files, 0)->valuestring, "calc.py");
    cJSON *usage = cJSON_GetObjectItem(rep, "usage");
    ASSERT_EQ(cJSON_GetObjectItem(usage, "prompt_tokens")->valueint, 200);
    ASSERT_EQ(cJSON_GetObjectItem(usage, "turns")->valueint, 2);
    const char *wsess = cJSON_GetObjectItem(rep, "session")->valuestring;

    int n = 0, tool_msgs = 0;
    for (const hola_message_t *m = hola_agent_messages(master); m; m = m->next) {
        n++;
        if (m->role == HOLA_ROLE_TOOL) {
            tool_msgs++;
            ASSERT_TRUE(strstr(m->content, "write_file") == NULL);
        }
    }
    ASSERT_EQ(n, 5);
    ASSERT_EQ(tool_msgs, 1);

    char *listing = hola_session_db_list_recent(db, 10);
    ASSERT_NOT_NULL(listing);
    cJSON *arr = cJSON_Parse(listing);
    bool linked = false;
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        cJSON *id = cJSON_GetObjectItem(it, "id");
        cJSON *par = cJSON_GetObjectItem(it, "parent");
        if (id && strcmp(id->valuestring, wsess) == 0 && par &&
            strcmp(par->valuestring, hola_agent_session_id(master)) == 0)
            linked = true;
    }
    ASSERT_TRUE(linked);
    cJSON_Delete(arr);
    free(listing);

    char *bysrc = hola_session_db_list_recent_by_source(db, "test:worker", 10);
    ASSERT_NOT_NULL(bysrc);
    ASSERT_TRUE(strstr(bysrc, wsess) != NULL);
    free(bysrc);

    char *digest = hola_subagent_session_digest(db, wsess, 512);
    ASSERT_NOT_NULL(digest);
    ASSERT_TRUE(strstr(digest, "-> write_file") != NULL);
    ASSERT_TRUE(strstr(digest, "## final") != NULL);
    free(digest);

    cJSON_Delete(rep);
    free(result);
    hola_subagent_set_parent(NULL);
    hola_agent_destroy(master);
    hola_provider_destroy(mprov);
    hola_session_db_close(db);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(no_workers_means_error_not_crash) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_subagent_parent_t parent = { .cfg = cfg, .registry = &reg };
    hola_subagent_request_t req = { .task = "x" };
    hola_subagent_result_t res;
    ASSERT_EQ(hola_subagent_run(&parent, &req, &res), -1);
    ASSERT_TRUE(strstr(res.error, "no worker profile") != NULL);
    hola_subagent_result_free(&res);
    ASSERT_EQ(hola_subagent_run(NULL, &req, &res), -1);
    hola_subagent_result_free(&res);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(&reg);
}

static int g_dead_factory_calls;
static int dead_chat(hola_provider_t *p, const char *m, const hola_message_t *ms, const cJSON *t,
                     float te, unsigned mt, hola_response_t **o) {
    (void)p; (void)m; (void)ms; (void)t; (void)te; (void)mt; *o = NULL; return -1;
}
static int dead_stream(hola_provider_t *p, const char *m, const hola_message_t *ms, const cJSON *t,
                       float te, unsigned mt, hola_response_t **o,
                       void (*d)(const char *, void *), void (*re)(const char *, void *), void *ud) {
    (void)d; (void)re; (void)ud; return dead_chat(p, m, ms, t, te, mt, o);
}
static long st401(const hola_provider_t *p) { (void)p; return 401; }
static const char *dead_err(const hola_provider_t *p) { (void)p; return "Could not connect to server"; }
static hola_provider_t *dead_factory(const hola_agent_config_t *cfg, void *ud) {
    (void)cfg; (void)ud;
    static const hola_provider_vtable_t vt = {
        .chat = dead_chat, .chat_stream = dead_stream, .destroy = script_destroy,
        .last_http_status = st401, .last_error = dead_err
    };
    g_dead_factory_calls++;
    hola_provider_t *p = calloc(1, sizeof(*p));
    p->vt = &vt;
    p->provider_name = strdup("mock");
    p->model = strdup("small");
    return p;
}

TEST(unreachable_worker_is_not_started_again) {
    write_profiles();
    hola_subagent_reset_unreachable();
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tools(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->skip_context_files = true;
    hola_profile_t mp = {0};
    ASSERT_EQ(hola_profile_load("master", NULL, &mp), 0);
    hola_profile_apply_to_config_ex(&mp, cfg, false);
    hola_profile_free(&mp);

    hola_subagent_parent_t parent = { .cfg = cfg, .registry = &reg, .make_provider = dead_factory };
    hola_subagent_request_t req = { .task = "fix it" };
    hola_subagent_result_t res;
    g_dead_factory_calls = 0;
    ASSERT_EQ(hola_subagent_run(&parent, &req, &res), 0);
    ASSERT_TRUE(res.rc != 0);
    ASSERT_EQ(res.prompt_tokens, 0u);
    hola_subagent_result_free(&res);
    ASSERT_EQ(g_dead_factory_calls, 1);

    ASSERT_EQ(hola_subagent_run(&parent, &req, &res), -1);
    ASSERT_TRUE(strstr(res.error, "do this work yourself") != NULL);
    ASSERT_EQ(g_dead_factory_calls, 1);
    hola_subagent_result_free(&res);

    hola_subagent_reset_unreachable();
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(&reg);
}

TEST(mode_presets) {
    ASSERT_EQ(hola_subagent_mode_parse("explore"), HOLA_SUBAGENT_MODE_EXPLORE);
    ASSERT_EQ(hola_subagent_mode_parse("test"), HOLA_SUBAGENT_MODE_TEST);
    ASSERT_EQ(hola_subagent_mode_parse(NULL), HOLA_SUBAGENT_MODE_EDIT);
    ASSERT_EQ(hola_subagent_mode_parse("bogus"), HOLA_SUBAGENT_MODE_EDIT);
    ASSERT_STREQ(hola_subagent_mode_name(HOLA_SUBAGENT_MODE_TEST), "test");
}

TEST(budget_stop_is_a_clean_report) {
    write_profiles();
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tools(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->skip_context_files = true;
    free(cfg->system_prompt);
    cfg->system_prompt = strdup("master");
    hola_profile_t mp = {0};
    ASSERT_EQ(hola_profile_load("master", NULL, &mp), 0);
    hola_profile_apply_to_config_ex(&mp, cfg, false);
    hola_profile_free(&mp);

    hola_subagent_parent_t parent = { .cfg = cfg, .registry = &reg, .make_provider = worker_factory };

    hola_subagent_request_t req = { .task = "add mul", .max_tokens = 100 };
    hola_subagent_result_t res;
    ASSERT_EQ(hola_subagent_run(&parent, &req, &res), 0);
    ASSERT_EQ(res.rc, 0);
    ASSERT_TRUE(res.budget_exhausted);
    ASSERT_TRUE(res.error == NULL);
    ASSERT_TRUE(strstr(res.summary, "token budget of 100 exhausted") != NULL);
    ASSERT_TRUE(strstr(res.summary, "aborted") == NULL);
    ASSERT_EQ(res.turns, 1);
    ASSERT_EQ(g_worker_script.calls, 1);
    char *js = hola_subagent_result_to_json(&res);
    ASSERT_TRUE(strstr(js, "\"status\":\"budget_exhausted\"") != NULL);
    free(js);
    hola_subagent_result_free(&res);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(&reg);
}

TEST(edit_worker_touching_nothing_is_not_ok) {

    hola_subagent_result_t res = {0};
    res.mode = HOLA_SUBAGENT_MODE_EDIT;
    res.summary = strdup("Done! I added multiply() to both files.");
    char *js = hola_subagent_result_to_json(&res);
    ASSERT_TRUE(strstr(js, "\"status\":\"no_changes\"") != NULL);
    free(js);

    res.files_touched = calloc(2, sizeof(char *));
    res.files_touched[0] = strdup("mathutil.c");
    js = hola_subagent_result_to_json(&res);
    ASSERT_TRUE(strstr(js, "\"status\":\"ok\"") != NULL);
    free(js);

    free(res.files_touched[0]);
    res.files_touched[0] = NULL;
    res.mode = HOLA_SUBAGENT_MODE_EXPLORE;
    js = hola_subagent_result_to_json(&res);
    ASSERT_TRUE(strstr(js, "\"status\":\"ok\"") != NULL);
    free(js);
    hola_subagent_result_free(&res);
}

TEST(builtin_codex_profile_merges_workers) {

    write_profiles();
    char path[320];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", g_home);
    FILE *f = fopen(path, "w");
    ASSERT_NOT_NULL(f);
    fputs("{\"profiles\":{\"codex\":{\"workers\":[\"cheap\"],\"delegate\":{\"max_turns\":7}},"
          "\"cheap\":{\"model\":\"small\"}}}", f);
    fclose(f);
    const char *real_home = getenv("HOLA_TEST_REAL_HOME");
    if (!real_home) return;
    char auth[512];
    snprintf(auth, sizeof(auth), "%s/.codex/auth.json", real_home);
    if (access(auth, R_OK) != 0) return;

    char link[320];
    snprintf(link, sizeof(link), "%s/.codex", g_home);
    char target[512];
    snprintf(target, sizeof(target), "%s/.codex", real_home);
    if (symlink(target, link) != 0) return;
    hola_profile_t p = {0};
    ASSERT_EQ(hola_profile_load("codex", NULL, &p), 0);
    ASSERT_NOT_NULL(p.workers);
    ASSERT_TRUE(strcmp(p.workers[0], "cheap") == 0);
    ASSERT_EQ(p.delegate_max_turns, 7);
    hola_profile_free(&p);
}

int main(void) {
    RUN_TEST(profile_parses_delegation_fields);
    RUN_TEST(apply_ex_does_not_touch_env);
    RUN_TEST(master_delegates_and_sees_only_report);
    RUN_TEST(no_workers_means_error_not_crash);
    RUN_TEST(mode_presets);
    RUN_TEST(unreachable_worker_is_not_started_again);
    RUN_TEST(budget_stop_is_a_clean_report);
    RUN_TEST(edit_worker_touching_nothing_is_not_ok);
    RUN_TEST(builtin_codex_profile_merges_workers);
    if (g_home[0]) {
        char cmd[300];
        snprintf(cmd, sizeof(cmd), "rm -rf %s", g_home);
        if (system(cmd)) {}
    }
    return REPORT();
}
