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

#ifndef HOLA_HOST_SCHEDULES_H
#define HOLA_HOST_SCHEDULES_H

#include "cJSON.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_agents hola_host_agents_t;
typedef struct hola_host_schedules hola_host_schedules_t;

typedef int (*hola_sched_run_fn)(void *ctx, const cJSON *target, const char *prompt, char agent_out[37], char *err, size_t errcap);

typedef long long (*hola_sched_clock_fn)(void *ctx);

typedef struct {
    const char *path;
    hola_sched_clock_fn now_ms;
    void *clock_ctx;
    hola_sched_run_fn run;
    void *run_ctx;
} hola_host_schedules_config_t;

hola_host_schedules_t *hola_host_schedules_new(hola_host_agents_t *agents, const hola_host_schedules_config_t *cfg);
void hola_host_schedules_start(hola_host_schedules_t *s);

void hola_host_schedules_free(hola_host_schedules_t *s);

int hola_host_schedules_poll(hola_host_schedules_t *s);

hola_host_schedules_t *hola_host_schedules_attach(hola_host_agents_t *agents, const hola_host_schedules_config_t *cfg);
hola_host_schedules_t *hola_host_schedules_get(hola_host_agents_t *agents);

cJSON *hola_host_schedules_create(hola_host_schedules_t *s, const cJSON *req, char *err, size_t errcap);
cJSON *hola_host_schedules_update(hola_host_schedules_t *s, const cJSON *req, char *err, size_t errcap);
cJSON *hola_host_schedules_inspect(hola_host_schedules_t *s, const char *id, char *err, size_t errcap);
cJSON *hola_host_schedules_list(hola_host_schedules_t *s);
cJSON *hola_host_schedules_runs(hola_host_schedules_t *s, const char *id, char *err, size_t errcap);
cJSON *hola_host_schedules_set_paused(hola_host_schedules_t *s, const char *id, int resume, char *err, size_t errcap);
cJSON *hola_host_schedules_run_once(hola_host_schedules_t *s, const char *id, char *err, size_t errcap);
int hola_host_schedules_delete(hola_host_schedules_t *s, const char *id, char *err, size_t errcap);

#ifdef __cplusplus
}
#endif
#endif
