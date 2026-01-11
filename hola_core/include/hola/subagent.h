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

#ifndef HOLA_SUBAGENT_H
#define HOLA_SUBAGENT_H

#include "hola/agent.h"
#include "hola/agent_callbacks.h"
#include "hola/provider.h"
#include "hola/session_db.h"
#include "hola/tool_registry.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_subagent_parent {
    const hola_agent_config_t *cfg;
    hola_tool_registry_t *registry;
    hola_session_db_t *db;
    const char *session_id;

    const hola_agent_callbacks_t *callbacks;
    void *userdata;

    hola_provider_t *(*make_provider)(const hola_agent_config_t *worker_cfg, void *ud);
    void *make_provider_ud;

    unsigned depth;
} hola_subagent_parent_t;

void hola_subagent_set_parent(const hola_subagent_parent_t *parent);
const hola_subagent_parent_t *hola_subagent_parent(void);

typedef enum hola_subagent_mode {
    HOLA_SUBAGENT_MODE_EDIT = 0,
    HOLA_SUBAGENT_MODE_EXPLORE,
    HOLA_SUBAGENT_MODE_TEST,
} hola_subagent_mode_t;

hola_subagent_mode_t hola_subagent_mode_parse(const char *s);
const char *hola_subagent_mode_name(hola_subagent_mode_t m);

typedef struct hola_subagent_request {
    const char *profile;
    const char *task;
    const char *context;
    hola_subagent_mode_t mode;
    unsigned max_turns;
    unsigned max_tokens;
} hola_subagent_request_t;

typedef struct hola_subagent_result {
    int rc;
    char *error;
    char *summary;
    char *session_id;
    char *profile;
    char *model;
    hola_subagent_mode_t mode;
    char **files_touched;
    unsigned prompt_tokens;
    unsigned completion_tokens;
    unsigned turns;
    bool interrupted;
    bool budget_exhausted;
} hola_subagent_result_t;

int hola_subagent_run(const hola_subagent_parent_t *parent,
                      const hola_subagent_request_t *req,
                      hola_subagent_result_t *out);

void hola_subagent_result_free(hola_subagent_result_t *r);

void hola_subagent_reset_unreachable(void);

char *hola_subagent_result_to_json(const hola_subagent_result_t *r);

char *hola_subagent_session_digest(hola_session_db_t *db, const char *session_id,
                                   size_t max_result_bytes);

#ifdef __cplusplus
}
#endif
#endif
