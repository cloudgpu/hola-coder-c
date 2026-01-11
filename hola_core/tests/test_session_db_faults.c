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
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *tmpdb_path(void) {
    char template_path[] = "/tmp/hola_session_fault_XXXXXX";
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

TEST(user_history_search_recovers_paraphrased_prior_request) {
    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "old", "cli", "mock", "sys"), 0);
    ASSERT_EQ(hola_session_db_create_session(db, "new", "cli", "mock", "sys"), 0);
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER,
        "show the signal visually on a graph with bezier curves and webgl");
    ASSERT_EQ(hola_session_db_append_message(db, "old", m), 0);
    hola_message_free(m);
    m = hola_message_new(HOLA_ROLE_USER,
        "you were supposed to add a chart; what features did I ask for?");
    ASSERT_EQ(hola_session_db_append_message(db, "new", m), 0);
    hola_message_free(m);

    char *json = hola_session_db_search_user_messages(db, "chart features requested", NULL, 3);
    ASSERT_NOT_NULL(json);
    ASSERT_TRUE(strstr(json, "graph with bezier curves and webgl") != NULL);
    cJSON *hits = cJSON_Parse(json);
    ASSERT_NOT_NULL(hits);
    long old_id = 0;
    const cJSON *hit;
    cJSON_ArrayForEach(hit, hits) {
        const cJSON *sid = cJSON_GetObjectItemCaseSensitive(hit, "session_id");
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(hit, "id");
        if (cJSON_IsString(sid) && strcmp(sid->valuestring, "old") == 0 && cJSON_IsNumber(id))
            old_id = (long)id->valuedouble;
    }
    ASSERT_TRUE(old_id > 0);
    cJSON_Delete(hits);
    free(json);

    char *record = hola_session_db_get_user_message(db, old_id);
    ASSERT_NOT_NULL(record);
    ASSERT_TRUE(strstr(record, "graph with bezier curves") != NULL);
    free(record);
    json = hola_session_db_search_user_messages(db, "chart features requested", "new", 3);
    ASSERT_NOT_NULL(json);
    ASSERT_TRUE(strstr(json, "graph with bezier curves") == NULL);
    free(json);
    hola_session_db_close(db);
}

TEST(append_to_missing_session_is_rejected) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "hello");
    int rc = hola_session_db_append_message(db, "nonexistent-session", m);

    ASSERT_TRUE(rc != 0);

    hola_message_free(m);
    hola_session_db_close(db);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(raw,
        "SELECT COUNT(*) FROM messages WHERE session_id='nonexistent-session';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 0);
    sqlite3_finalize(stmt);
    sqlite3_close(raw);
    unlink(path);
    free(path);
}

TEST(delete_missing_session_is_idempotent) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    int rc = hola_session_db_delete_session(db, "no-such-session");

    ASSERT_EQ(rc, 0);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(replace_messages_on_missing_session_is_rejected) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "orphan");
    int rc = hola_session_db_replace_messages(db, "missing-session", m);

    ASSERT_TRUE(rc != 0);

    hola_message_free(m);
    hola_session_db_close(db);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(raw,
        "SELECT COUNT(*) FROM messages WHERE session_id='missing-session';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    sqlite3_step(stmt);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 0);
    sqlite3_finalize(stmt);
    sqlite3_close(raw);
    unlink(path);
    free(path);
}

TEST(rotate_missing_old_session_is_rejected) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    int rc = hola_session_db_rotate_session(db, "old-missing", "new-id",
                                             "compression");

    ASSERT_TRUE(rc != 0);

    hola_session_db_close(db);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(raw,
        "SELECT COUNT(*) FROM sessions WHERE id='new-id';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 0);
    sqlite3_finalize(stmt);
    sqlite3_close(raw);
    unlink(path);
    free(path);
}

TEST(rotate_preserves_source_model_and_system_prompt) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    ASSERT_EQ(hola_session_db_create_session(db, "old-id", "coder",
                                             "model-x", "sys-prompt-42"), 0);
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "hello");
    ASSERT_EQ(hola_session_db_append_message(db, "old-id", m), 0);
    hola_message_free(m);

    int rc = hola_session_db_rotate_session(db, "old-id", "new-id",
                                             "compression");
    ASSERT_EQ(rc, 0);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(raw,
        "SELECT source, model, system_prompt, parent_session_id "
        "FROM sessions WHERE id='new-id';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_STREQ((const char *)sqlite3_column_text(stmt, 0), "coder");
    ASSERT_STREQ((const char *)sqlite3_column_text(stmt, 1), "model-x");
    ASSERT_STREQ((const char *)sqlite3_column_text(stmt, 2), "sys-prompt-42");
    ASSERT_STREQ((const char *)sqlite3_column_text(stmt, 3), "old-id");
    sqlite3_finalize(stmt);

    rc = sqlite3_prepare_v2(raw,
        "SELECT end_reason FROM sessions WHERE id='old-id';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_STREQ((const char *)sqlite3_column_text(stmt, 0), "compression");
    sqlite3_finalize(stmt);

    sqlite3_close(raw);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(cleanup_empty_sessions_removes_placeholder_rows) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    ASSERT_EQ(hola_session_db_create_session(db, "placeholder", "coder",
                                             "model", "prompt"), 0);
    ASSERT_EQ(hola_session_db_create_session(db, "real", "coder",
                                             "model", "prompt"), 0);
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "hi");
    ASSERT_EQ(hola_session_db_append_message(db, "real", m), 0);
    hola_message_free(m);

    ASSERT_EQ(hola_session_db_cleanup_empty_sessions(db), 0);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(raw,
        "SELECT COUNT(*) FROM sessions WHERE id='placeholder';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 0);
    sqlite3_finalize(stmt);

    rc = sqlite3_prepare_v2(raw,
        "SELECT COUNT(*) FROM sessions WHERE id='real';",
        -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    rc = sqlite3_step(stmt);
    ASSERT_EQ(rc, SQLITE_ROW);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 1);
    sqlite3_finalize(stmt);

    sqlite3_close(raw);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(provider_and_tool_usage_counters_are_persisted) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "usage", "coder",
                                             "model", "prompt"), 0);

    ASSERT_EQ(hola_session_db_record_api_call(db, "usage", 100, 7, 3, 80), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "usage", 50, 5, 0, 20), 0);
    ASSERT_EQ(hola_session_db_record_tool_call(db, "usage"), 0);
    ASSERT_EQ(hola_session_db_record_tool_call(db, "usage"), 0);

    sqlite3 *raw = open_raw(path);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(raw,
        "SELECT api_call_count, tool_call_count, input_tokens, "
        "cached_input_tokens, output_tokens, reasoning_tokens "
        "FROM sessions WHERE id='usage';", -1, &stmt, NULL);
    ASSERT_EQ(rc, SQLITE_OK);
    ASSERT_EQ(sqlite3_step(stmt), SQLITE_ROW);
    ASSERT_EQ(sqlite3_column_int(stmt, 0), 2);
    ASSERT_EQ(sqlite3_column_int(stmt, 1), 2);
    ASSERT_EQ(sqlite3_column_int(stmt, 2), 150);
    ASSERT_EQ(sqlite3_column_int(stmt, 3), 100);
    ASSERT_EQ(sqlite3_column_int(stmt, 4), 12);
    ASSERT_EQ(sqlite3_column_int(stmt, 5), 3);
    sqlite3_finalize(stmt);
    sqlite3_close(raw);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(session_usage_totals_include_worker_sessions) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "master", "coder", "model", "prompt"), 0);
    ASSERT_EQ(hola_session_db_create_session(db, "w1", "coder:worker", "model", "prompt"), 0);
    ASSERT_EQ(hola_session_db_create_session(db, "w2", "coder:worker", "model", "prompt"), 0);
    ASSERT_EQ(hola_session_db_create_session(db, "other", "coder", "model", "prompt"), 0);
    ASSERT_EQ(hola_session_db_set_parent(db, "w1", "master"), 0);
    ASSERT_EQ(hola_session_db_set_parent(db, "w2", "master"), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "master", 100, 7, 3, 80), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "master", 50, 5, 0, 20), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "w1", 1000, 10, 0, 0), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "w2", 2000, 20, 0, 0), 0);
    ASSERT_EQ(hola_session_db_record_api_call(db, "other", 9999, 99, 0, 0), 0);

    hola_session_usage_t u;
    ASSERT_EQ(hola_session_db_get_usage(db, "master", &u), 0);
    ASSERT_EQ(u.input, 150ul); ASSERT_EQ(u.output, 12ul); ASSERT_EQ(u.reasoning, 3ul); ASSERT_EQ(u.cached, 100ul);
    ASSERT_EQ(u.worker_input, 3000ul); ASSERT_EQ(u.worker_output, 30ul);
    ASSERT_EQ(hola_session_db_get_usage(db, "w1", &u), 0);
    ASSERT_EQ(u.input, 1000ul); ASSERT_EQ(u.worker_input, 0ul);
    ASSERT_EQ(hola_session_db_get_usage(db, "missing", &u), -1);

    hola_session_db_close(db);
    db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_get_usage(db, "master", &u), 0);
    ASSERT_EQ(u.input, 150ul);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(runtime_issue_survives_rotation_and_reopen) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "before", "coder", "mock", "sys"), 0);
    ASSERT_EQ(hola_session_db_set_runtime_issue(db, "before", "TypeError in ChartPanel"), 0);
    ASSERT_EQ(hola_session_db_rotate_session(db, "before", "after", "compressed"), 0);
    hola_session_db_close(db);

    db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);
    char *issue = hola_session_db_get_runtime_issue(db, "after");
    ASSERT_STREQ(issue, "TypeError in ChartPanel");
    free(issue);
    ASSERT_EQ(hola_session_db_set_runtime_issue(db, "after", NULL), 0);
    ASSERT_NULL(hola_session_db_get_runtime_issue(db, "after"));
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

int main(void) {
    RUN_TEST(runtime_issue_survives_rotation_and_reopen);
    RUN_TEST(user_history_search_recovers_paraphrased_prior_request);
    RUN_TEST(append_to_missing_session_is_rejected);
    RUN_TEST(delete_missing_session_is_idempotent);
    RUN_TEST(replace_messages_on_missing_session_is_rejected);
    RUN_TEST(rotate_missing_old_session_is_rejected);
    RUN_TEST(rotate_preserves_source_model_and_system_prompt);
    RUN_TEST(cleanup_empty_sessions_removes_placeholder_rows);
    RUN_TEST(provider_and_tool_usage_counters_are_persisted);
    RUN_TEST(session_usage_totals_include_worker_sessions);
    return REPORT();
}
