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

#ifndef HOLA_CODER_WORKFLOW_H
#define HOLA_CODER_WORKFLOW_H

#include "hola/subagent.h"
#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_workflow_opts {
    const char *project_root;
    const char *default_profile;
    const char *forced_profile;

    int (*verify)(void *ud, char **output);
    void *verify_ud;
    const char *history;
    unsigned max_attempts;
    FILE *log;
} hola_workflow_opts_t;

typedef struct hola_workflow_result {
    int rc;
    char *text;
    unsigned steps_total;
    unsigned steps_passed;
} hola_workflow_result_t;

const char *hola_workflow_role_profile(const hola_workflow_opts_t *opts, const char *role);

int hola_workflow_run(const hola_subagent_parent_t *parent, const hola_workflow_opts_t *opts,
                      const char *request, hola_workflow_result_t *out);

void hola_workflow_result_free(hola_workflow_result_t *r);

struct cJSON *hola_workflow_extract_json(const char *text);

#ifdef __cplusplus
}
#endif
#endif
