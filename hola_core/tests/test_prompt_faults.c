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
#include "test_framework.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static sqlite3 *open_raw(const char *path) {
    sqlite3 *raw = NULL;
    int rc = sqlite3_open(path, &raw);
    ASSERT_EQ(rc, SQLITE_OK);
    return raw;
}

TEST(token_estimator_underestimates_code) {

    char code[2048];
    size_t i = 0;
    while (i < sizeof(code) - 64) {
        int n = snprintf(code + i, sizeof(code) - i, "{\"k\":%zu},", i);
        if (n <= 0 || (size_t)n >= sizeof(code) - i) break;
        i += n;
    }
    code[i] = '\0';

    unsigned est = hola_estimate_tokens(code);
    size_t len = strlen(code);
    unsigned better_code_heuristic = (unsigned)(len / 3);

    ASSERT_TRUE(est < better_code_heuristic);
}

static char *mktmpdir(void) {
    char template_path[] = "/tmp/hola_prompt_fault_XXXXXX";
    return strdup(mkdtemp(template_path));
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    ASSERT_NOT_NULL(f);
    fprintf(f, "%s", text);
    fclose(f);
}

TEST(context_files_first_match_wins) {

    char *dir = mktmpdir();

    char path_agents[4096];
    char path_cursor[4096];
    snprintf(path_agents, sizeof(path_agents), "%s/AGENTS.md", dir);
    snprintf(path_cursor, sizeof(path_cursor), "%s/.cursorrules", dir);
    write_file(path_agents, "AGENTS content");
    write_file(path_cursor, "CURSOR content");

    char *ctx = hola_prompt_build_context_files(dir, true);
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(strstr(ctx, "AGENTS content") != NULL);
    ASSERT_TRUE(strstr(ctx, "CURSOR content") == NULL);
    free(ctx);

    unlink(path_agents);
    ctx = hola_prompt_build_context_files(dir, true);
    ASSERT_NOT_NULL(ctx);
    ASSERT_TRUE(strstr(ctx, "CURSOR content") != NULL);
    ASSERT_TRUE(strstr(ctx, "AGENTS content") == NULL);
    free(ctx);

    unlink(path_cursor);
    rmdir(dir);
    free(dir);
}

typedef struct {
    char captured_system[256];
} capture_mock_state_t;

static int capture_mock_chat(hola_provider_t *p,
                             const char *model,
                             const hola_message_t *messages,
                             const cJSON *tools,
                             float temperature,
                             unsigned max_tokens,
                             hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    capture_mock_state_t *st = (capture_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    if (st->captured_system[0] == '\0') {
        for (const hola_message_t *m = messages; m; m = m->next) {
            if (m->role == HOLA_ROLE_SYSTEM && m->content) {
                snprintf(st->captured_system, sizeof(st->captured_system),
                         "%s", m->content);
                break;
            }
        }
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("Done.");
    *out_resp = r;
    return 0;
}

static int capture_mock_chat_stream(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp,
                                    void (*on_delta)(const char *, void *),
                                    void (*on_reasoning)(const char *, void *),
                                    void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return capture_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void capture_mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->base_url);
    free(p->provider_name);
    free(p->model);
    free(p->api_key);
    free(p);
}

static long capture_mock_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *capture_mock_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_capture_mock_provider(void) {
    static const hola_provider_vtable_t vt = {
        .chat = capture_mock_chat,
        .chat_stream = capture_mock_chat_stream,
        .destroy = capture_mock_destroy,
        .last_http_status = capture_mock_status,
        .last_error = capture_mock_err,
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    capture_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(continue_restores_system_prompt) {

    char template_path[] = "/tmp/hola_continue_fault_XXXXXX";
    int fd = mkstemp(template_path);
    close(fd);

    hola_session_db_t *db = hola_session_db_open(template_path);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg1 = hola_agent_config_default();
    free(cfg1->system_prompt);
    cfg1->system_prompt = strdup("fresh prompt");
    cfg1->skip_context_files = true;

    hola_provider_t *prov1 = hola_provider_create("mock", "mock-model",
                                                    NULL, NULL, NULL);
    ASSERT_NOT_NULL(prov1);

    hola_agent_t *agent1 = hola_agent_create(cfg1, &reg, prov1, db);
    ASSERT_NOT_NULL(agent1);
    const char *id1_tmp = hola_agent_session_id(agent1);
    ASSERT_NOT_NULL(id1_tmp);
    char id1[128];
    snprintf(id1, sizeof(id1), "%s", id1_tmp);

    hola_message_t *um = hola_message_new(HOLA_ROLE_USER, "hello");
    hola_session_db_append_message(db, id1, um);
    hola_message_free(um);

    hola_agent_destroy(agent1);
    hola_provider_destroy(prov1);

    hola_agent_config_t *cfg2 = hola_agent_config_default();
    free(cfg2->system_prompt);
    cfg2->system_prompt = strdup("updated prompt");
    cfg2->skip_context_files = true;

    hola_provider_t *prov2 = make_capture_mock_provider();
    hola_agent_t *agent2 = hola_agent_create(cfg2, &reg, prov2, db);
    ASSERT_NOT_NULL(agent2);
    int rc = hola_agent_load_session(agent2, id1);
    ASSERT_EQ(rc, 0);

    sqlite3 *raw = open_raw(template_path);
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(raw,
        "SELECT system_prompt FROM sessions WHERE id = ?;",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    sqlite3_bind_text(stmt, 1, id1, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    const char *stored_prompt = (const char *)sqlite3_column_text(stmt, 0);
    ASSERT_NOT_NULL(stored_prompt);
    ASSERT_STREQ(stored_prompt, "fresh prompt");
    sqlite3_finalize(stmt);
    sqlite3_close(raw);

    char *result = NULL;
    rc = hola_agent_run(agent2, "continue", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);

    capture_mock_state_t *st = (capture_mock_state_t *)prov2->base_url;

    ASSERT_STREQ(st->captured_system, "fresh prompt");

    free(result);
    hola_agent_destroy(agent2);
    hola_provider_destroy(prov2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg1);
    hola_agent_config_free(cfg2);
    hola_session_db_close(db);
    unlink(template_path);
}

TEST(user_md_loads_from_hola_home_only) {
    char home[] = "/tmp/hola-user-md-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(home));
    char *old_home = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    char *old_hh = getenv("HOLA_HOME") ? strdup(getenv("HOLA_HOME")) : NULL;
    setenv("HOME", home, 1);
    unsetenv("HOLA_HOME");

    ASSERT_NULL(hola_prompt_load_user_md());

    char path[512];
    snprintf(path, sizeof(path), "%s/.hola", home);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/.hola/USER.md", home);
    FILE *f = fopen(path, "w");
    ASSERT_NOT_NULL(f);
    fputs("\n  Name: Test User\nPrefers short answers.\n\n", f);
    fclose(f);

    char *user = hola_prompt_load_user_md();
    ASSERT_NOT_NULL(user);
    ASSERT_STREQ(user, "Name: Test User\nPrefers short answers.");
    free(user);

    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", home);
    rmdir(path);
    rmdir(home);
    if (old_home) { setenv("HOME", old_home, 1); free(old_home); }
    if (old_hh) { setenv("HOLA_HOME", old_hh, 1); free(old_hh); }
}

int main(void) {
    RUN_TEST(token_estimator_underestimates_code);
    RUN_TEST(context_files_first_match_wins);
    RUN_TEST(continue_restores_system_prompt);
    RUN_TEST(user_md_loads_from_hola_home_only);
    return REPORT();
}
