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
#include "hola/rate_limit.h"
#include "test_framework.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *tmpdb_path(void) {
    char template_path[] = "/tmp/hola_agent_lifecycle_XXXXXX";
    int fd = mkstemp(template_path);
    close(fd);
    return strdup(template_path);
}

static sqlite3 *open_raw(const char *path) {
    sqlite3 *raw = NULL;
    int rc = sqlite3_open(path, &raw);
    ASSERT_EQ(rc, SQLITE_OK);
    return raw;
}

static int raw_session_ended(const char *path, const char *session_id) {
    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(raw,
        "SELECT ended_at, end_reason FROM sessions WHERE id = ?;",
        -1, &stmt, NULL);
    if (rc != SQLITE_OK) { sqlite3_close(raw); return 0; }
    sqlite3_bind_text(stmt, 1, session_id, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    int ended = 0;
    if (rc == SQLITE_ROW) {
        ended = sqlite3_column_type(stmt, 0) != SQLITE_NULL &&
                sqlite3_column_text(stmt, 1) != NULL;
    }
    sqlite3_finalize(stmt);
    sqlite3_close(raw);
    return ended;
}

typedef struct {
    char captured_system[256];
} mock_state_t;

static int mock_chat_stream(hola_provider_t *p,
                            const char *model,
                            const hola_message_t *messages,
                            const cJSON *tools,
                            float temperature,
                            unsigned max_tokens,
                            hola_response_t **out_resp,
                            void (*on_delta)(const char *, void *),
                            void (*on_reasoning)(const char *, void *),
                            void *userdata) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    (void)on_delta; (void)on_reasoning; (void)userdata;
    mock_state_t *st = (mock_state_t *)p->base_url;

    for (const hola_message_t *m = messages; m; m = m->next) {
        if (m->role == HOLA_ROLE_SYSTEM && m->content && st &&
            st->captured_system[0] == '\0') {
            snprintf(st->captured_system, sizeof(st->captured_system),
                     "%s", m->content);
            break;
        }
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("Done.");
    *out_resp = r;
    return 0;
}

static void mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->base_url);
    free(p->provider_name);
    free(p->model);
    free(p->api_key);
    free(p);
}

static long mock_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *mock_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_mock_provider(void) {
    static const hola_provider_vtable_t vt = {
        .chat = NULL,
        .chat_stream = mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_status,
        .last_error = mock_err,
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    mock_state_t *st = calloc(1, sizeof(*st));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)st;
    return prov;
}

static unsigned rl_fail_left, rl_calls;
static long rl_status_value = 200;
static int rl_chat_stream(hola_provider_t *p, const char *model, const hola_message_t *messages,
                          const cJSON *tools, float temperature, unsigned max_tokens,
                          hola_response_t **out_resp, void (*on_delta)(const char *, void *),
                          void (*on_reasoning)(const char *, void *), void *userdata) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    (void)on_delta; (void)on_reasoning; (void)userdata;
    rl_calls++;
    if (rl_fail_left > 0) {
        rl_fail_left--;
        rl_status_value = 429;
        return -1;
    }
    rl_status_value = 200;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("Done.");
    *out_resp = r;
    return 0;
}
static long rl_status(const hola_provider_t *p) { (void)p; return rl_status_value; }
static const char *rl_err(const hola_provider_t *p) {
    (void)p;
    return rl_status_value == 429 ? "{\"status\":429,\"title\":\"Too Many Requests\"}" : "";
}
static unsigned rl_waits, rl_waits_limited;
static void rl_on_wait(unsigned seconds, bool rate_limited, void *ud) {
    (void)seconds; (void)ud;
    rl_waits++;
    if (rate_limited) rl_waits_limited++;
}

TEST(rate_limited_call_waits_and_retries) {
    setenv("HOLA_RATE_LIMIT_BACKOFF_S", "0", 1);
    static const hola_provider_vtable_t vt = {
        .chat_stream = rl_chat_stream, .destroy = mock_destroy,
        .last_http_status = rl_status, .last_error = rl_err,
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->skip_context_files = true;
    cfg->tools_enabled = false;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    rl_fail_left = 5; rl_calls = 0; rl_waits = 0; rl_waits_limited = 0;
    hola_agent_callbacks_t cb = { .on_rate_wait = rl_on_wait };
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "hello", &cb, NULL, &result), 0);
    ASSERT_STREQ(result, "Done.");
    ASSERT_EQ(rl_calls, 6);
    ASSERT_EQ(rl_waits_limited, 5);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_RATE_LIMIT_BACKOFF_S");
}

TEST(rate_limit_window_is_shared_through_the_file) {
    char home[] = "/tmp/hola_test_rate_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(home));
    setenv("HOLA_HOME", home, 1);
    char key[17];
    hola_rate_limit_key("https://example.test/v1", "secret", key);
    ASSERT_EQ(strlen(key), 16);
    ASSERT_TRUE(strstr(key, "secret") == NULL);
    ASSERT_EQ(hola_rate_limit_take(key, 2), 0);
    ASSERT_EQ(hola_rate_limit_take(key, 2), 0);
    unsigned wait = hola_rate_limit_take(key, 2);
    ASSERT_TRUE(wait > 0 && wait <= 60001);

    ASSERT_EQ(hola_rate_limit_take(key, 0), 0);
    char other[17];
    hola_rate_limit_key("https://example.test/v1", "other", other);
    ASSERT_EQ(hola_rate_limit_take(other, 2), 0);
    unsetenv("HOLA_HOME");
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", home);
    ASSERT_EQ(system(cmd), 0);
}

TEST(agent_run_ends_session_on_completion) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    free(cfg->system_prompt);
    cfg->system_prompt = strdup("test prompt");
    cfg->skip_context_files = true;
    cfg->tools_enabled = false;
    cfg->max_turns = 5;

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);
    const char *sid = hola_agent_session_id(agent);
    ASSERT_NOT_NULL(sid);

    char *result = NULL;
    int rc = hola_agent_run(agent, "hello", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_TRUE(raw_session_ended(path, sid));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(session_ids_are_unique) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->skip_context_files = true;
    cfg->tools_enabled = false;

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *a1 = hola_agent_create(cfg, &reg, prov, db);
    hola_agent_t *a2 = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(a1);
    ASSERT_NOT_NULL(a2);

    const char *id1 = hola_agent_session_id(a1);
    const char *id2 = hola_agent_session_id(a2);
    ASSERT_NOT_NULL(id1);
    ASSERT_NOT_NULL(id2);
    ASSERT_TRUE(strcmp(id1, id2) != 0);

    hola_agent_destroy(a1);
    hola_agent_destroy(a2);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(load_session_restores_system_prompt_and_messages) {
    char template_path[] = "/tmp/hola_load_session_XXXXXX";
    int fd = mkstemp(template_path);
    close(fd);

    hola_session_db_t *db = hola_session_db_open(template_path);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg1 = hola_agent_config_default();
    free(cfg1->system_prompt);
    cfg1->system_prompt = strdup("original system prompt");
    cfg1->skip_context_files = true;
    cfg1->tools_enabled = false;

    hola_provider_t *prov1 = make_mock_provider();
    hola_agent_t *agent1 = hola_agent_create(cfg1, &reg, prov1, db);
    ASSERT_NOT_NULL(agent1);
    const char *sid = hola_agent_session_id(agent1);
    char *sid_copy = strdup(sid);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent1, "user question", NULL, NULL, &result), 0);
    free(result);

    hola_agent_destroy(agent1);
    hola_provider_destroy(prov1);

    hola_agent_config_t *cfg2 = hola_agent_config_default();
    free(cfg2->system_prompt);
    cfg2->system_prompt = strdup("different prompt");
    cfg2->skip_context_files = true;
    cfg2->tools_enabled = false;

    hola_provider_t *prov2 = make_mock_provider();
    mock_state_t *st2 = (mock_state_t *)prov2->base_url;
    hola_agent_t *agent2 = hola_agent_create(cfg2, &reg, prov2, db);
    ASSERT_NOT_NULL(agent2);
    ASSERT_EQ(hola_agent_load_session(agent2, sid_copy), 0);

    ASSERT_EQ(hola_agent_run(agent2, "continue", NULL, NULL, &result), 0);
    ASSERT_STREQ(st2->captured_system, "original system prompt");

    free(result);
    hola_agent_destroy(agent2);
    hola_provider_destroy(prov2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg1);
    hola_agent_config_free(cfg2);
    free(sid_copy);
    hola_session_db_close(db);
    unlink(template_path);
}

TEST(load_session_on_empty_session_succeeds) {
    char template_path[] = "/tmp/hola_load_empty_XXXXXX";
    int fd = mkstemp(template_path);
    close(fd);

    hola_session_db_t *db = hola_session_db_open(template_path);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    free(cfg->system_prompt);
    cfg->system_prompt = strdup("prompt");
    cfg->skip_context_files = true;
    cfg->tools_enabled = false;

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent1 = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent1);
    const char *sid = hola_agent_session_id(agent1);
    char *sid_copy = strdup(sid);

    hola_agent_destroy(agent1);
    hola_provider_destroy(prov);

    hola_provider_t *prov2 = make_mock_provider();
    mock_state_t *st2 = (mock_state_t *)prov2->base_url;
    hola_agent_t *agent2 = hola_agent_create(cfg, &reg, prov2, db);
    ASSERT_NOT_NULL(agent2);

    ASSERT_EQ(hola_agent_load_session(agent2, sid_copy), 0);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent2, "hi", NULL, NULL, &result), 0);
    ASSERT_STREQ(st2->captured_system, "prompt");

    free(result);
    hola_agent_destroy(agent2);
    hola_provider_destroy(prov2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    free(sid_copy);
    hola_session_db_close(db);
    unlink(template_path);
}

int main(void) {
    RUN_TEST(agent_run_ends_session_on_completion);
    RUN_TEST(rate_limited_call_waits_and_retries);
    RUN_TEST(rate_limit_window_is_shared_through_the_file);
    RUN_TEST(session_ids_are_unique);
    RUN_TEST(load_session_restores_system_prompt_and_messages);
    RUN_TEST(load_session_on_empty_session_succeeds);
    return REPORT();
}
