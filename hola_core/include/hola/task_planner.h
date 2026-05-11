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

#ifndef HOLA_TASK_PLANNER_H
#define HOLA_TASK_PLANNER_H

#include "provider.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum hola_task_status {
    HOLA_TASK_PENDING = 0,
    HOLA_TASK_ACTIVE,
    HOLA_TASK_DONE,
    HOLA_TASK_FAILED
} hola_task_status_t;

typedef struct hola_task {
    char *id;
    char *title;
    char *description;
    hola_task_status_t status;
    int priority;
    char **depends_on;
    char *created_at;
    char *completed_at;
} hola_task_t;

typedef struct hola_task_plan {
    char *id;
    char *goal;
    hola_task_t *tasks;
    size_t task_count;
    size_t task_cap;
    char *created_at;
    char *session;
} hola_task_plan_t;

hola_task_plan_t *hola_task_plan_create(const char *goal);
void hola_task_plan_free(hola_task_plan_t *plan);

void hola_task_plan_set_session(hola_task_plan_t *plan, const char *session_id);

const char *hola_task_plan_add_task(hola_task_plan_t *plan,
                                    const char *title,
                                    const char *description,
                                    int priority,
                                    const char *const *depends_on);

int hola_task_plan_save(const char *project_root, const hola_task_plan_t *plan);
hola_task_plan_t *hola_task_plan_load(const char *project_root,
                                      const char *plan_id);

hola_task_plan_t *hola_task_plan_load_current(const char *project_root,
                                              const char *session_id);

int hola_task_plan_mark_status(const char *project_root,
                               const char *plan_id,
                               const char *task_id,
                               hola_task_status_t status);

int hola_task_plan_reset_active(const char *project_root, const char *plan_id);

hola_task_t *hola_task_plan_next_pending(hola_task_plan_t *plan);

char *hola_task_plan_to_markdown(const hola_task_plan_t *plan);

hola_task_plan_t *hola_task_planner_plan_simple(const char *goal);

hola_task_plan_t *hola_task_planner_plan_with_provider(
    hola_provider_t *provider,
    const char *model,
    const char *goal,
    const char *context);

const char *hola_task_status_name(hola_task_status_t status);

#ifdef __cplusplus
}
#endif

#endif
