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

#include "hola/decision.h"

#include "cJSON.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static hola_decider_fn g_fn;
static void *g_userdata;
static hola_decision_status_fn g_status;
static int g_claimed;

void hola_decision_set_provider(hola_decider_fn fn, void *userdata) {
    pthread_mutex_lock(&g_lock);
    if (!g_claimed) {
        g_fn = fn;
        g_userdata = userdata;
    }
    pthread_mutex_unlock(&g_lock);
}

void hola_decision_claim(hola_decider_fn fn, void *userdata, hola_decision_status_fn status) {
    pthread_mutex_lock(&g_lock);
    g_fn = fn;
    g_userdata = userdata;
    g_status = status;
    g_claimed = fn != NULL;
    pthread_mutex_unlock(&g_lock);
}

int hola_decision_available(void) {
    pthread_mutex_lock(&g_lock);
    int ok = g_fn != NULL;
    pthread_mutex_unlock(&g_lock);
    return ok;
}

int hola_decision_ask(const char *request_json, char **result_json) {
    if (!request_json || !result_json) return -1;
    *result_json = NULL;
    pthread_mutex_lock(&g_lock);
    hola_decider_fn fn = g_fn;
    void *ud = g_userdata;
    pthread_mutex_unlock(&g_lock);
    if (!fn) return -1;
    return fn(request_json, result_json, ud) == 0 && *result_json ? 0 : -1;
}

void hola_decision_set_status(hola_decision_status_fn fn) {
    pthread_mutex_lock(&g_lock);
    if (!g_claimed) g_status = fn;
    pthread_mutex_unlock(&g_lock);
}

const char *hola_decision_status(void) {
    pthread_mutex_lock(&g_lock);
    hola_decision_status_fn fn = g_fn ? g_status : NULL;
    pthread_mutex_unlock(&g_lock);
    return fn ? fn() : NULL;
}

/* Optional decision trace. When HOLA_DECISION_LOG names a file, every typed question and the
 * provider's answer is appended to it as one JSON line, so a UI can show what the agent asked
 * and chose. Long text is clipped; nothing is written when the variable is unset. */
static char *clip_text(const char *s, size_t max) {
    size_t n = s ? strlen(s) : 0;
    if (n <= max) return strdup(s ? s : "");
    char *out = malloc(max + 4);
    if (!out) return NULL;
    memcpy(out, s, max);
    memcpy(out + max, "...", 4);
    return out;
}

static void trace_decision(const char *name, const char *type, const char *instructions,
                           const char *const *criteria, const cJSON *state,
                           const cJSON *answer, double ms) {
    const char *path = getenv("HOLA_DECISION_LOG");
    if (!path || !*path) return;
    cJSON *line = cJSON_CreateObject();
    if (!line) return;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    cJSON_AddNumberToObject(line, "t", (double)ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6);
    cJSON_AddNumberToObject(line, "ms", ms);
    cJSON_AddStringToObject(line, "name", name);
    cJSON_AddStringToObject(line, "type", type);
    char *text = clip_text(instructions, 400);
    if (text) { cJSON_AddStringToObject(line, "question", text); free(text); }
    cJSON *opts = cJSON_AddObjectToObject(line, "options");
    for (const char *const *c = criteria; opts && c && c[0] && c[1]; c += 2) {
        char *d = clip_text(c[1], 160);
        if (d) { cJSON_AddStringToObject(opts, c[0], d); free(d); }
    }
    if (cJSON_IsString(state) && state->valuestring) {
        char *st = clip_text(state->valuestring, 240);
        if (st) { cJSON_AddStringToObject(line, "state", st); free(st); }
    }
    if (answer) cJSON_AddItemToObject(line, "answer", cJSON_Duplicate(answer, 1));
    else cJSON_AddTrueToObject(line, "failed");
    char *json = cJSON_PrintUnformatted(line);
    cJSON_Delete(line);
    if (!json) return;
    pthread_mutex_lock(&g_lock);
    FILE *f = fopen(path, "a");
    if (f) { fputs(json, f); fputc('\n', f); fclose(f); }
    pthread_mutex_unlock(&g_lock);
    free(json);
}

cJSON *hola_decision_question(const cJSON *state, const char *name,
                              const char *type, const char *instructions,
                              const char *const *criteria) {
    if (!state || !name || !type || !instructions || !hola_decision_available())
        return NULL;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    cJSON *req = cJSON_CreateObject();
    cJSON *q = cJSON_CreateObject();
    cJSON *crit = cJSON_CreateObject();
    cJSON *copy = cJSON_Duplicate(state, 1);
    if (!req || !q || !crit || !copy) {
        cJSON_Delete(req); cJSON_Delete(q); cJSON_Delete(crit); cJSON_Delete(copy);
        return NULL;
    }
    const char *const *criteria_start = criteria;
    cJSON_AddStringToObject(q, "type", type);
    cJSON_AddStringToObject(q, "instructions", instructions);
    for (; criteria && criteria[0] && criteria[1]; criteria += 2)
        cJSON_AddStringToObject(crit, criteria[0], criteria[1]);
    cJSON_AddItemToObject(q, "criteria", crit);
    cJSON_AddItemToObject(req, "state", copy);
    cJSON *qs = cJSON_AddObjectToObject(req, "questions");
    char *body = NULL;
    if (qs && cJSON_AddItemToObject(qs, name, q)) {
        body = cJSON_PrintUnformatted(req);
        q = NULL;
    }
    cJSON_Delete(q);
    cJSON_Delete(req);
    if (!body) return NULL;

    char *out = NULL;
    int rc = hola_decision_ask(body, &out);
    free(body);
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    if (rc != 0 || !out) {
        trace_decision(name, type, instructions, criteria_start, state, NULL, ms);
        return NULL;
    }

    cJSON *root = cJSON_Parse(out);
    free(out);
    const cJSON *item = cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root;
    const cJSON *ans = cJSON_GetObjectItemCaseSensitive(item, "answers");
    cJSON *answer = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(ans, name), 1);
    cJSON_Delete(root);
    trace_decision(name, type, instructions, criteria_start, state, answer, ms);
    return answer;
}
