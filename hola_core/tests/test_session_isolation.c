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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *tmpdb_path(void) {
    char template_path[] = "/tmp/hola_session_iso_XXXXXX";
    int fd = mkstemp(template_path);
    close(fd);
    return strdup(template_path);
}

static void make_session_with_message(hola_session_db_t *db,
                                      const char *id,
                                      const char *source,
                                      const char *content) {
    ASSERT_EQ(hola_session_db_create_session(db, id, source, "model", "prompt"), 0);
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, content);
    ASSERT_EQ(hola_session_db_append_message(db, id, m), 0);
    hola_message_free(m);
}

TEST(list_recent_by_source_filters_sessions) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    make_session_with_message(db, "s1", "coder", "code task");
    make_session_with_message(db, "s2", "admin", "disk full");
    make_session_with_message(db, "s3", "chat", "hello");

    char *coder = hola_session_db_list_recent_by_source(db, "coder", 10);
    ASSERT_NOT_NULL(coder);
    ASSERT_TRUE(strstr(coder, "s1") != NULL);
    ASSERT_TRUE(strstr(coder, "s2") == NULL);
    ASSERT_TRUE(strstr(coder, "s3") == NULL);
    free(coder);

    char *admin = hola_session_db_list_recent_by_source(db, "admin", 10);
    ASSERT_NOT_NULL(admin);
    ASSERT_TRUE(strstr(admin, "s2") != NULL);
    ASSERT_TRUE(strstr(admin, "s1") == NULL);
    free(admin);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(list_recent_without_source_includes_all) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    make_session_with_message(db, "s1", "coder", "code task");
    make_session_with_message(db, "s2", "admin", "disk full");

    char *all = hola_session_db_list_recent(db, 10);
    ASSERT_NOT_NULL(all);
    ASSERT_TRUE(strstr(all, "s1") != NULL);
    ASSERT_TRUE(strstr(all, "s2") != NULL);
    free(all);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(search_respects_source_filter) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    make_session_with_message(db, "s1", "coder", "fix the parser");
    make_session_with_message(db, "s2", "admin", "fix the parser permissions");

    char *coder = hola_session_db_search(db, "parser", "coder", 10);
    ASSERT_NOT_NULL(coder);
    ASSERT_TRUE(strstr(coder, "s1") != NULL);
    ASSERT_TRUE(strstr(coder, "s2") == NULL);
    free(coder);

    char *all = hola_session_db_search(db, "parser", NULL, 10);
    ASSERT_NOT_NULL(all);
    ASSERT_TRUE(strstr(all, "s1") != NULL);
    ASSERT_TRUE(strstr(all, "s2") != NULL);
    free(all);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(sessions_from_different_sources_have_independent_recent_lists) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    make_session_with_message(db, "coder-1", "coder", "add feature");
    make_session_with_message(db, "admin-1", "admin", "check disk");

    char *coder_latest = hola_session_db_list_recent_by_source(db, "coder", 1);
    ASSERT_NOT_NULL(coder_latest);
    ASSERT_TRUE(strstr(coder_latest, "coder-1") != NULL);
    ASSERT_TRUE(strstr(coder_latest, "admin-1") == NULL);
    free(coder_latest);

    char *admin_latest = hola_session_db_list_recent_by_source(db, "admin", 1);
    ASSERT_NOT_NULL(admin_latest);
    ASSERT_TRUE(strstr(admin_latest, "admin-1") != NULL);
    ASSERT_TRUE(strstr(admin_latest, "coder-1") == NULL);
    free(admin_latest);

    hola_session_db_close(db);
    unlink(path);
    free(path);
}

TEST(load_messages_with_ancestors_is_chronological) {
    char *path = tmpdb_path();
    hola_session_db_t *db = hola_session_db_open(path);
    ASSERT_NOT_NULL(db);

    make_session_with_message(db, "parent", "coder", "older parent message");
    make_session_with_message(db, "child", "coder", "newer child message");
    ASSERT_EQ(hola_session_db_set_parent(db, "child", "parent"), 0);

    hola_message_t *msgs = hola_session_db_load_messages(db, "child", true);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(strstr(msgs->content, "older parent message") != NULL);
    ASSERT_NOT_NULL(msgs->next);
    ASSERT_TRUE(strstr(msgs->next->content, "newer child message") != NULL);
    ASSERT_TRUE(msgs->next->next == NULL);

    hola_message_chain_free(msgs);
    hola_session_db_close(db);
    unlink(path);
    free(path);
}

int main(void) {
    RUN_TEST(list_recent_by_source_filters_sessions);
    RUN_TEST(list_recent_without_source_includes_all);
    RUN_TEST(search_respects_source_filter);
    RUN_TEST(sessions_from_different_sources_have_independent_recent_lists);
    RUN_TEST(load_messages_with_ancestors_is_chronological);
    return REPORT();
}
