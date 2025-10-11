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

#include "host_schedules.h"
#include "host_agents.h"
#include "host_cron.h"
#include "host_session_internal.h"
#include "host_store.h"

#include "cJSON.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_RUNS 50
#define GRACE_MS 60000LL
#define SKIPPED_TEXT "Skipped: the host was not running at the scheduled time"
#define STOPPED_TEXT "The host stopped before the run finished"
#define SCHEDULES_FILE "schedules.json"

typedef struct sched {
    struct sched *next;
    char id[37];
    cJSON *doc;
    long long created_ms;
    long long expires_ms;
    long long next_ms;
    int fired;
    int in_flight;
} sched_t;

struct hola_host_schedules {
    hola_host_agents_t *agents;
    char *path;
    hola_sched_clock_fn now_fn;
    void *clock_ctx;
    hola_sched_run_fn run_fn;
    void *run_ctx;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    sched_t *list;
    atomic_int stop;
    int started;
    pthread_t thread;
};

static void put(cJSON *o, const char *key, cJSON *v) {
    cJSON_DeleteItemFromObjectCaseSensitive(o, key);
    cJSON_AddItemToObject(o, key, v);
}

static void put_str(cJSON *o, const char *key, const char *v) { put(o, key, v ? cJSON_CreateString(v) : cJSON_CreateNull()); }

static void put_time(cJSON *o, const char *key, long long ms) {
    char buf[32];
    put_str(o, key, ms > 0 && hola_host_iso_ms(ms, buf, sizeof buf) == 0 ? buf : NULL);
}

static const cJSON *member(const cJSON *o, const char *key) {
    return cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
}

static long long doc_time(const cJSON *doc, const char *key) {
    long long ms = 0;
    const char *v = hola_host_json_str(doc, key);
    return v && hola_host_parse_iso_ms(v, &ms) == 0 ? ms : 0;
}

static long long clock_ms(const hola_host_schedules_t *s) { return s->now_fn ? s->now_fn(s->clock_ctx) : hola_host_now_ms(); }

static char *trimmed(const char *s) {
    size_t n = strlen(s), a = 0;
    while (a < n && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    while (n > a && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
    char *out = malloc(n - a + 1);
    if (out) {
        memcpy(out, s + a, n - a);
        out[n - a] = '\0';
    }
    return out;
}

static void set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
}

static int status_is(const cJSON *doc, const char *status) {
    const char *v = hola_host_json_str(doc, "status");
    return v && strcmp(v, status) == 0;
}

static long long next_after(const sched_t *sc, long long t) {
    const cJSON *cad = member(sc->doc, "cadence");
    const char *type = hola_host_json_str(cad, "type");
    if (!type) return 0;
    if (strcmp(type, "every") == 0) {
        long long every = (long long)member(cad, "everyMs")->valuedouble;
        if (every <= 0) return 0;
        if (t < sc->created_ms) t = sc->created_ms;
        return sc->created_ms + ((t - sc->created_ms) / every + 1) * every;
    }
    hola_cron_t cron;
    char err[160];
    long long out = 0;
    if (hola_cron_parse(hola_host_json_str(cad, "expression"), &cron, err, sizeof err) != 0) return 0;
    if (hola_cron_next(&cron, hola_host_json_str(cad, "timezone"), t, &out) != 0) return 0;
    return out;
}

static void set_next(sched_t *sc, long long nx, int max_runs) {
    if (max_runs > 0 && sc->fired >= max_runs) nx = 0;
    if (nx == 0 || (sc->expires_ms && nx > sc->expires_ms)) {
        nx = 0;
        if (status_is(sc->doc, "active")) put_str(sc->doc, "status", "completed");
    }
    sc->next_ms = nx;
    put_time(sc->doc, "nextRunAt", nx);
}

static int max_runs_of(const sched_t *sc) {
    const cJSON *m = member(sc->doc, "maxRuns");
    return cJSON_IsNumber(m) ? (int)m->valuedouble : 0;
}

static void reschedule(sched_t *sc, long long from) {
    set_next(sc, status_is(sc->doc, "active") ? next_after(sc, from) : 0, max_runs_of(sc));
}

static cJSON *run_new(const char *id, long long scheduled, long long started, long long ended, const char *status,
                      const char *agent_id, const char *error) {
    cJSON *r = cJSON_CreateObject();
    char buf[32];
    cJSON_AddStringToObject(r, "id", id);
    hola_host_iso_ms(scheduled, buf, sizeof buf);
    cJSON_AddStringToObject(r, "scheduledFor", buf);
    hola_host_iso_ms(started, buf, sizeof buf);
    cJSON_AddStringToObject(r, "startedAt", buf);
    put_time(r, "endedAt", ended);
    cJSON_AddStringToObject(r, "status", status);
    put_str(r, "agentId", agent_id);
    put_str(r, "output", NULL);
    put_str(r, "error", error);
    return r;
}

static cJSON *runs_of(const sched_t *sc) { return cJSON_GetObjectItemCaseSensitive(sc->doc, "runs"); }

static void add_run(sched_t *sc, cJSON *run) {
    cJSON *runs = runs_of(sc);
    cJSON_AddItemToArray(runs, run);
    while (cJSON_GetArraySize(runs) > MAX_RUNS) cJSON_DeleteItemFromArray(runs, 0);
}

static cJSON *find_run(const sched_t *sc, const char *run_id) {
    cJSON *r;
    cJSON_ArrayForEach(r, runs_of(sc)) {
        if (strcmp(hola_host_json_str(r, "id") ? hola_host_json_str(r, "id") : "", run_id) == 0) return r;
    }
    return NULL;
}

static void finish_run(sched_t *sc, const char *run_id, long long now, int ok, const char *agent_id, const char *error) {
    cJSON *r = find_run(sc, run_id);
    if (r) {
        put_time(r, "endedAt", now);
        put_str(r, "status", ok ? "succeeded" : "failed");
        put_str(r, "agentId", ok ? agent_id : NULL);
        put_str(r, "error", ok ? NULL : error);
    }
    put_time(sc->doc, "lastRunAt", now);
}

static int agents_run(void *ctx, const cJSON *target, const char *prompt, char agent_out[37], char *err, size_t errcap) {
    hola_host_agents_t *a = ctx;
    const char *type = hola_host_json_str(target, "type");
    if (!a) {
        set_err(err, errcap, "Scheduled runs need the agents module");
        return -1;
    }
    if (type && strcmp(type, "agent") == 0) {
        const char *agent = hola_host_json_str(target, "agentId");
        if (!agent) {
            set_err(err, errcap, "Agent not found");
            return -1;
        }
        if (hola_host_agents_send_prompt(a, agent, prompt, err, errcap) != 0) {
            if (!err[0]) set_err(err, errcap, "Agent not found");
            return -1;
        }
        snprintf(agent_out, 37, "%s", agent);
        return 0;
    }
    if (type && strcmp(type, "new-agent") == 0) {
        const cJSON *config = member(target, "config");
        return hola_host_agents_run_prompt(a, hola_host_json_str(config, "cwd"), hola_host_json_str(config, "model"), prompt,
                                           agent_out, err, errcap);
    }
    set_err(err, errcap, "Unknown schedule target");
    return -1;
}

static int run_target(hola_host_schedules_t *s, const cJSON *target, const char *prompt, char agent[37], char *err, size_t errcap) {
    return s->run_fn(s->run_ctx, target, prompt, agent, err, errcap);
}

static sched_t *find_locked(hola_host_schedules_t *s, const char *id) {
    if (!id) return NULL;
    for (sched_t *sc = s->list; sc; sc = sc->next)
        if (strcmp(sc->id, id) == 0) return sc;
    return NULL;
}

static cJSON *summary_of(const cJSON *doc) {
    cJSON *o = cJSON_Duplicate((cJSON *)doc, 1);
    if (o) cJSON_DeleteItemFromObjectCaseSensitive(o, "runs");
    return o;
}

static void persist_locked(hola_host_schedules_t *s) {
    if (!s->path) return;
    cJSON *root = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(root, "schedules");
    cJSON_AddNumberToObject(root, "version", 1);
    for (sched_t *sc = s->list; sc; sc = sc->next) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddItemToObject(e, "schedule", cJSON_Duplicate(sc->doc, 1));
        cJSON_AddNumberToObject(e, "firedRuns", sc->fired);
        cJSON_AddItemToArray(arr, e);
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) return;
    if (hola_host_write_private_file(s->path, text) != 0) fprintf(stderr, "[hola-host] could not save schedules to %s\n", s->path);
    cJSON_free(text);
}

static void load(hola_host_schedules_t *s, long long now) {
    char *text = s->path ? hola_host_read_text_file(s->path) : NULL;
    cJSON *root, *e;
    if (!text) return;
    root = cJSON_Parse(text);
    free(text);
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(root, "schedules")) {
        const cJSON *doc = member(e, "schedule");
        const char *id = hola_host_json_str(doc, "id");
        if (!id || strlen(id) >= 37) continue;
        sched_t *sc = calloc(1, sizeof *sc);
        if (!sc) break;
        snprintf(sc->id, sizeof sc->id, "%s", id);
        sc->doc = cJSON_Duplicate((cJSON *)doc, 1);
        sc->created_ms = doc_time(doc, "createdAt");
        sc->expires_ms = doc_time(doc, "expiresAt");
        sc->next_ms = doc_time(doc, "nextRunAt");
        sc->fired = cJSON_IsNumber(member(e, "firedRuns")) ? (int)member(e, "firedRuns")->valuedouble : 0;
        if (!sc->doc) {
            free(sc);
            break;
        }
        if (!runs_of(sc)) cJSON_AddItemToObject(sc->doc, "runs", cJSON_CreateArray());
        cJSON *r;
        cJSON_ArrayForEach(r, runs_of(sc)) {
            if (hola_host_json_str(r, "status") && strcmp(hola_host_json_str(r, "status"), "running") == 0) {
                put_time(r, "endedAt", now);
                put_str(r, "status", "failed");
                put_str(r, "error", STOPPED_TEXT);
            }
        }
        if (!s->list) {
            s->list = sc;
        } else {
            sched_t *last = s->list;
            while (last->next) last = last->next;
            last->next = sc;
        }
        if (status_is(sc->doc, "active") && sc->next_ms == 0) reschedule(sc, now);
    }
    cJSON_Delete(root);
}

static long long earliest_locked(const hola_host_schedules_t *s) {
    long long best = 0;
    for (const sched_t *sc = s->list; sc; sc = sc->next)
        if (sc->next_ms > 0 && sc->in_flight == 0 && (best == 0 || sc->next_ms < best)) best = sc->next_ms;
    return best;
}

static void skip_missed_locked(sched_t *sc, long long now) {
    long long occ = sc->next_ms;
    int recorded = 0;
    while (occ > 0 && occ <= now && (!sc->expires_ms || occ <= sc->expires_ms) && recorded < MAX_RUNS) {
        char rid[37];
        hola_host_uuid(rid);
        add_run(sc, run_new(rid, occ, occ, occ, "failed", NULL, SKIPPED_TEXT));
        occ = next_after(sc, occ);
        recorded++;
    }
    if (occ > 0 && occ <= now) occ = next_after(sc, now);
    set_next(sc, occ, max_runs_of(sc));
}

int hola_host_schedules_poll(hola_host_schedules_t *s) {
    int fired = 0;
    if (!s) return 0;
    for (;;) {
        char id[37], run_id[37], agent[37] = "", err[256] = "";
        cJSON *target;
        char *prompt;
        long long due, now, nx;
        sched_t *sc = NULL;
        int rc;

        pthread_mutex_lock(&s->mu);
        now = clock_ms(s);
        for (sched_t *x = s->list; x; x = x->next)
            if (x->next_ms > 0 && x->next_ms <= now && x->in_flight == 0) { sc = x; break; }
        if (!sc) {
            pthread_mutex_unlock(&s->mu);
            break;
        }
        due = sc->next_ms;
        if (now - due > GRACE_MS) {
            skip_missed_locked(sc, now);
            persist_locked(s);
            pthread_mutex_unlock(&s->mu);
            continue;
        }
        snprintf(id, sizeof id, "%s", sc->id);
        hola_host_uuid(run_id);
        add_run(sc, run_new(run_id, due, now, 0, "running", NULL, NULL));
        sc->fired++;
        nx = next_after(sc, due);
        if (nx <= now) nx = next_after(sc, now);
        set_next(sc, nx, max_runs_of(sc));
        target = cJSON_Duplicate(member(sc->doc, "target"), 1);
        prompt = strdup(hola_host_json_str(sc->doc, "prompt") ? hola_host_json_str(sc->doc, "prompt") : "");
        sc->in_flight++;
        persist_locked(s);
        pthread_mutex_unlock(&s->mu);

        rc = prompt ? run_target(s, target, prompt, agent, err, sizeof err) : -1;
        if (!prompt) set_err(err, sizeof err, "out of memory");
        pthread_mutex_lock(&s->mu);
        sc = find_locked(s, id);
        if (sc) {
            finish_run(sc, run_id, clock_ms(s), rc == 0, agent, err);
            sc->in_flight--;
            persist_locked(s);
        }
        pthread_mutex_unlock(&s->mu);
        cJSON_Delete(target);
        free(prompt);
        fired++;
    }
    return fired;
}

static void *loop_main(void *arg) {
    hola_host_schedules_t *s = arg;
    while (!atomic_load(&s->stop)) {
        struct timespec ts;
        long long wait_ms = 1000, next;
        hola_host_schedules_poll(s);
        pthread_mutex_lock(&s->mu);
        if (!atomic_load(&s->stop)) {
            next = earliest_locked(s);
            if (next > 0) {
                wait_ms = next - clock_ms(s);
                if (wait_ms > 1000) wait_ms = 1000;
                if (wait_ms < 100) wait_ms = 100;
            }
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += wait_ms / 1000;
            ts.tv_nsec += (wait_ms % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&s->cv, &s->mu, &ts);
        }
        pthread_mutex_unlock(&s->mu);
    }
    return NULL;
}

void hola_host_schedules_start(hola_host_schedules_t *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    if (!s->started && pthread_create(&s->thread, NULL, loop_main, s) == 0) s->started = 1;
    pthread_mutex_unlock(&s->mu);
}

hola_host_schedules_t *hola_host_schedules_new(hola_host_agents_t *agents, const hola_host_schedules_config_t *cfg) {
    hola_host_schedules_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->agents = agents;
    s->path = cfg && cfg->path && *cfg->path ? strdup(cfg->path) : NULL;
    s->now_fn = cfg ? cfg->now_ms : NULL;
    s->clock_ctx = cfg ? cfg->clock_ctx : NULL;
    s->run_fn = cfg && cfg->run ? cfg->run : agents_run;
    s->run_ctx = cfg && cfg->run ? cfg->run_ctx : agents;
    pthread_mutex_init(&s->mu, NULL);
    pthread_cond_init(&s->cv, NULL);
    atomic_init(&s->stop, 0);
    pthread_mutex_lock(&s->mu);
    load(s, clock_ms(s));
    pthread_mutex_unlock(&s->mu);
    return s;
}

void hola_host_schedules_free(hola_host_schedules_t *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    atomic_store(&s->stop, 1);
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    if (s->started) pthread_join(s->thread, NULL);
    while (s->list) {
        sched_t *sc = s->list;
        s->list = sc->next;
        cJSON_Delete(sc->doc);
        free(sc);
    }
    free(s->path);
    pthread_mutex_destroy(&s->mu);
    pthread_cond_destroy(&s->cv);
    free(s);
}

static void free_for_slot(void *p) { hola_host_schedules_free(p); }

hola_host_schedules_t *hola_host_schedules_attach(hola_host_agents_t *agents, const hola_host_schedules_config_t *cfg) {
    hola_host_schedules_t *s = agents ? hola_host_agents_schedules(agents) : NULL;
    if (s) return s;
    s = hola_host_schedules_new(agents, cfg);
    if (s && agents) hola_host_agents_set_schedules(agents, s, free_for_slot);
    return s;
}

hola_host_schedules_t *hola_host_schedules_get(hola_host_agents_t *agents) {
    static pthread_mutex_t get_mu = PTHREAD_MUTEX_INITIALIZER;
    const char *state = hola_host_agents_state_path(agents);
    hola_host_schedules_config_t cfg;
    char path[1100];
    hola_host_schedules_t *s;
    size_t dir;

    if (!agents) return NULL;
    pthread_mutex_lock(&get_mu);
    s = hola_host_agents_schedules(agents);
    if (!s) {
        memset(&cfg, 0, sizeof cfg);
        if (state) {
            const char *slash = strrchr(state, '/');
            dir = slash ? (size_t)(slash - state) + 1 : 0;
            snprintf(path, sizeof path, "%.*s%s", (int)dir, state, SCHEDULES_FILE);
            cfg.path = path;
        }
        s = hola_host_schedules_attach(agents, &cfg);
        hola_host_schedules_start(s);
    }
    pthread_mutex_unlock(&get_mu);
    return s;
}

static cJSON *parse_cadence(const cJSON *c, char *err, size_t cap) {
    const char *type = hola_host_json_str(c, "type");
    cJSON *out;
    if (!type) return set_err(err, cap, "cadence is required"), NULL;
    if (strcmp(type, "every") == 0) {
        const cJSON *ev = member(c, "everyMs");
        if (!cJSON_IsNumber(ev) || ev->valuedouble < 1 || ev->valuedouble > 1e15 || floor(ev->valuedouble) != ev->valuedouble) {
            set_err(err, cap, "everyMs must be a positive integer");
            return NULL;
        }
        out = cJSON_CreateObject();
        cJSON_AddStringToObject(out, "type", "every");
        cJSON_AddNumberToObject(out, "everyMs", ev->valuedouble);
        return out;
    }
    if (strcmp(type, "cron") == 0) {
        const char *expr = hola_host_json_str(c, "expression");
        const char *tz = hola_host_json_str(c, "timezone");
        hola_cron_t cron;
        char *norm = expr ? trimmed(expr) : NULL, *tz_norm = tz ? trimmed(tz) : NULL;
        if (!norm || !*norm) { free(norm); free(tz_norm); set_err(err, cap, "expression is required"); return NULL; }
        if (hola_cron_parse(norm, &cron, err, cap) != 0) { free(norm); free(tz_norm); return NULL; }
        if (tz_norm && !hola_cron_valid_timezone(tz_norm)) { free(norm); free(tz_norm); set_err(err, cap, "Unknown timezone"); return NULL; }
        out = cJSON_CreateObject();
        cJSON_AddStringToObject(out, "type", "cron");
        cJSON_AddStringToObject(out, "expression", norm);
        if (tz_norm) cJSON_AddStringToObject(out, "timezone", tz_norm);
        free(norm);
        free(tz_norm);
        return out;
    }
    set_err(err, cap, "cadence type must be every or cron");
    return NULL;
}

static cJSON *parse_target(const cJSON *t, char *err, size_t cap) {
    const char *type = hola_host_json_str(t, "type");
    cJSON *out;
    if (!type) return set_err(err, cap, "target is required"), NULL;
    if (strcmp(type, "agent") == 0) {
        const char *agent = hola_host_json_str(t, "agentId");
        if (!agent || !*agent) return set_err(err, cap, "agentId is required"), NULL;
        out = cJSON_CreateObject();
        cJSON_AddStringToObject(out, "type", "agent");
        cJSON_AddStringToObject(out, "agentId", agent);
        return out;
    }
    if (strcmp(type, "new-agent") == 0) {
        const cJSON *config = member(t, "config");
        if (!hola_host_json_str(config, "provider")) return set_err(err, cap, "config.provider is required"), NULL;
        if (!hola_host_json_str(config, "cwd")) return set_err(err, cap, "config.cwd is required"), NULL;
        out = cJSON_CreateObject();
        cJSON_AddStringToObject(out, "type", "new-agent");
        cJSON_AddItemToObject(out, "config", cJSON_Duplicate((cJSON *)config, 1));
        return out;
    }
    set_err(err, cap, "Schedules run a prompt in a new agent or an existing agent");
    return NULL;
}

static int parse_max_runs(const cJSON *req, int *out) {
    const cJSON *m = member(req, "maxRuns");
    *out = 0;
    if (!m || cJSON_IsNull(m)) return 0;
    if (!cJSON_IsNumber(m) || m->valuedouble < 1 || m->valuedouble > 1e9 || floor(m->valuedouble) != m->valuedouble) return -1;
    *out = (int)m->valuedouble;
    return 0;
}

static int parse_expiry(const cJSON *req, long long *ms) {
    const cJSON *e = member(req, "expiresAt");
    *ms = 0;
    if (!e || cJSON_IsNull(e)) return 0;
    if (!cJSON_IsString(e) || hola_host_parse_iso_ms(e->valuestring, ms) != 0) return -1;
    return 0;
}

cJSON *hola_host_schedules_create(hola_host_schedules_t *s, const cJSON *req, char *err, size_t errcap) {
    const char *prompt = hola_host_json_str(req, "prompt"), *name = hola_host_json_str(req, "name");
    const cJSON *run_flag = member(req, "runOnCreate");
    cJSON *cadence, *target;
    int max_runs = 0, run_now = cJSON_IsTrue((cJSON *)run_flag);
    long long expires = 0, now;
    char id[37];
    sched_t *sc;

    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    if (!prompt || !*prompt) return set_err(err, errcap, "prompt is required"), NULL;
    if (!member(req, "cadence")) return set_err(err, errcap, "cadence is required"), NULL;
    cadence = parse_cadence(member(req, "cadence"), err, errcap);
    if (!cadence) return NULL;
    target = parse_target(member(req, "target"), err, errcap);
    if (!target) { cJSON_Delete(cadence); return NULL; }
    if (parse_max_runs(req, &max_runs) != 0) { cJSON_Delete(cadence); cJSON_Delete(target); return set_err(err, errcap, "maxRuns must be a positive integer"), NULL; }
    if (parse_expiry(req, &expires) != 0) { cJSON_Delete(cadence); cJSON_Delete(target); return set_err(err, errcap, "expiresAt must be an ISO timestamp"), NULL; }

    sc = calloc(1, sizeof *sc);
    if (!sc) { cJSON_Delete(cadence); cJSON_Delete(target); return set_err(err, errcap, "out of memory"), NULL; }
    hola_host_uuid(id);
    snprintf(sc->id, sizeof sc->id, "%s", id);
    sc->doc = cJSON_CreateObject();
    cJSON_AddStringToObject(sc->doc, "id", id);
    put_str(sc->doc, "name", name);
    cJSON_AddStringToObject(sc->doc, "prompt", prompt);
    cJSON_AddItemToObject(sc->doc, "cadence", cadence);
    cJSON_AddItemToObject(sc->doc, "target", target);
    cJSON_AddStringToObject(sc->doc, "status", "active");
    pthread_mutex_lock(&s->mu);
    now = clock_ms(s);
    sc->created_ms = now;
    sc->expires_ms = expires;
    put_time(sc->doc, "createdAt", now);
    put_time(sc->doc, "updatedAt", now);
    put_str(sc->doc, "nextRunAt", NULL);
    put_str(sc->doc, "lastRunAt", NULL);
    put_str(sc->doc, "pausedAt", NULL);
    put_str(sc->doc, "expiresAt", expires ? hola_host_json_str(req, "expiresAt") : NULL);
    if (max_runs) cJSON_AddNumberToObject(sc->doc, "maxRuns", max_runs);
    else put(sc->doc, "maxRuns", cJSON_CreateNull());
    cJSON_AddItemToObject(sc->doc, "runs", cJSON_CreateArray());
    sc->next = s->list;
    s->list = sc;
    reschedule(sc, now);
    persist_locked(s);
    pthread_mutex_unlock(&s->mu);

    if (run_now) {
        char err2[256] = "";
        cJSON *r = hola_host_schedules_run_once(s, id, err2, sizeof err2);
        cJSON_Delete(r);
    }
    pthread_mutex_lock(&s->mu);
    sc = find_locked(s, id);
    cJSON *out = sc ? summary_of(sc->doc) : NULL;
    pthread_mutex_unlock(&s->mu);
    if (!out) set_err(err, errcap, "Schedule not found");
    return out;
}

cJSON *hola_host_schedules_update(hola_host_schedules_t *s, const cJSON *req, char *err, size_t errcap) {
    const char *id = hola_host_json_str(req, "scheduleId");
    const cJSON *name = member(req, "name"), *prompt = member(req, "prompt"), *cad = member(req, "cadence");
    const cJSON *agent_cfg = member(req, "newAgentConfig"), *exp = member(req, "expiresAt");
    cJSON *cadence = NULL, *out = NULL;
    int max_runs = 0, max_set = member(req, "maxRuns") != NULL;
    long long expires = 0;
    sched_t *sc;

    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    if (!id) return set_err(err, errcap, "Schedule not found"), NULL;
    if (prompt && (!cJSON_IsString(prompt) || !*prompt->valuestring)) return set_err(err, errcap, "prompt must not be empty"), NULL;
    if (name && !cJSON_IsNull(name) && !cJSON_IsString(name)) return set_err(err, errcap, "name must be a string"), NULL;
    if (cad && !(cadence = parse_cadence(cad, err, errcap))) return NULL;
    if (max_set && parse_max_runs(req, &max_runs) != 0) { cJSON_Delete(cadence); return set_err(err, errcap, "maxRuns must be a positive integer"), NULL; }
    if (exp && parse_expiry(req, &expires) != 0) { cJSON_Delete(cadence); return set_err(err, errcap, "expiresAt must be an ISO timestamp"), NULL; }

    pthread_mutex_lock(&s->mu);
    sc = find_locked(s, id);
    if (!sc) { pthread_mutex_unlock(&s->mu); cJSON_Delete(cadence); return set_err(err, errcap, "Schedule not found"), NULL; }
    const char *target_type = hola_host_json_str(member(sc->doc, "target"), "type");
    if (agent_cfg && !(target_type && strcmp(target_type, "new-agent") == 0)) {
        pthread_mutex_unlock(&s->mu);
        cJSON_Delete(cadence);
        return set_err(err, errcap, "newAgentConfig applies to schedules that start new agents"), NULL;
    }
    if (name) put_str(sc->doc, "name", cJSON_IsString(name) ? name->valuestring : NULL);
    if (prompt) put_str(sc->doc, "prompt", prompt->valuestring);
    if (cadence) put(sc->doc, "cadence", cadence);
    if (agent_cfg) {
        cJSON *config = cJSON_GetObjectItemCaseSensitive(member(sc->doc, "target"), "config");
        const cJSON *v;
        if (cJSON_IsObject(agent_cfg) && config) {
            static const char *const KEYS[] = {"provider", "model", "modeId", "thinkingOptionId", "archiveOnFinish", "isolation", "cwd"};
            for (size_t k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
                v = member(agent_cfg, KEYS[k]);
                if (!v) continue;
                if (cJSON_IsNull(v)) cJSON_DeleteItemFromObjectCaseSensitive(config, KEYS[k]);
                else put(config, KEYS[k], cJSON_Duplicate((cJSON *)v, 1));
            }
        }
    }
    if (max_set) {
        put(sc->doc, "maxRuns", max_runs ? cJSON_CreateNumber(max_runs) : cJSON_CreateNull());
    }
    if (exp) {
        sc->expires_ms = expires;
        put_str(sc->doc, "expiresAt", cJSON_IsString(exp) ? exp->valuestring : NULL);
    }
    long long now = clock_ms(s);
    put_time(sc->doc, "updatedAt", now);
    if (cadence || max_set || exp) reschedule(sc, now);
    persist_locked(s);
    out = cJSON_Duplicate(sc->doc, 1);
    pthread_mutex_unlock(&s->mu);
    return out;
}

cJSON *hola_host_schedules_inspect(hola_host_schedules_t *s, const char *id, char *err, size_t errcap) {
    cJSON *out = NULL;
    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    pthread_mutex_lock(&s->mu);
    sched_t *sc = find_locked(s, id);
    if (sc) out = cJSON_Duplicate(sc->doc, 1);
    pthread_mutex_unlock(&s->mu);
    if (!out) set_err(err, errcap, "Schedule not found");
    return out;
}

cJSON *hola_host_schedules_list(hola_host_schedules_t *s) {
    cJSON *arr = cJSON_CreateArray();
    if (!s) return arr;
    pthread_mutex_lock(&s->mu);
    for (sched_t *sc = s->list; sc; sc = sc->next) cJSON_AddItemToArray(arr, summary_of(sc->doc));
    pthread_mutex_unlock(&s->mu);
    return arr;
}

cJSON *hola_host_schedules_runs(hola_host_schedules_t *s, const char *id, char *err, size_t errcap) {
    cJSON *out = NULL;
    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    pthread_mutex_lock(&s->mu);
    sched_t *sc = find_locked(s, id);
    if (sc) out = cJSON_Duplicate(runs_of(sc), 1);
    pthread_mutex_unlock(&s->mu);
    if (!out) set_err(err, errcap, "Schedule not found");
    return out;
}

cJSON *hola_host_schedules_set_paused(hola_host_schedules_t *s, const char *id, int resume, char *err, size_t errcap) {
    cJSON *out = NULL;
    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    pthread_mutex_lock(&s->mu);
    sched_t *sc = find_locked(s, id);
    if (!sc) { pthread_mutex_unlock(&s->mu); return set_err(err, errcap, "Schedule not found"), NULL; }
    if (status_is(sc->doc, "completed")) {
        pthread_mutex_unlock(&s->mu);
        return set_err(err, errcap, "Schedule is completed"), NULL;
    }
    long long now = clock_ms(s);
    if (!resume && status_is(sc->doc, "active")) {
        put_str(sc->doc, "status", "paused");
        put_time(sc->doc, "pausedAt", now);
    } else if (resume && status_is(sc->doc, "paused")) {
        put_str(sc->doc, "status", "active");
        put_str(sc->doc, "pausedAt", NULL);
    }
    put_time(sc->doc, "updatedAt", now);
    reschedule(sc, now);
    persist_locked(s);
    out = summary_of(sc->doc);
    pthread_mutex_unlock(&s->mu);
    return out;
}

int hola_host_schedules_delete(hola_host_schedules_t *s, const char *id, char *err, size_t errcap) {
    sched_t **pp, *sc = NULL;
    if (!s) return set_err(err, errcap, "Schedules are unavailable"), -1;
    pthread_mutex_lock(&s->mu);
    for (pp = &s->list; *pp; pp = &(*pp)->next)
        if (id && strcmp((*pp)->id, id) == 0) { sc = *pp; *pp = sc->next; break; }
    if (sc) {
        cJSON_Delete(sc->doc);
        free(sc);
        persist_locked(s);
    }
    pthread_mutex_unlock(&s->mu);
    if (!sc) return set_err(err, errcap, "Schedule not found"), -1;
    return 0;
}

cJSON *hola_host_schedules_run_once(hola_host_schedules_t *s, const char *id, char *err, size_t errcap) {
    char run_id[37], sid[37], agent[37] = "", run_err[256] = "";
    cJSON *target = NULL, *out = NULL;
    char *prompt = NULL;
    long long now;
    sched_t *sc;

    if (!s) return set_err(err, errcap, "Schedules are unavailable"), NULL;
    pthread_mutex_lock(&s->mu);
    sc = find_locked(s, id);
    if (!sc) { pthread_mutex_unlock(&s->mu); return set_err(err, errcap, "Schedule not found"), NULL; }
    now = clock_ms(s);
    snprintf(sid, sizeof sid, "%s", sc->id);
    hola_host_uuid(run_id);
    add_run(sc, run_new(run_id, now, now, 0, "running", NULL, NULL));
    sc->in_flight++;
    target = cJSON_Duplicate(member(sc->doc, "target"), 1);
    prompt = strdup(hola_host_json_str(sc->doc, "prompt") ? hola_host_json_str(sc->doc, "prompt") : "");
    persist_locked(s);
    pthread_mutex_unlock(&s->mu);

    int rc = prompt ? run_target(s, target, prompt, agent, run_err, sizeof run_err) : -1;
    if (!prompt) set_err(run_err, sizeof run_err, "out of memory");

    pthread_mutex_lock(&s->mu);
    sc = find_locked(s, sid);
    if (sc) {
        sc->in_flight--;
        finish_run(sc, run_id, clock_ms(s), rc == 0, agent, run_err);
        put_time(sc->doc, "updatedAt", clock_ms(s));
        persist_locked(s);
        out = cJSON_Duplicate(sc->doc, 1);
    }
    pthread_mutex_unlock(&s->mu);
    cJSON_Delete(target);
    free(prompt);
    if (!out) return set_err(err, errcap, "Schedule not found"), NULL;
    if (rc != 0) set_err(err, errcap, run_err);
    return out;
}
