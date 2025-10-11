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

#include "host_agents.h"
#include "host_schedules.h"
#include "host_session_internal.h"
#include "host_store.h"

#include "cJSON.h"

#include <stdio.h>
#include <string.h>

static hola_host_schedules_t *sched_or_err(hola_host_session_t *s, char *err, size_t cap) {
    hola_host_schedules_t *sc = hola_host_schedules_get(hola_host_session_agents(s));
    if (!sc) snprintf(err, cap, "Schedules are unavailable");
    return sc;
}

static void reply_one(hola_host_session_t *s, const char *type, const char *rid, const char *key, cJSON *obj, const char *err) {
    cJSON *f = cJSON_CreateObject();
    if (obj) cJSON_AddItemToObject(f, key, obj);
    else cJSON_AddNullToObject(f, key);
    if (err && *err) cJSON_AddStringToObject(f, "error", err);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, type, rid, f);
}

static void h_create(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    cJSON *o = sc ? hola_host_schedules_create(sc, msg, err, sizeof err) : NULL;
    reply_one(s, "schedule/create/response", rid, "schedule", o, err);
}

static void h_update(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    cJSON *o = sc ? hola_host_schedules_update(sc, msg, err, sizeof err) : NULL;
    reply_one(s, "schedule/update/response", rid, "schedule", o, err);
}

static void h_inspect(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    const char *id = hola_host_json_str(msg, "scheduleId");
    cJSON *o = sc ? hola_host_schedules_inspect(sc, id, err, sizeof err) : NULL;
    reply_one(s, "schedule/inspect/response", rid, "schedule", o, err);
}

static void h_pause_resume(hola_host_session_t *s, const cJSON *msg, const char *rid, int resume) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    const char *id = hola_host_json_str(msg, "scheduleId");
    cJSON *o = sc ? hola_host_schedules_set_paused(sc, id, resume, err, sizeof err) : NULL;
    reply_one(s, resume ? "schedule/resume/response" : "schedule/pause/response", rid, "schedule", o, err);
}

static void h_pause(hola_host_session_t *s, const cJSON *msg, const char *rid) { h_pause_resume(s, msg, rid, 0); }
static void h_resume(hola_host_session_t *s, const cJSON *msg, const char *rid) { h_pause_resume(s, msg, rid, 1); }

static void h_run_once(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    const char *id = hola_host_json_str(msg, "scheduleId");
    cJSON *o = sc ? hola_host_schedules_run_once(sc, id, err, sizeof err) : NULL;
    reply_one(s, "schedule/run-once/response", rid, "schedule", o, err);
}

static void h_list(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    (void)msg;
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "schedules", sc ? hola_host_schedules_list(sc) : cJSON_CreateArray());
    if (err[0]) cJSON_AddStringToObject(f, "error", err);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "schedule/list/response", rid, f);
}

static void h_logs(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    const char *id = hola_host_json_str(msg, "scheduleId");
    cJSON *runs = sc ? hola_host_schedules_runs(sc, id, err, sizeof err) : NULL;
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "runs", runs ? runs : cJSON_CreateArray());
    if (err[0]) cJSON_AddStringToObject(f, "error", err);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "schedule/logs/response", rid, f);
}

static void h_delete(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    char err[256] = "";
    hola_host_schedules_t *sc = sched_or_err(s, err, sizeof err);
    const char *id = hola_host_json_str(msg, "scheduleId");
    if (sc) hola_host_schedules_delete(sc, id, err, sizeof err);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "scheduleId", id ? id : "");
    if (err[0]) cJSON_AddStringToObject(f, "error", err);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "schedule/delete/response", rid, f);
}

const hola_host_handler_t HOLA_HOST_SCHEDULE_HANDLERS[] = {
    {"schedule/create", h_create},
    {"schedule/list", h_list},
    {"schedule/inspect", h_inspect},
    {"schedule/logs", h_logs},
    {"schedule/pause", h_pause},
    {"schedule/resume", h_resume},
    {"schedule/delete", h_delete},
    {"schedule/run-once", h_run_once},
    {"schedule/update", h_update},
    {NULL, NULL},
};
