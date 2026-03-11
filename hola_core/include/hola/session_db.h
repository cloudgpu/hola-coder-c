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

#ifndef HOLA_SESSION_DB_H
#define HOLA_SESSION_DB_H

#include "message.h"
#include <sqlite3.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_session_db hola_session_db_t;

hola_session_db_t *hola_session_db_open(const char *db_path);
void hola_session_db_close(hola_session_db_t *db);

int hola_session_db_create_session(hola_session_db_t *db,
                                     const char *id,
                                     const char *source,
                                     const char *model,
                                     const char *system_prompt);

int hola_session_db_end_session(hola_session_db_t *db,
                                  const char *id,
                                  const char *reason);

int hola_session_db_delete_session(hola_session_db_t *db,
                                     const char *id);

int hola_session_db_cleanup_empty_sessions(hola_session_db_t *db);

int hola_session_db_rotate_session(hola_session_db_t *db,
                                      const char *old_id,
                                      const char *new_id,
                                      const char *reason);

int hola_session_db_set_runtime_issue(hola_session_db_t *db,
                                      const char *session_id, const char *issue);
char *hola_session_db_get_runtime_issue(hola_session_db_t *db,
                                        const char *session_id);

int hola_session_db_append_message(hola_session_db_t *db,
                                     const char *session_id,
                                     const hola_message_t *msg);

hola_message_t *hola_session_db_load_messages(hola_session_db_t *db,
                                                   const char *session_id,
                                                   bool include_ancestors);

hola_message_t *hola_session_db_load_thread_messages(hola_session_db_t *db,
                                                     const char *session_id,
                                                     bool include_ancestors);

int hola_session_db_replace_messages(hola_session_db_t *db,
                                        const char *session_id,
                                        const hola_message_t *messages);

char *hola_session_db_search(hola_session_db_t *db,
                               const char *query,
                               const char *source_filter,
                               int limit);

char *hola_session_db_search_session(hola_session_db_t *db,
                                       const char *query,
                                       const char *session_id,
                                       bool include_ancestors,
                                       int limit);

char *hola_session_db_search_user_messages(hola_session_db_t *db,
                                           const char *query,
                                           const char *session_id,
                                           int limit);

char *hola_session_db_get_user_message(hola_session_db_t *db, long id);

int hola_session_db_set_parent(hola_session_db_t *db,
                               const char *session_id,
                               const char *parent_session_id);

int hola_session_db_set_title(hola_session_db_t *db,
                                const char *session_id,
                                const char *title);

int hola_session_db_set_model(hola_session_db_t *db,
                                const char *session_id,
                                const char *model);

char *hola_session_db_get_system_prompt(hola_session_db_t *db,
                                          const char *session_id);

int hola_session_db_record_api_call(hola_session_db_t *db,
                                    const char *session_id,
                                    unsigned input_tokens,
                                    unsigned output_tokens,
                                    unsigned reasoning_tokens,
                                    unsigned cached_input_tokens);

int hola_session_db_record_tool_call(hola_session_db_t *db,
                                     const char *session_id);

typedef struct {
    unsigned long input, output, reasoning, cached;
    unsigned long worker_input, worker_output;
} hola_session_usage_t;

int hola_session_db_get_usage(hola_session_db_t *db, const char *session_id, hola_session_usage_t *out);

int hola_session_db_update_token_counts(hola_session_db_t *db,
                                          const char *session_id,
                                          unsigned input_tokens,
                                          unsigned output_tokens,
                                          unsigned reasoning_tokens);

char *hola_session_db_list_recent(hola_session_db_t *db, int limit);

char *hola_session_db_list_recent_by_source(hola_session_db_t *db,
                                              const char *source,
                                              int limit);

#ifdef __cplusplus
}
#endif

#endif
