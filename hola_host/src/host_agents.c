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

#include "host_b64.h"
#include "host_policy.h"
#include "host_session_internal.h"
#include "host_timeline_map.h"

#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PROVIDER "hola"
#define TITLE_MAX 60

typedef enum { ST_INITIALIZING, ST_IDLE, ST_RUNNING } agent_status_t;

typedef struct {
    int seq;
    char *timestamp;
    char *turn_id;
    cJSON *item;
} tl_entry_t;

typedef struct waiter {
    struct waiter *next;
    hola_host_client_t *client;
    char *request_id;
    long long deadline_ms;
} waiter_t;

typedef struct perm {
    struct perm *next;
    char id[37];
    cJSON *rpc_id;
    cJSON *request;
} perm_t;

typedef struct agent {
    struct agent *next;
    char id[37];
    char *workspace_id, *cwd, *model, *mode_id, *thread_id, *title;
    char *prime;
    char created_at[32], updated_at[32];
    char *last_user_message_at;
    agent_status_t status;
    char *turn_id, *turn_started_at;
    int turn_counter;
    unsigned backend_gen;
    cJSON *last_usage;
    int requires_attention;
    char *attention_reason, *attention_ts;
    char epoch[37];
    int next_seq;
    tl_entry_t *tl;
    size_t tl_n, tl_cap;
    hola_host_map_t *map;
    waiter_t *waiters;
    perm_t *perms;
    char *queued;
    cJSON *queued_images, *queued_attachments;
    long long update_seq;
    char *archived_at;
} agent_t;

typedef struct tl_sub {
    struct tl_sub *next;
    char agent_id[37];
    char sub_id[37];
} tl_sub_t;

struct hola_host_client {
    struct hola_host_client *next;
    hola_host_emit_fn emit;
    void *ctx;
    char agents_sub[37], workspaces_sub[37];
    tl_sub_t *timeline_subs;
};

typedef struct pending {
    struct pending *next;
    long id;
    int done;
    cJSON *msg;
} pending_t;

struct hola_host_agents {
    hola_host_store_t *store;
    hola_host_agents_config_t cfg;
    pthread_mutex_t mu;
    agent_t *agents;
    hola_host_client_t *clients;
    long long agent_seq;

    pthread_mutex_t be_mu;
    hola_host_backend_t *backend;
    unsigned backend_gen;
    int backend_dead;

    pthread_mutex_t rpc_mu;
    pthread_cond_t rpc_cv;
    pending_t *pending;
    long next_id;
    pthread_cond_t idle_cv;
    int bg_pending, closing;
    pthread_t reaper;
    int reaper_started;
    char *default_model;
    cJSON *models;
    time_t models_at;
    void *ext;
    void (*ext_destroy)(void *);
    void *terminals;
    void (*terminals_destroy)(void *);
    void *schedules;
    void (*schedules_destroy)(void *);
};

static void iso_now(char out[32]) {
    struct timespec ts;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &ts);
    gmtime_r(&ts.tv_sec, &tm);
    size_t n = strftime(out, 32, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(out + n, 32 - n, ".%03ldZ", ts.tv_nsec / 1000000);
}

static char *dupstr(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *c = malloc(n);
    if (c) memcpy(c, s, n);
    return c;
}

static const char *jstr(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static const cJSON *jobj(const cJSON *o, const char *key) {
    return cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
}

static void setstr(char **dst, const char *v) {
    char *n = dupstr(v);
    free(*dst);
    *dst = n;
}

static long long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static cJSON *agent_snapshot(const agent_t *g);
static cJSON *last_message_json(const agent_t *g);
static void send_session(hola_host_client_t *c, const char *type, cJSON *payload);

static void *waiter_reaper_main(void *arg) {
    hola_host_agents_t *a = arg;
    for (;;) {
        struct timespec ts = {0, 200 * 1000000L};
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&a->mu);
        if (a->closing) { a->bg_pending--; pthread_cond_broadcast(&a->idle_cv); pthread_mutex_unlock(&a->mu); return NULL; }
        long long now = mono_ms();
        for (agent_t *g = a->agents; g; g = g->next) {
            for (waiter_t **pw = &g->waiters; *pw;) {
                waiter_t *w = *pw;
                if (!w->deadline_ms || w->deadline_ms > now) { pw = &w->next; continue; }
                *pw = w->next;
                cJSON *p = cJSON_CreateObject();
                cJSON_AddStringToObject(p, "requestId", w->request_id ? w->request_id : "");
                cJSON_AddStringToObject(p, "status", "timeout");
                cJSON_AddItemToObject(p, "final", agent_snapshot(g));
                cJSON_AddNullToObject(p, "error");
                cJSON_AddItemToObject(p, "lastMessage", last_message_json(g));
                send_session(w->client, "wait_for_finish_response", p);
                free(w->request_id);
                free(w);
            }
        }
        pthread_mutex_unlock(&a->mu);
    }
}

static void reaper_ensure_locked(hola_host_agents_t *a) {
    if (a->reaper_started) return;
    if (pthread_create(&a->reaper, NULL, waiter_reaper_main, a) != 0) return;
    a->reaper_started = 1;
    a->bg_pending++;
}

static cJSON *capabilities_json(void) {
    return cJSON_Parse("{\"supportsStreaming\":true,\"supportsSessionPersistence\":false,\"supportsSessionListing\":false,"
                       "\"supportsDynamicModes\":false,\"supportsMcpServers\":true,\"supportsReasoningStream\":true,"
                       "\"supportsToolInvocations\":true,\"supportsRewindConversation\":false,\"supportsRewindFiles\":false,"
                       "\"supportsRewindBoth\":false}");
}

static cJSON *modes_json(void) {

    return cJSON_Parse("[{\"id\":\"auto\",\"label\":\"Hola permissions\","
                       "\"description\":\"Approval rules come from your Hola configuration on this computer.\"}]");
}

static const char *status_name(agent_status_t s) {
    return s == ST_RUNNING ? "running" : s == ST_IDLE ? "idle" : "initializing";
}

static cJSON *agent_snapshot(const agent_t *g) {
    cJSON *o = cJSON_CreateObject(), *rt, *ac, *pe, *md;
    cJSON_AddStringToObject(o, "id", g->id);
    cJSON_AddStringToObject(o, "provider", PROVIDER);
    cJSON_AddStringToObject(o, "cwd", g->cwd);
    cJSON_AddStringToObject(o, "workspaceId", g->workspace_id);
    cJSON_AddStringToObject(o, "model", g->model);
    cJSON_AddNullToObject(o, "thinkingOptionId");
    cJSON_AddNullToObject(o, "effectiveThinkingOptionId");
    rt = cJSON_AddObjectToObject(o, "runtimeInfo");
    cJSON_AddStringToObject(rt, "provider", PROVIDER);
    cJSON_AddStringToObject(rt, "sessionId", g->thread_id ? g->thread_id : "");
    cJSON_AddStringToObject(rt, "model", g->model);
    cJSON_AddNullToObject(rt, "thinkingOptionId");
    cJSON_AddStringToObject(rt, "modeId", g->mode_id);
    cJSON_AddStringToObject(o, "createdAt", g->created_at);
    cJSON_AddStringToObject(o, "updatedAt", g->updated_at);
    if (g->last_user_message_at) cJSON_AddStringToObject(o, "lastUserMessageAt", g->last_user_message_at);
    else cJSON_AddNullToObject(o, "lastUserMessageAt");
    cJSON_AddStringToObject(o, "status", status_name(g->status));
    if (g->status == ST_RUNNING && g->turn_id) {
        ac = cJSON_AddObjectToObject(o, "activeTurn");
        cJSON_AddStringToObject(ac, "turnId", g->turn_id);
        cJSON_AddStringToObject(ac, "startedAt", g->turn_started_at ? g->turn_started_at : g->updated_at);
    } else {
        cJSON_AddNullToObject(o, "activeTurn");
    }
    cJSON_AddItemToObject(o, "capabilities", capabilities_json());
    cJSON_AddStringToObject(o, "currentModeId", g->mode_id);
    cJSON_AddItemToObject(o, "availableModes", modes_json());
    cJSON_AddArrayToObject(o, "features");
    {
        cJSON *pp = cJSON_AddArrayToObject(o, "pendingPermissions");
        for (perm_t *q = g->perms; q; q = q->next) cJSON_AddItemToArray(pp, cJSON_Duplicate(q->request, 1));
    }
    pe = cJSON_AddObjectToObject(o, "persistence");
    cJSON_AddStringToObject(pe, "provider", PROVIDER);
    cJSON_AddStringToObject(pe, "sessionId", g->thread_id ? g->thread_id : "");
    cJSON_AddStringToObject(pe, "nativeHandle", g->thread_id ? g->thread_id : "");
    md = cJSON_AddObjectToObject(pe, "metadata");
    cJSON_AddStringToObject(md, "provider", "codex");
    cJSON_AddStringToObject(md, "cwd", g->cwd);
    if (g->title) cJSON_AddStringToObject(md, "title", g->title); else cJSON_AddNullToObject(md, "title");
    cJSON_AddStringToObject(md, "threadId", g->thread_id ? g->thread_id : "");
    cJSON_AddStringToObject(md, "model", g->model);
    cJSON_AddNullToObject(md, "thinkingOptionId");
    cJSON_AddArrayToObject(md, "asyncQuestions");
    if (g->title) cJSON_AddStringToObject(o, "title", g->title); else cJSON_AddNullToObject(o, "title");
    cJSON_AddObjectToObject(o, "labels");
    if (g->last_usage) cJSON_AddItemToObject(o, "lastUsage", cJSON_Duplicate(g->last_usage, 1));
    cJSON_AddBoolToObject(o, "requiresAttention", g->requires_attention);
    if (g->attention_reason) cJSON_AddStringToObject(o, "attentionReason", g->attention_reason);
    else cJSON_AddNullToObject(o, "attentionReason");
    if (g->attention_ts) cJSON_AddStringToObject(o, "attentionTimestamp", g->attention_ts);
    else cJSON_AddNullToObject(o, "attentionTimestamp");
    if (g->archived_at) cJSON_AddStringToObject(o, "archivedAt", g->archived_at); else cJSON_AddNullToObject(o, "archivedAt");
    return o;
}

static cJSON *project_json(const hola_host_agents_t *a, const agent_t *g) {
    cJSON *p = hola_host_store_project_summary(a->store, g->workspace_id);
    return p ? p : cJSON_CreateNull();
}

static void send_session(hola_host_client_t *c, const char *type, cJSON *payload) {
    cJSON *o = cJSON_CreateObject(), *msg;
    cJSON_AddStringToObject(o, "type", "session");
    msg = cJSON_AddObjectToObject(o, "message");
    cJSON_AddStringToObject(msg, "type", type);
    cJSON_AddItemToObject(msg, "payload", payload ? payload : cJSON_CreateObject());
    char *text = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (text) {
        if (c->emit) c->emit(c->ctx, text, strlen(text));
        cJSON_free(text);
    }
}

hola_host_client_t *hola_host_agents_client_add(hola_host_agents_t *a, hola_host_emit_fn emit, void *ctx) {
    if (!a) return NULL;
    hola_host_client_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->emit = emit;
    c->ctx = ctx;
    pthread_mutex_lock(&a->mu);
    c->next = a->clients;
    a->clients = c;
    pthread_mutex_unlock(&a->mu);
    return c;
}

void hola_host_agents_client_remove(hola_host_agents_t *a, hola_host_client_t *c) {
    if (!a || !c) return;
    pthread_mutex_lock(&a->mu);
    for (hola_host_client_t **pp = &a->clients; *pp; pp = &(*pp)->next)
        if (*pp == c) { *pp = c->next; break; }
    for (agent_t *g = a->agents; g; g = g->next)
        for (waiter_t **pw = &g->waiters; *pw;) {
            if ((*pw)->client == c) { waiter_t *w = *pw; *pw = w->next; free(w->request_id); free(w); }
            else pw = &(*pw)->next;
        }
    pthread_mutex_unlock(&a->mu);
    while (c->timeline_subs) { tl_sub_t *t = c->timeline_subs; c->timeline_subs = t->next; free(t); }
    free(c);
}

static void broadcast_agent_update(hola_host_agents_t *a, agent_t *g) {
    a->agent_seq++;
    g->update_seq = a->agent_seq;
    for (hola_host_client_t *c = a->clients; c; c = c->next) {
        if (!c->agents_sub[0]) continue;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "kind", "upsert");
        cJSON_AddItemToObject(p, "agent", agent_snapshot(g));
        cJSON_AddItemToObject(p, "project", project_json(a, g));
        cJSON_AddStringToObject(p, "generation", hola_host_store_generation(a->store));
        cJSON_AddNumberToObject(p, "seq", (double)a->agent_seq);
        cJSON_AddStringToObject(p, "subscriptionId", c->agents_sub);
        send_session(c, "agent_update", p);
    }
}

static void broadcast_workspace_update(hola_host_agents_t *a, const char *workspace_id) {
    for (hola_host_client_t *c = a->clients; c; c = c->next) {
        if (!c->workspaces_sub[0]) continue;
        cJSON *w = hola_host_store_workspace(a->store, workspace_id);
        if (!w) continue;
        cJSON_DeleteItemFromObjectCaseSensitive(w, "syncSeq");
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "kind", "upsert");
        cJSON_AddItemToObject(p, "workspace", w);
        cJSON_AddStringToObject(p, "generation", hola_host_store_generation(a->store));
        cJSON_AddNumberToObject(p, "seq", (double)hola_host_store_head_seq(a->store));
        cJSON_AddStringToObject(p, "subscriptionId", c->workspaces_sub);
        send_session(c, "workspace_update", p);
    }
}

static void broadcast_stream(hola_host_agents_t *a, const agent_t *g, const cJSON *event, const char *timestamp, int seq) {
    for (hola_host_client_t *c = a->clients; c; c = c->next)
        for (tl_sub_t *t = c->timeline_subs; t; t = t->next) {
            if (strcmp(t->agent_id, g->id) != 0) continue;
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "agentId", g->id);
            cJSON_AddItemToObject(p, "event", cJSON_Duplicate((cJSON *)event, 1));
            cJSON_AddStringToObject(p, "timestamp", timestamp);
            if (seq > 0) {
                cJSON_AddNumberToObject(p, "seq", seq);
                cJSON_AddStringToObject(p, "epoch", g->epoch);
            }
            cJSON_AddStringToObject(p, "subscriptionId", t->sub_id);
            send_session(c, "agent_stream", p);
        }
}

static agent_t *find_agent_locked(hola_host_agents_t *a, const char *id) {
    for (agent_t *g = a->agents; g; g = g->next)
        if (id && strcmp(g->id, id) == 0) return g;
    return NULL;
}

static agent_t *find_by_thread_locked(hola_host_agents_t *a, const char *thread_id) {
    for (agent_t *g = a->agents; g; g = g->next)
        if (thread_id && g->thread_id && strcmp(g->thread_id, thread_id) == 0) return g;
    return NULL;
}

static void perm_free(perm_t *q) {
    if (!q) return;
    cJSON_Delete(q->rpc_id);
    cJSON_Delete(q->request);
    free(q);
}

static void drop_queued(agent_t *g) {
    free(g->queued);
    g->queued = NULL;
    cJSON_Delete(g->queued_images);
    g->queued_images = NULL;
    cJSON_Delete(g->queued_attachments);
    g->queued_attachments = NULL;
}

static void agent_free(agent_t *g) {
    if (!g) return;
    while (g->perms) { perm_t *q = g->perms; g->perms = q->next; perm_free(q); }
    drop_queued(g);
    free(g->workspace_id); free(g->cwd); free(g->model); free(g->mode_id); free(g->thread_id); free(g->title); free(g->prime);
    free(g->last_user_message_at); free(g->turn_id); free(g->turn_started_at); free(g->attention_reason); free(g->attention_ts); free(g->archived_at);
    cJSON_Delete(g->last_usage);
    for (size_t i = 0; i < g->tl_n; i++) { free(g->tl[i].timestamp); free(g->tl[i].turn_id); cJSON_Delete(g->tl[i].item); }
    free(g->tl);
    hola_host_map_free(g->map);
    while (g->waiters) { waiter_t *w = g->waiters; g->waiters = w->next; free(w->request_id); free(w); }
    free(g);
}

static int record_timeline(agent_t *g, const cJSON *event, const char *timestamp, const char *turn_id) {
    const cJSON *item = jobj(event, "item");
    if (!item) return 0;
    if (g->tl_n == g->tl_cap) {
        size_t nc = g->tl_cap ? g->tl_cap * 2 : 64;
        tl_entry_t *n = realloc(g->tl, nc * sizeof *n);
        if (!n) return 0;
        g->tl = n;
        g->tl_cap = nc;
    }
    tl_entry_t *e = &g->tl[g->tl_n++];
    e->seq = ++g->next_seq;
    e->timestamp = dupstr(timestamp);
    e->turn_id = dupstr(turn_id);
    e->item = cJSON_Duplicate((cJSON *)item, 1);
    return e->seq;
}

static void process_event_locked(hola_host_agents_t *a, agent_t *g, cJSON *event);
static void persist_locked(hola_host_agents_t *a);

static cJSON *last_message_json(const agent_t *g) {
    const char *id = NULL;
    size_t first = g->tl_n, i = g->tl_n;
    while (i > 0) {
        const cJSON *it = g->tl[i - 1].item;
        const char *type = jstr(it, "type");
        if (!type) break;
        if (strcmp(type, "assistant_message") == 0) {
            const char *mid = jstr(it, "messageId");
            if (id && (!mid || strcmp(mid, id) != 0)) break;
            id = mid ? mid : "";
            first = i - 1;
        } else if (id) {
            break;
        }
        i--;
    }
    if (first == g->tl_n) return cJSON_CreateNull();
    size_t cap = 1;
    for (size_t k = first; k < g->tl_n; k++) if (jstr(g->tl[k].item, "text")) cap += strlen(jstr(g->tl[k].item, "text"));
    char *buf = malloc(cap);
    if (!buf) return cJSON_CreateNull();
    buf[0] = '\0';
    for (size_t k = first; k < g->tl_n; k++)
        if (strcmp(jstr(g->tl[k].item, "type") ? jstr(g->tl[k].item, "type") : "", "assistant_message") == 0 && jstr(g->tl[k].item, "text"))
            strcat(buf, jstr(g->tl[k].item, "text"));
    cJSON *j = cJSON_CreateString(buf);
    free(buf);
    return j;
}

static void be_on_exit(void *user) {
    hola_host_agents_t *a = user;
    pthread_mutex_lock(&a->rpc_mu);
    a->backend_dead = 1;
    for (pending_t *p = a->pending; p; p = p->next) p->done = 1;
    pthread_cond_broadcast(&a->rpc_cv);
    pthread_mutex_unlock(&a->rpc_mu);

    pthread_mutex_lock(&a->mu);
    for (agent_t *g = a->agents; g; g = g->next)
        if (g->status == ST_RUNNING) {
            cJSON *ev = cJSON_CreateObject();
            cJSON_AddStringToObject(ev, "type", "turn_failed");
            cJSON_AddStringToObject(ev, "provider", PROVIDER);
            cJSON_AddStringToObject(ev, "error", "The Hola agent process exited");
            process_event_locked(a, g, ev);
            cJSON_Delete(ev);
        }
    pthread_mutex_unlock(&a->mu);
}

static void be_send_json(hola_host_agents_t *a, cJSON *msg) {
    char *text = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    if (!text) return;
    pthread_mutex_lock(&a->be_mu);
    if (a->backend && !a->backend_dead) a->backend->send_line(a->backend, text, strlen(text));
    pthread_mutex_unlock(&a->be_mu);
    cJSON_free(text);
}

static int handle_approval_request(hola_host_agents_t *a, const cJSON *m) {
    const cJSON *params = jobj(m, "params"), *id = jobj(m, "id");
    const char *command = jstr(params, "command"), *reason = jstr(params, "reason");
    int taken = 0;
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_by_thread_locked(a, jstr(params, "threadId"));
    if (g) {
        perm_t *q = calloc(1, sizeof *q);
        if (q) {
            hola_host_uuid(q->id);
            q->rpc_id = cJSON_Duplicate((cJSON *)id, 1);
            cJSON *rq = q->request = cJSON_CreateObject();
            cJSON_AddStringToObject(rq, "id", q->id);
            cJSON_AddStringToObject(rq, "provider", PROVIDER);
            cJSON_AddStringToObject(rq, "name", "run_command");
            cJSON_AddStringToObject(rq, "kind", "tool");
            cJSON_AddStringToObject(rq, "title", "Run command");
            cJSON_AddStringToObject(rq, "description", reason ? reason : "The agent wants to run a command");
            cJSON *in = cJSON_AddObjectToObject(rq, "input");
            cJSON_AddStringToObject(in, "command", command ? command : "");
            cJSON *d = cJSON_AddObjectToObject(rq, "detail");
            cJSON_AddStringToObject(d, "type", "shell");
            cJSON_AddStringToObject(d, "command", command ? command : "");
            cJSON_AddStringToObject(d, "cwd", g->cwd ? g->cwd : "");
            cJSON *acts = cJSON_AddArrayToObject(rq, "actions");
            cJSON *ya = cJSON_CreateObject(), *na = cJSON_CreateObject();
            cJSON_AddStringToObject(ya, "id", "allow");
            cJSON_AddStringToObject(ya, "label", "Allow");
            cJSON_AddStringToObject(ya, "behavior", "allow");
            cJSON_AddStringToObject(ya, "variant", "primary");
            cJSON_AddStringToObject(na, "id", "deny");
            cJSON_AddStringToObject(na, "label", "Deny");
            cJSON_AddStringToObject(na, "behavior", "deny");
            cJSON_AddStringToObject(na, "variant", "danger");
            cJSON_AddItemToArray(acts, ya);
            cJSON_AddItemToArray(acts, na);
            q->next = g->perms;
            g->perms = q;
            char now[32];
            iso_now(now);
            g->requires_attention = 1;
            setstr(&g->attention_reason, "permission");
            setstr(&g->attention_ts, now);
            cJSON *ev = cJSON_CreateObject();
            cJSON_AddStringToObject(ev, "type", "permission_requested");
            cJSON_AddStringToObject(ev, "provider", PROVIDER);
            cJSON_AddItemToObject(ev, "request", cJSON_Duplicate(rq, 1));
            broadcast_stream(a, g, ev, now, 0);
            cJSON_Delete(ev);
            for (hola_host_client_t *c = a->clients; c; c = c->next) {
                if (!c->agents_sub[0]) continue;
                cJSON *p = cJSON_CreateObject();
                cJSON_AddStringToObject(p, "subscriptionId", c->agents_sub);
                cJSON_AddStringToObject(p, "agentId", g->id);
                cJSON_AddItemToObject(p, "request", cJSON_Duplicate(rq, 1));
                send_session(c, "agent_permission_request", p);
            }
            hola_host_store_set_workspace_status(a->store, g->workspace_id, "attention");
            broadcast_agent_update(a, g);
            broadcast_workspace_update(a, g->workspace_id);
            taken = 1;
        }
    }
    pthread_mutex_unlock(&a->mu);
    return taken;
}

static void handle_permission_response(hola_host_agents_t *a, const cJSON *msg) {
    const char *agent_id = jstr(msg, "agentId"), *request_id = jstr(msg, "requestId");
    const cJSON *resp = jobj(msg, "response");
    int allow = jstr(resp, "behavior") && strcmp(jstr(resp, "behavior"), "allow") == 0;
    cJSON *rpc_id = NULL;
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, agent_id);
    perm_t **pp = g ? &g->perms : NULL;
    while (pp && *pp && (!request_id || strcmp((*pp)->id, request_id) != 0)) pp = &(*pp)->next;
    if (pp && *pp) {
        perm_t *q = *pp;
        *pp = q->next;
        rpc_id = q->rpc_id;
        q->rpc_id = NULL;
        char now[32];
        iso_now(now);
        cJSON *res = cJSON_CreateObject();
        cJSON_AddStringToObject(res, "behavior", allow ? "allow" : "deny");
        cJSON *ev = cJSON_CreateObject();
        cJSON_AddStringToObject(ev, "type", "permission_resolved");
        cJSON_AddStringToObject(ev, "provider", PROVIDER);
        cJSON_AddStringToObject(ev, "requestId", q->id);
        cJSON_AddItemToObject(ev, "resolution", res);
        broadcast_stream(a, g, ev, now, 0);
        cJSON_Delete(ev);
        for (hola_host_client_t *c = a->clients; c; c = c->next) {
            if (!c->agents_sub[0]) continue;
            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "subscriptionId", c->agents_sub);
            cJSON_AddStringToObject(p, "agentId", g->id);
            cJSON_AddStringToObject(p, "requestId", q->id);
            cJSON *r2 = cJSON_AddObjectToObject(p, "resolution");
            cJSON_AddStringToObject(r2, "behavior", allow ? "allow" : "deny");
            send_session(c, "agent_permission_resolved", p);
        }
        if (!g->perms) {
            g->requires_attention = 0;
            free(g->attention_reason); g->attention_reason = NULL;
            free(g->attention_ts); g->attention_ts = NULL;
            hola_host_store_set_workspace_status(a->store, g->workspace_id, "running");
        }
        broadcast_agent_update(a, g);
        broadcast_workspace_update(a, g->workspace_id);
        perm_free(q);
    }
    pthread_mutex_unlock(&a->mu);
    if (rpc_id) {
        cJSON *r = cJSON_CreateObject(), *result = cJSON_AddObjectToObject(r, "result");
        cJSON_AddItemToObject(r, "id", rpc_id);
        cJSON_AddStringToObject(result, "decision", allow ? "accept" : "decline");
        be_send_json(a, r);
    }
}

static void be_on_line(void *user, const char *line, size_t len) {
    hola_host_agents_t *a = user;
    (void)len;
    cJSON *m = cJSON_Parse(line);
    if (!m) return;
    const cJSON *method = jobj(m, "method"), *id = jobj(m, "id");
    if (cJSON_IsString(method)) {
        if (cJSON_IsNumber(id) || cJSON_IsString(id)) {
            if (strcmp(method->valuestring, "item/commandExecution/requestApproval") == 0 && handle_approval_request(a, m)) {
                cJSON_Delete(m);
                return;
            }

            cJSON *r = cJSON_CreateObject();
            cJSON_AddItemToObject(r, "id", cJSON_Duplicate((cJSON *)id, 1));
            cJSON *e = cJSON_AddObjectToObject(r, "error");
            cJSON_AddNumberToObject(e, "code", -32601);
            cJSON_AddStringToObject(e, "message", "not supported by hola_host");
            be_send_json(a, r);
        } else {
            const cJSON *params = jobj(m, "params");
            const char *tid = jstr(params, "threadId");
            if (!tid) tid = jstr(jobj(params, "thread"), "id");
            pthread_mutex_lock(&a->mu);
            agent_t *g = find_by_thread_locked(a, tid);
            if (g) {
                cJSON *events = cJSON_CreateArray();
                hola_host_map_notification(g->map, m, events);
                cJSON *ev;
                cJSON_ArrayForEach(ev, events) process_event_locked(a, g, ev);
                cJSON_Delete(events);
            }
            pthread_mutex_unlock(&a->mu);
        }
    } else if (cJSON_IsNumber(id)) {
        pthread_mutex_lock(&a->rpc_mu);
        for (pending_t *p = a->pending; p; p = p->next)
            if (p->id == (long)id->valuedouble && !p->done) {
                p->msg = m;
                m = NULL;
                p->done = 1;
                break;
            }
        pthread_cond_broadcast(&a->rpc_cv);
        pthread_mutex_unlock(&a->rpc_mu);
    }
    cJSON_Delete(m);
}

static hola_host_backend_t *spawn_agent(const hola_host_agents_config_t *cfg, hola_host_backend_line_fn on_line,
                                        hola_host_backend_exit_fn on_exit, void *cb_user) {
    static const char *const dflt[] = {"hola-coder", "-d", NULL};
    return hola_host_backend_spawn_env(cfg->agent_argv ? cfg->agent_argv : dflt, cfg->agent_cwd, cfg->agent_env,
                                       cfg->agent_env_replace, on_line, on_exit, cb_user);
}

static cJSON *rpc_call(hola_host_agents_t *a, const char *method, cJSON *params, char *err, size_t errcap) {
    pending_t p = {0};
    int timeout = a->cfg.rpc_timeout_ms > 0 ? a->cfg.rpc_timeout_ms : 30000;
    pthread_mutex_lock(&a->rpc_mu);
    if (a->backend_dead) {
        pthread_mutex_unlock(&a->rpc_mu);
        cJSON_Delete(params);
        if (err) snprintf(err, errcap, "the Hola agent process is not running");
        return NULL;
    }
    p.id = ++a->next_id;
    p.next = a->pending;
    a->pending = &p;
    pthread_mutex_unlock(&a->rpc_mu);

    cJSON *req = cJSON_CreateObject();
    cJSON_AddNumberToObject(req, "id", (double)p.id);
    cJSON_AddStringToObject(req, "method", method);
    cJSON_AddItemToObject(req, "params", params ? params : cJSON_CreateObject());
    be_send_json(a, req);

    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += timeout / 1000;
    dl.tv_nsec += (long)(timeout % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&a->rpc_mu);
    while (!p.done && pthread_cond_timedwait(&a->rpc_cv, &a->rpc_mu, &dl) == 0) {}
    for (pending_t **pp = &a->pending; *pp; pp = &(*pp)->next)
        if (*pp == &p) { *pp = p.next; break; }
    pthread_mutex_unlock(&a->rpc_mu);

    cJSON *result = NULL;
    if (!p.msg) {
        if (err) snprintf(err, errcap, p.done ? "the Hola agent process exited" : "timed out waiting for the Hola agent");
        return NULL;
    }
    const cJSON *e = jobj(p.msg, "error");
    if (e) {
        if (err) snprintf(err, errcap, "%s", jstr(e, "message") ? jstr(e, "message") : "the Hola agent reported an error");
    } else {
        result = cJSON_DetachItemFromObjectCaseSensitive(p.msg, "result");
        if (!result) result = cJSON_CreateObject();
    }
    cJSON_Delete(p.msg);
    return result;
}

static int ensure_backend(hola_host_agents_t *a, char *err, size_t errcap) {
    pthread_mutex_lock(&a->be_mu);
    pthread_mutex_lock(&a->rpc_mu);
    int dead = a->backend_dead;
    pthread_mutex_unlock(&a->rpc_mu);
    if (a->backend && !dead) { pthread_mutex_unlock(&a->be_mu); return 0; }
    if (a->backend) { a->backend->destroy(a->backend); a->backend = NULL; }
    pthread_mutex_lock(&a->rpc_mu);
    a->backend_dead = 0;
    pthread_mutex_unlock(&a->rpc_mu);
    a->backend = a->cfg.backend_factory ? a->cfg.backend_factory(a->cfg.factory_user, be_on_line, be_on_exit, a)
                                        : spawn_agent(&a->cfg, be_on_line, be_on_exit, a);
    if (!a->backend) {
        pthread_mutex_unlock(&a->be_mu);
        if (err) snprintf(err, errcap, "could not start the Hola agent (hola-coder -d)");
        return -1;
    }
    a->backend_gen++;
    pthread_mutex_unlock(&a->be_mu);

    cJSON *p = cJSON_CreateObject(), *ci = cJSON_AddObjectToObject(p, "clientInfo"), *cap;
    cJSON_AddStringToObject(ci, "name", "hola_host");
    cJSON_AddStringToObject(ci, "title", "Hola Host");
    cJSON_AddStringToObject(ci, "version", a->cfg.version ? a->cfg.version : "0.0.0");
    cap = cJSON_AddObjectToObject(p, "capabilities");
    cJSON_AddTrueToObject(cap, "experimentalApi");
    cJSON *r = rpc_call(a, "initialize", p, err, errcap);
    if (!r) return -1;
    cJSON_Delete(r);
    cJSON *n = cJSON_CreateObject();
    cJSON_AddStringToObject(n, "method", "initialized");
    cJSON_AddObjectToObject(n, "params");
    be_send_json(a, n);
    return 0;
}

#define IMAGES_MAX_COUNT 8
#define IMAGE_B64_MAX (8u * 1024u * 1024u)
#define IMAGES_B64_MAX_TOTAL (24u * 1024u * 1024u)

static int refuse_attachments(char *err, size_t errcap, const char *reason) {
    snprintf(err, errcap, "Attachments refused: %s", reason);
    return -1;
}

static int image_mime_allowed(const char *mime) {
    static const char *const allowed[] = {"image/png", "image/jpeg", "image/gif", "image/webp"};
    for (size_t i = 0; i < sizeof allowed / sizeof allowed[0]; i++)
        if (strcasecmp(mime, allowed[i]) == 0) return 1;
    return 0;
}

static int check_images(const cJSON *images, char *err, size_t errcap) {
    if (!images || cJSON_IsNull(images)) return 0;
    if (!cJSON_IsArray(images)) return refuse_attachments(err, errcap, "images must be a list");
    if (cJSON_GetArraySize(images) > IMAGES_MAX_COUNT) return refuse_attachments(err, errcap, "at most 8 images per message");
    size_t total = 0;
    const cJSON *img;
    cJSON_ArrayForEach(img, images) {
        const char *mime = jstr(img, "mimeType"), *data = jstr(img, "data");
        if (!mime || !data || !*data) return refuse_attachments(err, errcap, "each image needs base64 data and a mimeType");
        if (!image_mime_allowed(mime)) return refuse_attachments(err, errcap, "images must be png, jpeg, gif or webp");
        if (strncmp(data, "data:", 5) == 0)
            return refuse_attachments(err, errcap, "image data must be bare base64, without a data: prefix");
        size_t len = strlen(data);
        if (len > IMAGE_B64_MAX) return refuse_attachments(err, errcap, "each image must be at most 8 MiB");
        total += len;
        if (total > IMAGES_B64_MAX_TOTAL) return refuse_attachments(err, errcap, "the images together must be at most 24 MiB");
        size_t n = 0;
        uint8_t *bytes = hola_host_b64_decode_strict(data, &n);
        if (!bytes) return refuse_attachments(err, errcap, "image data is not valid base64");
        free(bytes);
    }
    return 0;
}

static char *attachment_text(const cJSON *att) {
    const char *type = jstr(att, "type");
    if (!type) return NULL;
    const char *title = jstr(att, "title"), *url = jstr(att, "url");
    const cJSON *num = jobj(att, "number");
    int n = cJSON_IsNumber(num) ? num->valueint : 0;
    char buf[4096];
    int len = -1;
    if (strcmp(type, "github_pr") == 0 || strcmp(type, "forge_change_request") == 0) {
        len = snprintf(buf, sizeof buf, "[attachment: %s #%d %s %s]",
                       strcmp(type, "github_pr") == 0 ? "github pr" : "change request", n,
                       jstr(att, "title") ? title : "", url ? url : "");
    } else if (strcmp(type, "github_issue") == 0 || strcmp(type, "forge_issue") == 0) {
        len = snprintf(buf, sizeof buf, "[attachment: %s #%d %s %s]",
                       strcmp(type, "github_issue") == 0 ? "github issue" : "issue", n,
                       title ? title : "", url ? url : "");
    } else if (strcmp(type, "uploaded_file") == 0) {
        len = snprintf(buf, sizeof buf, "[attachment: file %s at %s]",
                       jstr(att, "fileName") ? jstr(att, "fileName") : "", jstr(att, "path") ? jstr(att, "path") : "");
    } else if (strcmp(type, "review") == 0) {
        const cJSON *comments = jobj(att, "comments");
        len = snprintf(buf, sizeof buf, "[attachment: code review (%s), %d comment(s)]",
                       jstr(att, "mode") ? jstr(att, "mode") : "uncommitted",
                       cJSON_IsArray(comments) ? cJSON_GetArraySize(comments) : 0);
    } else if (strcmp(type, "text") == 0) {
        const char *body = jstr(att, "text");
        if (!body) return NULL;
        const char *label = title && *title ? title : "text";
        size_t cap = strlen(label) + strlen(body) + 32;
        char *out = malloc(cap);
        if (out) snprintf(out, cap, "[attachment: %s]\n%s", label, body);
        return out;
    } else {
        return NULL;
    }
    if (len < 0) return NULL;
    if ((size_t)len >= sizeof buf) len = (int)sizeof buf - 1;
    return dupstr(buf);
}

static void add_turn_attachments(cJSON *input, const cJSON *images, const cJSON *attachments) {
    const cJSON *img;
    cJSON_ArrayForEach(img, images) {
        const char *mime = jstr(img, "mimeType"), *data = jstr(img, "data");
        if (!mime || !data) continue;
        size_t n = strlen(mime) + strlen(data) + 16;
        char *url = malloc(n);
        if (!url) continue;
        snprintf(url, n, "data:%s;base64,%s", mime, data);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "type", "image");
        cJSON_AddStringToObject(item, "url", url);
        cJSON_AddItemToArray(input, item);
        free(url);
    }
    const cJSON *att;
    cJSON_ArrayForEach(att, attachments) {
        char *text = attachment_text(att);
        if (!text) continue;
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "type", "text");
        cJSON_AddStringToObject(item, "text", text);
        cJSON_AddArrayToObject(item, "text_elements");
        cJSON_AddItemToArray(input, item);
        free(text);
    }
}

static int has_items(const cJSON *arr) { return cJSON_IsArray(arr) && cJSON_GetArraySize(arr) > 0; }

static void append_copies(cJSON **dst, const cJSON *src) {
    const cJSON *it;
    if (!cJSON_IsArray(src)) return;
    cJSON_ArrayForEach(it, src) {
        if (!*dst) *dst = cJSON_CreateArray();
        if (*dst) cJSON_AddItemToArray(*dst, cJSON_Duplicate(it, 1));
    }
}

static const char *start_turn(hola_host_agents_t *a, hola_host_client_t *c, const char *agent_id, const char *text,
                              const char *message_id, const cJSON *images, const cJSON *attachments, char *err, size_t errcap);

typedef struct {
    hola_host_agents_t *a;
    char agent_id[37];
    char *text;
    cJSON *images, *attachments;
} queued_job_t;

static void *queued_main(void *arg) {
    queued_job_t *j = arg;
    hola_host_agents_t *a = j->a;
    char err[256] = "";
    if (!a->closing) start_turn(a, NULL, j->agent_id, j->text, NULL, j->images, j->attachments, err, sizeof err);
    pthread_mutex_lock(&a->mu);
    a->bg_pending--;
    pthread_cond_broadcast(&a->idle_cv);
    pthread_mutex_unlock(&a->mu);
    free(j->text);
    cJSON_Delete(j->images);
    cJSON_Delete(j->attachments);
    free(j);
    return NULL;
}

static void launch_queued_locked(hola_host_agents_t *a, agent_t *g) {
    queued_job_t *j = calloc(1, sizeof *j);
    pthread_t th;
    if (!j) return;
    j->a = a;
    snprintf(j->agent_id, sizeof j->agent_id, "%s", g->id);
    j->text = g->queued;
    g->queued = NULL;
    j->images = g->queued_images;
    g->queued_images = NULL;
    j->attachments = g->queued_attachments;
    g->queued_attachments = NULL;
    a->bg_pending++;
    if (pthread_create(&th, NULL, queued_main, j) != 0) {
        a->bg_pending--;
        free(j->text);
        cJSON_Delete(j->images);
        cJSON_Delete(j->attachments);
        free(j);
        return;
    }
    pthread_detach(th);
}

static void finish_turn_locked(hola_host_agents_t *a, agent_t *g, int attention, const char *reason) {
    char now[32];
    iso_now(now);
    g->status = ST_IDLE;
    while (g->perms) { perm_t *q = g->perms; g->perms = q->next; perm_free(q); }
    free(g->turn_id); g->turn_id = NULL;
    free(g->turn_started_at); g->turn_started_at = NULL;
    snprintf(g->updated_at, sizeof g->updated_at, "%s", now);
    g->requires_attention = attention;
    if (attention) { setstr(&g->attention_reason, reason); setstr(&g->attention_ts, now); }
    hola_host_store_set_workspace_status(a->store, g->workspace_id, attention ? "attention" : "done");
    broadcast_agent_update(a, g);
    broadcast_workspace_update(a, g->workspace_id);
    persist_locked(a);
    for (waiter_t *w = g->waiters; w;) {
        waiter_t *next = w->next;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "requestId", w->request_id);
        cJSON_AddStringToObject(p, "status", "idle");
        cJSON_AddItemToObject(p, "final", agent_snapshot(g));
        cJSON_AddNullToObject(p, "error");
        cJSON_AddItemToObject(p, "lastMessage", last_message_json(g));
        send_session(w->client, "wait_for_finish_response", p);
        free(w->request_id);
        free(w);
        w = next;
    }
    g->waiters = NULL;
    pthread_cond_broadcast(&a->idle_cv);
    if (g->queued && reason && strcmp(reason, "error") != 0) launch_queued_locked(a, g);
    else drop_queued(g);
}

static void process_event_locked(hola_host_agents_t *a, agent_t *g, cJSON *event) {
    const char *type = jstr(event, "type");
    char now[32];
    if (!type) return;
    iso_now(now);
    if (strcmp(type, "turn_started") == 0) return;
    if (g->turn_id) cJSON_AddStringToObject(event, "turnId", g->turn_id);
    if (strcmp(type, "timeline") == 0) {
        int seq = record_timeline(g, event, now, g->turn_id);
        snprintf(g->updated_at, sizeof g->updated_at, "%s", now);
        broadcast_stream(a, g, event, now, seq);
        return;
    }
    if (strcmp(type, "turn_completed") == 0 || strcmp(type, "turn_failed") == 0 || strcmp(type, "turn_canceled") == 0) {
        const cJSON *usage = jobj(event, "usage");
        if (usage) { cJSON_Delete(g->last_usage); g->last_usage = cJSON_Duplicate((cJSON *)usage, 1); }
        broadcast_stream(a, g, event, now, 0);
        int canceled = strcmp(type, "turn_canceled") == 0;
        finish_turn_locked(a, g, !canceled, strcmp(type, "turn_failed") == 0 ? "error" : "finished");
    }
}

static int has_collapsed(const cJSON *arr, const char *what) {
    const cJSON *c;
    cJSON_ArrayForEach(c, arr) if (cJSON_IsString(c) && strcmp(c->valuestring, what) == 0) return 1;
    return 0;
}

static void extend_entry(cJSON *entry, int seq, const char *timestamp) {
    cJSON *end = cJSON_GetObjectItemCaseSensitive(entry, "seqEnd");
    cJSON *ranges = cJSON_GetObjectItemCaseSensitive(entry, "sourceSeqRanges");
    cJSON *lastr = cJSON_GetArrayItem(ranges, cJSON_GetArraySize(ranges) - 1);
    cJSON *rend = cJSON_GetObjectItemCaseSensitive(lastr, "endSeq");
    cJSON_SetNumberValue(end, seq);
    if (rend && (int)rend->valuedouble + 1 == seq) {
        cJSON_SetNumberValue(rend, seq);
    } else {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddNumberToObject(r, "startSeq", seq);
        cJSON_AddNumberToObject(r, "endSeq", seq);
        cJSON_AddItemToArray(ranges, r);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(entry, "timestamp", cJSON_CreateString(timestamp));
}

static void append_text(cJSON *item, const char *more) {
    cJSON *t = cJSON_GetObjectItemCaseSensitive(item, "text");
    const char *cur = cJSON_IsString(t) ? t->valuestring : "";
    size_t n = strlen(cur) + strlen(more) + 1;
    char *joined = malloc(n);
    if (!joined) return;
    snprintf(joined, n, "%s%s", cur, more);
    cJSON_ReplaceItemInObjectCaseSensitive(item, "text", cJSON_CreateString(joined));
    free(joined);
}

static cJSON *project_timeline(const agent_t *g) {
    cJSON *entries = cJSON_CreateArray();
    for (size_t i = 0; i < g->tl_n; i++) {
        const tl_entry_t *e = &g->tl[i];
        const char *type = jstr(e->item, "type");
        cJSON *last = cJSON_GetArrayItem(entries, cJSON_GetArraySize(entries) - 1);
        cJSON *last_item = last ? cJSON_GetObjectItemCaseSensitive(last, "item") : NULL;
        const char *last_type = jstr(last_item, "type");
        int merged = 0;
        if (type && last_type && strcmp(type, "reasoning") == 0 && strcmp(last_type, "reasoning") == 0) {
            append_text(last_item, jstr(e->item, "text") ? jstr(e->item, "text") : "");
            extend_entry(last, e->seq, e->timestamp);
            cJSON *col = cJSON_GetObjectItemCaseSensitive(last, "collapsed");
            if (!has_collapsed(col, "reasoning_merge")) cJSON_AddItemToArray(col, cJSON_CreateString("reasoning_merge"));
            merged = 1;
        } else if (type && last_type && strcmp(type, "assistant_message") == 0 && strcmp(last_type, "assistant_message") == 0 &&
                   jstr(e->item, "messageId") && jstr(last_item, "messageId") &&
                   strcmp(jstr(e->item, "messageId"), jstr(last_item, "messageId")) == 0) {
            append_text(last_item, jstr(e->item, "text") ? jstr(e->item, "text") : "");
            extend_entry(last, e->seq, e->timestamp);
            cJSON *col = cJSON_GetObjectItemCaseSensitive(last, "collapsed");
            if (!has_collapsed(col, "assistant_merge")) cJSON_AddItemToArray(col, cJSON_CreateString("assistant_merge"));
            merged = 1;
        } else if (type && strcmp(type, "tool_call") == 0 && jstr(e->item, "callId")) {
            for (int k = cJSON_GetArraySize(entries) - 1; k >= 0 && !merged; k--) {
                cJSON *cand = cJSON_GetArrayItem(entries, k);
                cJSON *ci = cJSON_GetObjectItemCaseSensitive(cand, "item");
                if (jstr(ci, "type") && strcmp(jstr(ci, "type"), "tool_call") == 0 && jstr(ci, "callId") &&
                    strcmp(jstr(ci, "callId"), jstr(e->item, "callId")) == 0) {
                    cJSON_ReplaceItemInObjectCaseSensitive(cand, "item", cJSON_Duplicate(e->item, 1));
                    extend_entry(cand, e->seq, e->timestamp);
                    cJSON *col = cJSON_GetObjectItemCaseSensitive(cand, "collapsed");
                    if (!has_collapsed(col, "tool_lifecycle")) cJSON_AddItemToArray(col, cJSON_CreateString("tool_lifecycle"));
                    merged = 1;
                }
            }
        }
        if (merged) continue;
        cJSON *en = cJSON_CreateObject(), *ranges = cJSON_CreateArray(), *r = cJSON_CreateObject();
        cJSON_AddStringToObject(en, "provider", PROVIDER);
        cJSON_AddItemToObject(en, "item", cJSON_Duplicate(e->item, 1));
        cJSON_AddStringToObject(en, "timestamp", e->timestamp ? e->timestamp : "");
        cJSON_AddNumberToObject(en, "seqStart", e->seq);
        cJSON_AddNumberToObject(en, "seqEnd", e->seq);
        cJSON_AddNumberToObject(r, "startSeq", e->seq);
        cJSON_AddNumberToObject(r, "endSeq", e->seq);
        cJSON_AddItemToArray(ranges, r);
        cJSON_AddItemToObject(en, "sourceSeqRanges", ranges);
        if (e->turn_id) cJSON_AddStringToObject(en, "turnId", e->turn_id);
        cJSON_AddItemToObject(en, "collapsed", cJSON_CreateArray());
        cJSON_AddItemToArray(entries, en);
    }
    return entries;
}

static const char *req_id(const cJSON *msg) { return jstr(msg, "requestId"); }

static cJSON *creation_json(int workspace_kind, const char *idem, int revision, const char *phase, const char *error,
                            const char *workspace_id, const char *agent_id, cJSON *workspace  ,
                            cJSON *agent  ) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "kind", workspace_kind ? "workspace" : "agent");
    cJSON_AddStringToObject(p, "idempotencyKey", idem ? idem : "");
    cJSON_AddNumberToObject(p, "revision", revision);
    cJSON_AddStringToObject(p, "phase", phase);
    if (error) cJSON_AddStringToObject(p, "error", error); else cJSON_AddNullToObject(p, "error");
    if (workspace_id) cJSON_AddStringToObject(p, "workspaceId", workspace_id); else cJSON_AddNullToObject(p, "workspaceId");
    if (agent_id) cJSON_AddStringToObject(p, "agentId", agent_id);
    if (workspace) cJSON_AddItemToObject(p, "workspace", workspace);
    if (agent) cJSON_AddItemToObject(p, "agent", agent);
    return p;
}

static void reply_to(hola_host_client_t *c, const char *type, const char *rid, cJSON *fields) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "requestId", rid ? rid : "");
    if (cJSON_IsObject(fields)) {
        cJSON *it = fields->child;
        while (it) {
            cJSON *next = it->next;
            cJSON_DetachItemViaPointer(fields, it);
            cJSON_AddItemToObject(p, it->string, it);
            it = next;
        }
    }
    cJSON_Delete(fields);
    send_session(c, type, p);
}

static void first_chars(const char *text, char *out, size_t cap) {
    size_t n = 0, chars = 0;
    while (text[n] && chars < TITLE_MAX && n + 4 < cap) {
        unsigned char ch = (unsigned char)text[n];
        size_t len = ch < 0x80 ? 1 : (ch >> 5) == 6 ? 2 : (ch >> 4) == 14 ? 3 : 4;
        for (size_t k = 0; k < len; k++) if (!text[n + k]) { len = k; break; }
        n += len ? len : 1;
        chars++;
    }
    memcpy(out, text, n);
    out[n] = '\0';
}

static char *pick_model(hola_host_agents_t *a, const char *wanted, char *err, size_t errcap) {
    if (wanted && *wanted && strcmp(wanted, "hola-default") != 0) return dupstr(wanted);
    pthread_mutex_lock(&a->mu);
    char *cached = dupstr(a->default_model);
    pthread_mutex_unlock(&a->mu);
    if (cached) return cached;
    char why[200] = "";
    cJSON *r = rpc_call(a, "model/list", cJSON_CreateObject(), why, sizeof why);
    char *pick = NULL;
    const cJSON *m;
    cJSON_ArrayForEach(m, jobj(r, "data")) {
        const cJSON *d = jobj(m, "isDefault");
        if (!pick || cJSON_IsTrue(d)) {
            if (jstr(m, "id")) { free(pick); pick = dupstr(jstr(m, "id")); }
            if (cJSON_IsTrue(d)) break;
        }
    }
    cJSON_Delete(r);
    if (!pick) {
        if (errcap) snprintf(err, errcap, "No models are available. Sign in with `hola-coder login` or add a profile to ~/.hola/profiles.json%s%s",
                             why[0] ? " (" : "", why[0] ? why : "");
        if (errcap && why[0]) strncat(err, ")", errcap - strlen(err) - 1);
        return NULL;
    }
    pthread_mutex_lock(&a->mu);
    if (!a->default_model) a->default_model = dupstr(pick);
    pthread_mutex_unlock(&a->mu);
    return pick;
}

static const char *start_turn(hola_host_agents_t *a, hola_host_client_t *c, const char *agent_id, const char *text,
                              const char *message_id, const cJSON *images, const cJSON *attachments, char *err, size_t errcap) {
    (void)c;
    if (ensure_backend(a, err, errcap) != 0) return err;
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, agent_id);
    if (!g) { pthread_mutex_unlock(&a->mu); return "Agent not found"; }
    if (g->status == ST_RUNNING) { pthread_mutex_unlock(&a->mu); return "Agent is busy with another turn"; }
    unsigned stale = g->thread_id && g->backend_gen != a->backend_gen;
    char *thread = dupstr(g->thread_id), *model = dupstr(g->model), *cwd = dupstr(g->cwd);
    pthread_mutex_unlock(&a->mu);

    if (stale && thread) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "threadId", thread);
        cJSON *r = rpc_call(a, "thread/resume", p, NULL, 0);
        if (!r) { free(thread); thread = NULL; } else cJSON_Delete(r);
    }
    int fresh = 0;
    if (!thread) {
        fresh = 1;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "model", model);
        cJSON_AddStringToObject(p, "cwd", cwd);
        cJSON *r = rpc_call(a, "thread/start", p, err, errcap);
        const char *id = jstr(jobj(r, "thread"), "id");
        if (!r || !id) { cJSON_Delete(r); free(model); free(cwd); return err[0] ? err : "could not start a Hola session"; }
        thread = dupstr(id);
        cJSON_Delete(r);
    }

    char now[32], mid[37];
    iso_now(now);
    if (!message_id) { hola_host_uuid(mid); message_id = mid; }
    pthread_mutex_lock(&a->mu);
    g = find_agent_locked(a, agent_id);
    if (!g) { pthread_mutex_unlock(&a->mu); free(thread); free(model); free(cwd); return "Agent not found"; }
    if (!g->thread_id || strcmp(g->thread_id, thread) != 0) setstr(&g->thread_id, thread);
    g->backend_gen = a->backend_gen;
    char *prime = NULL;
    if (g->prime) {
        if (fresh) { prime = g->prime; g->prime = NULL; }
        else { free(g->prime); g->prime = NULL; }
    }
    g->turn_counter++;
    char turn[48];
    snprintf(turn, sizeof turn, "codex-turn-%d", g->turn_counter - 1);
    setstr(&g->turn_id, turn);
    setstr(&g->turn_started_at, now);
    g->status = ST_RUNNING;
    setstr(&g->last_user_message_at, now);
    g->requires_attention = 0;
    free(g->attention_reason); g->attention_reason = NULL;
    free(g->attention_ts); g->attention_ts = NULL;
    snprintf(g->updated_at, sizeof g->updated_at, "%s", now);
    if (!g->title) {
        char t[TITLE_MAX * 4 + 8];
        first_chars(text, t, sizeof t);
        setstr(&g->title, t);
        hola_host_store_set_workspace_title(a->store, g->workspace_id, t);
    }
    hola_host_store_set_workspace_status(a->store, g->workspace_id, "running");

    cJSON *ev = cJSON_CreateObject();
    cJSON_AddStringToObject(ev, "type", "turn_started");
    cJSON_AddStringToObject(ev, "provider", PROVIDER);
    cJSON_AddStringToObject(ev, "turnId", turn);
    broadcast_stream(a, g, ev, now, 0);
    cJSON_Delete(ev);
    ev = cJSON_CreateObject();
    cJSON_AddStringToObject(ev, "type", "timeline");
    cJSON_AddStringToObject(ev, "provider", PROVIDER);
    cJSON *item = cJSON_AddObjectToObject(ev, "item");
    cJSON_AddStringToObject(item, "type", "user_message");
    cJSON_AddStringToObject(item, "text", text);
    cJSON_AddStringToObject(item, "messageId", message_id);
    cJSON_AddStringToObject(item, "clientMessageId", message_id);
    cJSON_AddStringToObject(ev, "turnId", turn);
    int seq = record_timeline(g, ev, now, turn);
    broadcast_stream(a, g, ev, now, seq);
    cJSON_Delete(ev);
    broadcast_agent_update(a, g);
    broadcast_workspace_update(a, g->workspace_id);
    persist_locked(a);
    pthread_mutex_unlock(&a->mu);

    cJSON *p = cJSON_CreateObject(), *input = cJSON_AddArrayToObject(p, "input"), *part = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "threadId", thread);
    cJSON_AddStringToObject(part, "type", "text");
    if (prime) {
        size_t n = strlen(prime) + strlen(text) + 1;
        char *full = malloc(n);
        if (full) { snprintf(full, n, "%s%s", prime, text); cJSON_AddStringToObject(part, "text", full); free(full); }
        else cJSON_AddStringToObject(part, "text", text);
        free(prime);
    } else cJSON_AddStringToObject(part, "text", text);
    cJSON_AddArrayToObject(part, "text_elements");
    cJSON_AddItemToArray(input, part);
    add_turn_attachments(input, images, attachments);
    cJSON_AddStringToObject(p, "model", model);
    cJSON_AddStringToObject(p, "cwd", cwd);
    cJSON *r = rpc_call(a, "turn/start", p, err, errcap);
    free(thread); free(model); free(cwd);
    if (!r) {
        pthread_mutex_lock(&a->mu);
        g = find_agent_locked(a, agent_id);
        if (g && g->status == ST_RUNNING) {
            cJSON *f = cJSON_CreateObject();
            cJSON_AddStringToObject(f, "type", "turn_failed");
            cJSON_AddStringToObject(f, "provider", PROVIDER);
            cJSON_AddStringToObject(f, "error", err[0] ? err : "The Hola agent could not start the turn");
            process_event_locked(a, g, f);
            cJSON_Delete(f);
        }
        pthread_mutex_unlock(&a->mu);
        return err[0] ? err : "The Hola agent could not start the turn";
    }
    cJSON_Delete(r);
    return NULL;
}

static int new_chat(hola_host_agents_t *a, const cJSON *ws, const char *cwd, const char *model_wanted, const char *mode_id,
                    const char *title, const char *agent_id, char *err, size_t errcap) {
    if (ensure_backend(a, err, errcap) != 0) return -1;
    char *model = pick_model(a, model_wanted, err, errcap);
    if (!model) return -1;
    cJSON *tp = cJSON_CreateObject();
    cJSON_AddStringToObject(tp, "model", model);
    cJSON_AddStringToObject(tp, "cwd", cwd);
    cJSON *tr = rpc_call(a, "thread/start", tp, err, errcap);
    const char *thread_id = jstr(jobj(tr, "thread"), "id");
    if (!tr || !thread_id) { cJSON_Delete(tr); free(model); if (!err[0]) snprintf(err, errcap, "could not start a Hola session"); return -1; }

    pthread_mutex_lock(&a->mu);
    agent_t *g = calloc(1, sizeof *g);
    if (!g) { pthread_mutex_unlock(&a->mu); cJSON_Delete(tr); free(model); snprintf(err, errcap, "out of memory"); return -1; }
    snprintf(g->id, sizeof g->id, "%s", agent_id);
    g->workspace_id = dupstr(jstr(ws, "id"));
    g->cwd = dupstr(jstr(ws, "workspaceDirectory"));
    g->model = model;
    g->mode_id = dupstr(mode_id ? mode_id : "auto");
    g->thread_id = dupstr(thread_id);
    g->backend_gen = a->backend_gen;
    g->status = ST_INITIALIZING;
    if (title && title[0]) g->title = dupstr(title);
    iso_now(g->created_at);
    snprintf(g->updated_at, sizeof g->updated_at, "%s", g->created_at);
    hola_host_uuid(g->epoch);
    g->map = hola_host_map_new();
    g->next = a->agents;
    a->agents = g;
    cJSON_Delete(tr);

    hola_host_store_set_workspace_status(a->store, g->workspace_id, "running");
    broadcast_workspace_update(a, g->workspace_id);
    broadcast_agent_update(a, g);
    hola_host_store_set_workspace_status(a->store, g->workspace_id, "done");
    broadcast_workspace_update(a, g->workspace_id);
    g->status = ST_IDLE;
    broadcast_agent_update(a, g);
    persist_locked(a);
    pthread_mutex_unlock(&a->mu);
    return 0;
}

static void create_flow(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg, int workspace_kind) {
    const char *rid = req_id(msg), *idem = jstr(msg, "idempotencyKey");
    const cJSON *agent_req = workspace_kind ? jobj(msg, "agent") : msg;
    const cJSON *config = jobj(agent_req, "config");
    const char *cwd = workspace_kind ? jstr(jobj(msg, "source"), "path") : jstr(config, "cwd");
    const char *prompt = jstr(agent_req, "initialPrompt");
    const cJSON *images = jobj(agent_req, "images"), *attachments = jobj(agent_req, "attachments");
    int updates = cJSON_IsTrue(jobj(msg, "subscribe"));
    const char *update_type = workspace_kind ? "workspace.create.update" : "agent.create.update";
    const char *response_type = workspace_kind ? "workspace.create.response" : "agent.create.response";
    int want_agent = !workspace_kind || agent_req != NULL;
    char err[256] = "", agent_id[37], title[TITLE_MAX * 4 + 8] = "";
    char att_err[256] = "";

    const char *refused = check_images(images, att_err, sizeof att_err) == 0 ? NULL : att_err;
    int rev = 0, phase_failed_at = 0;
    cJSON *ws = NULL, *snap = NULL;
    char ws_id_buf[40];
    const char *ws_id = NULL, *aid = NULL;
    hola_host_uuid(agent_id);

    if (!refused && cwd && !hola_host_policy_check(a->cfg.policy, a->store, cwd)) refused = HOLA_HOST_OUTSIDE_SHARED_MSG;
    ws = cwd && !refused ? hola_host_store_add_workspace(a->store, cwd) : NULL;
    if (!ws) {
        cJSON *f = cJSON_CreateObject();
        if (workspace_kind) cJSON_AddNullToObject(f, "workspace");
        else cJSON_AddNullToObject(f, "agent");
        cJSON_AddStringToObject(f, "error", refused ? refused : cwd ? "The working directory does not exist" : "A directory is required");
        if (workspace_kind) cJSON_AddNullToObject(f, "setupTerminalId");
        reply_to(c, response_type, rid, f);
        return;
    }
    snprintf(ws_id_buf, sizeof ws_id_buf, "%s", jstr(ws, "id") ? jstr(ws, "id") : "");
    if (prompt && *prompt) {
        first_chars(prompt, title, sizeof title);
        hola_host_store_set_workspace_title(a->store, ws_id_buf, title);
        cJSON_Delete(ws);
        ws = hola_host_store_workspace(a->store, ws_id_buf);
        if (!ws) { snprintf(err, sizeof err, "workspace disappeared"); goto fail; }
    }
    ws_id = ws_id_buf;
    aid = want_agent ? agent_id : NULL;
    if (updates) send_session(c, update_type, creation_json(workspace_kind, idem, rev++, "accepted", NULL, workspace_kind ? ws_id : NULL, aid, NULL, NULL));
    if (workspace_kind && updates)
        send_session(c, update_type, creation_json(1, idem, rev++, "workspace_ready", NULL, ws_id, aid, cJSON_Duplicate(ws, 1), NULL));

    if (want_agent) {
        if (new_chat(a, ws, cwd, jstr(config, "model"), jstr(config, "modeId"), title, agent_id, err, sizeof err) != 0) goto fail;
        pthread_mutex_lock(&a->mu);
        agent_t *g = find_agent_locked(a, agent_id);
        snap = g ? agent_snapshot(g) : NULL;
        pthread_mutex_unlock(&a->mu);
        if (updates) send_session(c, update_type, creation_json(workspace_kind, idem, rev++, "agent_ready", NULL, ws_id, agent_id,
                                                                workspace_kind ? cJSON_Duplicate(ws, 1) : NULL, cJSON_Duplicate(snap, 1)));
        if ((prompt && *prompt) || has_items(images) || has_items(attachments)) {
            const char *perr = start_turn(a, c, agent_id, prompt ? prompt : "", jstr(agent_req, "clientMessageId"),
                                          images, attachments, err, sizeof err);
            if (perr) { snprintf(err, sizeof err, "%s", perr); phase_failed_at = 1; goto fail; }
            pthread_mutex_lock(&a->mu);
            agent_t *g2 = find_agent_locked(a, agent_id);
            cJSON_Delete(snap);
            snap = g2 ? agent_snapshot(g2) : cJSON_CreateNull();
            pthread_mutex_unlock(&a->mu);
            if (updates) send_session(c, update_type, creation_json(workspace_kind, idem, rev++, "prompt_started", NULL, ws_id, agent_id,
                                                                    workspace_kind ? cJSON_Duplicate(ws, 1) : NULL, cJSON_Duplicate(snap, 1)));
        }
    }
    {
        cJSON *fresh = workspace_kind ? hola_host_store_workspace(a->store, ws_id) : NULL;
        cJSON *done = creation_json(workspace_kind, idem, rev, "completed", NULL, ws_id, aid,
                                    workspace_kind ? (fresh ? cJSON_Duplicate(fresh, 1) : cJSON_Duplicate(ws, 1)) : NULL,
                                    snap ? cJSON_Duplicate(snap, 1) : NULL);
        if (updates) send_session(c, update_type, cJSON_Duplicate(done, 1));
        cJSON *f = cJSON_CreateObject();
        if (workspace_kind) cJSON_AddItemToObject(f, "workspace", fresh ? fresh : cJSON_Duplicate(ws, 1));
        else cJSON_Delete(fresh);
        if (want_agent && (snap || !workspace_kind)) cJSON_AddItemToObject(f, "agent", snap ? snap : cJSON_CreateNull());
        else cJSON_Delete(snap);
        cJSON_AddNullToObject(f, "error");
        cJSON_AddItemToObject(f, "creation", done);
        if (workspace_kind) cJSON_AddNullToObject(f, "setupTerminalId");
        reply_to(c, response_type, rid, f);
    }
    cJSON_Delete(ws);
    return;

fail:
    (void)phase_failed_at;
    if (getenv("HOLA_HOST_LOG_UNHANDLED")) fprintf(stderr, "[hola-host] creation failed: %s\n", err);
    if (updates) send_session(c, update_type, creation_json(workspace_kind, idem, rev, "failed", err, ws_id, aid, NULL, NULL));
    {
        cJSON *f = cJSON_CreateObject();
        if (workspace_kind) cJSON_AddNullToObject(f, "workspace");
        else cJSON_AddNullToObject(f, "agent");
        cJSON_AddStringToObject(f, "error", err);
        if (workspace_kind) cJSON_AddNullToObject(f, "setupTerminalId");
        reply_to(c, response_type, rid, f);
    }
    cJSON_Delete(snap);
    cJSON_Delete(ws);
}

static void handle_create(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) { create_flow(a, c, msg, 0); }
static void handle_workspace_create(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) { create_flow(a, c, msg, 1); }

int hola_host_agents_run_prompt(hola_host_agents_t *a, const char *cwd, const char *model, const char *prompt, char agent_out[37],
                                char *err, size_t errcap) {
    cJSON *ws = cwd ? hola_host_store_add_workspace(a->store, cwd) : NULL;
    char title[TITLE_MAX * 4 + 8] = "", id[37];
    if (!ws) { snprintf(err, errcap, "The working directory does not exist"); return -1; }
    char ws_id[40];
    snprintf(ws_id, sizeof ws_id, "%s", jstr(ws, "id") ? jstr(ws, "id") : "");
    first_chars(prompt, title, sizeof title);
    hola_host_store_set_workspace_title(a->store, ws_id, title);
    cJSON_Delete(ws);
    ws = hola_host_store_workspace(a->store, ws_id);
    if (!ws) { snprintf(err, errcap, "workspace disappeared"); return -1; }
    hola_host_uuid(id);
    int rc = new_chat(a, ws, cwd, model, NULL, title, id, err, errcap);
    cJSON_Delete(ws);
    if (rc != 0 || hola_host_agents_send_prompt(a, id, prompt, err, errcap) != 0) return -1;
    snprintf(agent_out, 37, "%s", id);
    return 0;
}

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    long want;
    cJSON *answer;
} reader_t;

static void reader_on_line(void *user, const char *line, size_t len) {
    reader_t *rd = user;
    (void)len;
    cJSON *m = cJSON_Parse(line);
    if (!m) return;
    const cJSON *id = jobj(m, "id");
    pthread_mutex_lock(&rd->mu);
    if (cJSON_IsNumber(id) && (long)id->valuedouble == rd->want && !jobj(m, "method") && !rd->answer) {
        rd->answer = m;
        m = NULL;
        pthread_cond_broadcast(&rd->cv);
    }
    pthread_mutex_unlock(&rd->mu);
    cJSON_Delete(m);
}

static cJSON *reader_ask(reader_t *rd, hola_host_backend_t *be, long id, const char *method, cJSON *params, int timeout_ms,
                         char *err, size_t errcap) {
    cJSON *req = cJSON_CreateObject();
    cJSON_AddNumberToObject(req, "id", (double)id);
    cJSON_AddStringToObject(req, "method", method);
    cJSON_AddItemToObject(req, "params", params);
    char *text = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    pthread_mutex_lock(&rd->mu);
    rd->want = id;
    cJSON_Delete(rd->answer);
    rd->answer = NULL;
    pthread_mutex_unlock(&rd->mu);
    int sent = text ? be->send_line(be, text, strlen(text)) : -1;
    cJSON_free(text);
    if (sent != 0) { if (errcap) snprintf(err, errcap, "the session reader is not running"); return NULL; }
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += timeout_ms / 1000;
    pthread_mutex_lock(&rd->mu);
    while (!rd->answer && pthread_cond_timedwait(&rd->cv, &rd->mu, &dl) == 0) {}
    cJSON *ans = rd->answer;
    rd->answer = NULL;
    pthread_mutex_unlock(&rd->mu);
    if (!ans) { if (errcap) snprintf(err, errcap, "the session reader did not answer"); return NULL; }
    cJSON *result = cJSON_DetachItemFromObject(ans, "result");
    if (!result && errcap) snprintf(err, errcap, "%s", jstr(jobj(ans, "error"), "message") ? jstr(jobj(ans, "error"), "message") : "request failed");
    cJSON_Delete(ans);
    return result;
}

static cJSON *reader_call(hola_host_agents_t *a, const char *dir, const char *method, cJSON *params, char *err, size_t errcap) {
    static const char *const dflt[] = {"hola-coder", "-d", NULL};
    reader_t rd;
    memset(&rd, 0, sizeof rd);
    pthread_mutex_init(&rd.mu, NULL);
    pthread_cond_init(&rd.cv, NULL);
    hola_host_backend_t *be = hola_host_backend_spawn_env(a->cfg.agent_argv ? a->cfg.agent_argv : dflt, dir, a->cfg.agent_env,
                                                           a->cfg.agent_env_replace, reader_on_line, NULL, &rd);
    cJSON *result = NULL;
    if (!be) { cJSON_Delete(params); if (errcap) snprintf(err, errcap, "could not start a session reader"); goto out; }
    {
        cJSON *ip = cJSON_CreateObject(), *ci = cJSON_AddObjectToObject(ip, "clientInfo");
        cJSON_AddStringToObject(ci, "name", "hola_host");
        cJSON_AddStringToObject(ci, "version", a->cfg.version ? a->cfg.version : "0.0.0");
        cJSON *init = reader_ask(&rd, be, 1, "initialize", ip, 20000, err, errcap);
        if (!init) { cJSON_Delete(params); goto done; }
        cJSON_Delete(init);
        const char *note = "{\"method\":\"initialized\"}";
        be->send_line(be, note, strlen(note));
        result = reader_ask(&rd, be, 2, method, params, 20000, err, errcap);
    }
done:
    be->destroy(be);
out:
    cJSON_Delete(rd.answer);
    pthread_cond_destroy(&rd.cv);
    pthread_mutex_destroy(&rd.mu);
    return result;
}

static cJSON *project_rpc(hola_host_agents_t *a, const char *dir, const char *method, cJSON *params, char *err, size_t errcap) {
    if (dir && a->cfg.project_readers && hola_host_store_has_dir(a->store, dir)
        && !(a->cfg.agent_cwd && strcmp(dir, a->cfg.agent_cwd) == 0))
        return reader_call(a, dir, method, params, err, errcap);
    if (ensure_backend(a, err, errcap) != 0) { cJSON_Delete(params); return NULL; }
    return rpc_call(a, method, params, err, errcap);
}

static char *build_prime(const cJSON *thread) {
    const size_t cap = 12000;
    size_t len = 0, room = cap + 4096;
    char *buf = malloc(room);
    if (!buf) return NULL;
    const cJSON *turn, *it;
    cJSON_ArrayForEach(turn, jobj(thread, "turns")) {
        cJSON_ArrayForEach(it, jobj(turn, "items")) {
            const char *type = jstr(it, "type"), *who = NULL, *text = NULL;
            char tool[400];
            if (!type) continue;
            if (strcmp(type, "userMessage") == 0) {
                who = "User";
                text = jstr(cJSON_GetArrayItem((cJSON *)jobj(it, "content"), 0), "text");
            } else if (strcmp(type, "agentMessage") == 0) {
                who = "Assistant";
                text = jstr(it, "text");
            } else if (strcmp(type, "functionCallOutput") == 0 && jstr(it, "output")) {
                snprintf(tool, sizeof tool, "%.300s", jstr(it, "output"));
                who = "Tool output";
                text = tool;
            }
            if (!who || !text || !*text) continue;
            size_t need = strlen(who) + strlen(text) + 4;
            if (len + need > room - 1) {
                size_t drop = len / 2;
                memmove(buf, buf + drop, len - drop);
                len -= drop;
            }
            if (len + need > room - 1) continue;
            len += (size_t)snprintf(buf + len, room - len, "%s: %s\n\n", who, text);
        }
    }
    if (len > cap) { memmove(buf, buf + (len - cap), cap); len = cap; }
    buf[len] = '\0';
    static const char head[] = "This conversation was imported from an earlier session. Its transcript so far:\n\n";
    static const char tail[] = "---\nContinue from there. The user's new message:\n";
    char *out = malloc(sizeof head + len + sizeof tail);
    if (out) snprintf(out, sizeof head + len + sizeof tail, "%s%s%s", head, buf, tail);
    free(buf);
    return out;
}

static void epoch_iso(double sec, char out[32]) {
    time_t t = (time_t)sec;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    strftime(out, 32, "%Y-%m-%dT%H:%M:%S.000Z", &tmv);
}

static int has_text(const char *hay, const char *needle) {
    if (!needle || !*needle) return 1;
    if (!hay) return 0;
    size_t n = strlen(needle);
    for (; *hay; hay++) if (strncasecmp(hay, needle, n) == 0) return 1;
    return 0;
}

static void handle_fetch_recent_sessions(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *cwd = jstr(msg, "cwd"), *query = jstr(msg, "query"), *since = jstr(msg, "since");
    const cJSON *providers = jobj(msg, "providers"), *lim = jobj(msg, "limit"), *p;
    int limit = cJSON_IsNumber(lim) ? (int)lim->valuedouble : 50, wanted = 1, skipped = 0;
    char err[256] = "", since_iso[32] = "";
    if (cJSON_IsArray(providers) && cJSON_GetArraySize(providers) > 0) {
        wanted = 0;
        cJSON_ArrayForEach(p, providers) if (cJSON_IsString(p) && strcmp(p->valuestring, PROVIDER) == 0) wanted = 1;
    }
    cJSON *entries = cJSON_CreateArray(), *f = cJSON_CreateObject();
    cJSON *r = NULL;
    if (since) snprintf(since_iso, sizeof since_iso, "%s", since);
    cJSON *dirs = cJSON_CreateArray();
    if (cwd) cJSON_AddItemToArray(dirs, cJSON_CreateString(cwd));
    else if (a->cfg.project_readers) {
        cJSON *wss = hola_host_store_workspaces(a->store);
        const cJSON *w;
        cJSON_ArrayForEach(w, wss) {
            const char *d = jstr(w, "workspaceDirectory");
            int dup = 0;
            const cJSON *x;
            cJSON_ArrayForEach(x, dirs) if (d && strcmp(x->valuestring, d) == 0) dup = 1;
            if (d && !dup && cJSON_GetArraySize(dirs) < 12) cJSON_AddItemToArray(dirs, cJSON_CreateString(d));
        }
        cJSON_Delete(wss);
    } else cJSON_AddItemToArray(dirs, cJSON_CreateNull());
    const cJSON *dirj;
    cJSON *dir_list = wanted ? dirs : NULL;
    cJSON_ArrayForEach(dirj, dir_list) {
        const char *dir = cJSON_IsString(dirj) ? dirj->valuestring : NULL;
        cJSON *params = cJSON_CreateObject(), *srcs = cJSON_AddArrayToObject(params, "sources");
        cJSON_AddNumberToObject(params, "limit", 100);
        for (const char *const *sname = (const char *const[]){"app-server", "coder", "repl", "chat", NULL}; *sname; sname++)
            cJSON_AddItemToArray(srcs, cJSON_CreateString(*sname));
        r = project_rpc(a, dir, "thread/list", params, err, sizeof err);
        const cJSON *t;
        cJSON_ArrayForEach(t, jobj(r, "data")) {
        if ((int)cJSON_GetArraySize(entries) >= limit) break;
        const char *id = jstr(t, "id"), *tcwd = jstr(t, "cwd"), *preview = jstr(t, "preview"), *name = jstr(t, "name");
        const cJSON *upd = jobj(t, "updatedAt");
        char when[32];
        if (!id || !tcwd || (dir && strcmp(dir, tcwd) != 0)) continue;
        epoch_iso(cJSON_IsNumber(upd) ? upd->valuedouble : 0, when);
        if (since_iso[0] && strcmp(when, since_iso) < 0) continue;
        if (!has_text(preview, query) && !has_text(name, query) && !has_text(tcwd, query)) continue;
        pthread_mutex_lock(&a->mu);
        int known = find_by_thread_locked(a, id) != NULL;
        pthread_mutex_unlock(&a->mu);
        if (known) { skipped++; continue; }
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "providerId", PROVIDER);
        cJSON_AddStringToObject(e, "providerLabel", "Hola");
        cJSON_AddStringToObject(e, "providerHandleId", id);
        cJSON_AddStringToObject(e, "cwd", tcwd);
        if (name && *name) cJSON_AddStringToObject(e, "title", name); else cJSON_AddNullToObject(e, "title");
        if (preview && *preview) { cJSON_AddStringToObject(e, "firstPromptPreview", preview); cJSON_AddStringToObject(e, "lastPromptPreview", preview); }
        else { cJSON_AddNullToObject(e, "firstPromptPreview"); cJSON_AddNullToObject(e, "lastPromptPreview"); }
        cJSON_AddStringToObject(e, "lastActivityAt", when);
        cJSON_AddItemToArray(entries, e);
        }
        cJSON_Delete(r);
        r = NULL;
    }
    cJSON_Delete(dirs);
    cJSON_AddItemToObject(f, "entries", entries);
    cJSON_AddNumberToObject(f, "filteredAlreadyImportedCount", skipped);
    if (err[0]) {
        cJSON *pe = cJSON_AddArrayToObject(f, "providerErrors"), *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "provider", PROVIDER);
        cJSON_AddStringToObject(o, "message", err);
        cJSON_AddItemToArray(pe, o);
    }
    reply_to(c, "fetch_recent_provider_sessions_response", rid, f);
}

static void import_failed(hola_host_client_t *c, const char *rid, const char *error) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "status", "agent_create_failed");
    cJSON_AddStringToObject(p, "requestId", rid ? rid : "");
    cJSON_AddStringToObject(p, "error", error);
    send_session(c, "status", p);
}

static void import_item(agent_t *g, cJSON *item, const char *turn, const char *when) {
    cJSON *ev = cJSON_CreateObject();
    cJSON_AddStringToObject(ev, "type", "timeline");
    cJSON_AddStringToObject(ev, "provider", PROVIDER);
    cJSON_AddItemToObject(ev, "item", item);
    record_timeline(g, ev, when, turn);
    cJSON_Delete(ev);
}

static void handle_import_agent(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *handle = jstr(msg, "providerHandleId");
    char err[256] = "", agent_id[37], when[32];
    if (!handle) handle = jstr(msg, "sessionId");
    if (!handle || !*handle) { import_failed(c, rid, "No session was selected"); return; }
    pthread_mutex_lock(&a->mu);
    agent_t *dup = find_by_thread_locked(a, handle);
    pthread_mutex_unlock(&a->mu);
    if (dup) { import_failed(c, rid, "This session is already imported"); return; }
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", handle);
    cJSON_AddBoolToObject(params, "includeTurns", 1);
    cJSON *r = project_rpc(a, jstr(msg, "cwd"), "thread/read", params, err, sizeof err);
    const cJSON *thread = jobj(r, "thread");
    if (!thread) { cJSON_Delete(r); import_failed(c, rid, err[0] ? err : "The session could not be read"); return; }
    const char *cwd = jstr(msg, "cwd") ? jstr(msg, "cwd") : jstr(thread, "cwd");
    cJSON *ws = cwd ? hola_host_store_add_workspace(a->store, cwd) : NULL;
    if (!ws) { cJSON_Delete(r); import_failed(c, rid, "The session's working directory does not exist"); return; }
    const char *ws_id = jstr(ws, "id");
    const cJSON *created = jobj(thread, "createdAt"), *updated = jobj(thread, "updatedAt");
    const char *preview = jstr(thread, "preview");
    char title[TITLE_MAX * 4 + 8] = "";
    if (preview && *preview) first_chars(preview, title, sizeof title);
    if (title[0]) hola_host_store_set_workspace_title(a->store, ws_id, title);

    hola_host_uuid(agent_id);

    if (ensure_backend(a, err, sizeof err) != 0) { cJSON_Delete(ws); cJSON_Delete(r); import_failed(c, rid, err); return; }
    char *model = pick_model(a, NULL, err, sizeof err);
    if (!model) { cJSON_Delete(ws); cJSON_Delete(r); import_failed(c, rid, err); return; }
    pthread_mutex_lock(&a->mu);
    agent_t *g = calloc(1, sizeof *g);
    if (!g) { pthread_mutex_unlock(&a->mu); free(model); cJSON_Delete(ws); cJSON_Delete(r); import_failed(c, rid, "out of memory"); return; }
    snprintf(g->id, sizeof g->id, "%s", agent_id);
    g->workspace_id = dupstr(ws_id);
    g->cwd = dupstr(jstr(ws, "workspaceDirectory"));
    g->model = model;
    g->mode_id = dupstr("auto");
    g->thread_id = dupstr(handle);
    g->backend_gen = 0;
    g->prime = build_prime(thread);
    g->status = ST_IDLE;
    if (title[0]) g->title = dupstr(title);
    epoch_iso(cJSON_IsNumber(created) ? created->valuedouble : 0, g->created_at);
    epoch_iso(cJSON_IsNumber(updated) ? updated->valuedouble : 0, g->updated_at);
    snprintf(when, sizeof when, "%s", g->updated_at);
    hola_host_uuid(g->epoch);
    g->map = hola_host_map_new();
    g->next = a->agents;
    a->agents = g;
    const cJSON *turn;
    cJSON_ArrayForEach(turn, jobj(thread, "turns")) {
        const char *turn_id = jstr(turn, "id");
        const cJSON *it;
        cJSON_ArrayForEach(it, jobj(turn, "items")) {
            const char *type = jstr(it, "type");
            if (!type) continue;
            cJSON *item = cJSON_CreateObject();
            if (strcmp(type, "userMessage") == 0) {
                const cJSON *part = cJSON_GetArrayItem((cJSON *)jobj(it, "content"), 0);
                const char *text = jstr(part, "text");
                cJSON_AddStringToObject(item, "type", "user_message");
                cJSON_AddStringToObject(item, "text", text ? text : "");
                cJSON_AddStringToObject(item, "messageId", jstr(it, "id") ? jstr(it, "id") : "");
                if (!g->last_user_message_at) g->last_user_message_at = dupstr(when);
            } else if (strcmp(type, "agentMessage") == 0 && jstr(it, "text") && *jstr(it, "text")) {
                cJSON_AddStringToObject(item, "type", "assistant_message");
                cJSON_AddStringToObject(item, "text", jstr(it, "text"));
                if (jstr(it, "id")) cJSON_AddStringToObject(item, "messageId", jstr(it, "id"));
            } else if (strcmp(type, "functionCallOutput") == 0) {
                cJSON_AddStringToObject(item, "type", "tool_call");
                cJSON_AddStringToObject(item, "callId", jstr(it, "id") ? jstr(it, "id") : "");
                cJSON_AddStringToObject(item, "name", jstr(it, "name") ? jstr(it, "name") : "tool");
                cJSON *d = cJSON_AddObjectToObject(item, "detail");
                cJSON_AddStringToObject(d, "type", "unknown");
                cJSON_AddNullToObject(d, "input");
                const char *out = jstr(it, "output");
                if (out) cJSON_AddStringToObject(d, "output", out); else cJSON_AddNullToObject(d, "output");
                cJSON_AddStringToObject(item, "status", "completed");
                cJSON_AddNullToObject(item, "error");
            } else { cJSON_Delete(item); continue; }
            import_item(g, item, turn_id, when);
        }
    }
    size_t timeline_size = g->tl_n;
    hola_host_store_set_workspace_status(a->store, g->workspace_id, "done");
    broadcast_workspace_update(a, g->workspace_id);
    broadcast_agent_update(a, g);
    persist_locked(a);
    cJSON *snap = agent_snapshot(g);
    pthread_mutex_unlock(&a->mu);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "status", "agent_resumed");
    cJSON_AddStringToObject(p, "agentId", agent_id);
    cJSON_AddStringToObject(p, "requestId", rid ? rid : "");
    cJSON_AddNumberToObject(p, "timelineSize", (double)timeline_size);
    cJSON_AddItemToObject(p, "agent", snap);
    send_session(c, "status", p);
    cJSON_Delete(ws);
    cJSON_Delete(r);
}

static int queue_if_running(hola_host_agents_t *a, const char *agent_id, const char *text,
                            const cJSON *images, const cJSON *attachments) {
    int queued = 0;
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, agent_id);
    if (g && g->status == ST_RUNNING) {
        size_t old = g->queued ? strlen(g->queued) : 0, add = strlen(text);
        char *nq = realloc(g->queued, old + add + 3);
        if (nq) {
            memcpy(nq + old, old ? "\n\n" : "", old ? 2 : 0);
            memcpy(nq + old + (old ? 2 : 0), text, add + 1);
            g->queued = nq;
            append_copies(&g->queued_images, images);
            append_copies(&g->queued_attachments, attachments);
            queued = 1;
        }
    }
    pthread_mutex_unlock(&a->mu);
    return queued;
}

int hola_host_agents_send_prompt(hola_host_agents_t *a, const char *agent_id, const char *text, char *err, size_t errcap) {
    if (queue_if_running(a, agent_id, text, NULL, NULL)) return 0;
    const char *e = start_turn(a, NULL, agent_id, text, NULL, NULL, NULL, err, errcap);
    if (!e) return 0;
    if (e != err) snprintf(err, errcap, "%s", e);
    return -1;
}

static void handle_send(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *agent_id = jstr(msg, "agentId"), *text = jstr(msg, "text");
    char err[256] = "";
    const char *e = NULL;
    const cJSON *images = jobj(msg, "images"), *attachments = jobj(msg, "attachments");
    if (!agent_id || !text) e = "agentId and text are required";
    else if (check_images(images, err, sizeof err) != 0) e = err;
    else if (queue_if_running(a, agent_id, text, images, attachments)) e = NULL;
    else e = start_turn(a, c, agent_id, text, jstr(msg, "messageId"), images, attachments, err, sizeof err);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "agentId", agent_id ? agent_id : "");
    cJSON_AddBoolToObject(f, "accepted", e == NULL);
    if (e) cJSON_AddStringToObject(f, "error", e); else cJSON_AddNullToObject(f, "error");
    reply_to(c, "send_agent_message_response", rid, f);
}

static void handle_timeline_subscribe(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg);
    char sub[37];
    hola_host_uuid(sub);
    pthread_mutex_lock(&a->mu);
    while (c->timeline_subs) { tl_sub_t *t = c->timeline_subs; c->timeline_subs = t->next; free(t); }
    const cJSON *id;
    cJSON_ArrayForEach(id, jobj(msg, "agentIds")) {
        if (!cJSON_IsString(id) || !find_agent_locked(a, id->valuestring)) continue;
        tl_sub_t *t = calloc(1, sizeof *t);
        if (!t) continue;
        snprintf(t->agent_id, sizeof t->agent_id, "%s", id->valuestring);
        snprintf(t->sub_id, sizeof t->sub_id, "%s", sub);
        t->next = c->timeline_subs;
        c->timeline_subs = t;
    }
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "agentIds", cJSON_Duplicate((cJSON *)jobj(msg, "agentIds"), 1));
    cJSON_AddStringToObject(f, "subscriptionId", sub);
    reply_to(c, "agent.timeline.set_subscription.response", rid, f);
}

static void handle_fetch_timeline(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *agent_id = jstr(msg, "agentId");
    const cJSON *limit = jobj(msg, "limit");
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, agent_id);
    cJSON *f = cJSON_CreateObject();
    if (!g) {
        pthread_mutex_unlock(&a->mu);
        cJSON_AddStringToObject(f, "agentId", agent_id ? agent_id : "");
        cJSON_AddNullToObject(f, "agent");
        cJSON_AddStringToObject(f, "direction", "tail");
        cJSON_AddStringToObject(f, "projection", "projected");
        cJSON_AddStringToObject(f, "epoch", "");
        cJSON_AddFalseToObject(f, "reset"); cJSON_AddFalseToObject(f, "staleCursor"); cJSON_AddFalseToObject(f, "gap");
        cJSON_AddNullToObject(f, "window"); cJSON_AddNullToObject(f, "startCursor"); cJSON_AddNullToObject(f, "endCursor");
        cJSON_AddFalseToObject(f, "hasOlder"); cJSON_AddFalseToObject(f, "hasNewer");
        cJSON_AddArrayToObject(f, "entries");
        cJSON_AddStringToObject(f, "error", "Agent not found");
        reply_to(c, "fetch_agent_timeline_response", rid, f);
        return;
    }
    cJSON *entries = project_timeline(g);
    int n = cJSON_GetArraySize(entries), cap = cJSON_IsNumber(limit) && limit->valuedouble > 0 ? (int)limit->valuedouble : n;
    int older = 0;
    while (n > cap) { cJSON_DeleteItemFromArray(entries, 0); n--; older = 1; }
    int min_seq = g->tl_n ? g->tl[0].seq : 0, max_seq = g->tl_n ? g->tl[g->tl_n - 1].seq : 0;
    if (n > 0) min_seq = (int)cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(entries, 0), "seqStart")->valuedouble;
    cJSON_AddStringToObject(f, "agentId", g->id);
    cJSON_AddItemToObject(f, "agent", agent_snapshot(g));
    cJSON_AddStringToObject(f, "direction", "tail");
    cJSON_AddStringToObject(f, "projection", "projected");
    cJSON_AddStringToObject(f, "epoch", g->epoch);
    cJSON_AddFalseToObject(f, "reset"); cJSON_AddFalseToObject(f, "staleCursor"); cJSON_AddFalseToObject(f, "gap");
    cJSON *w = cJSON_AddObjectToObject(f, "window");
    cJSON_AddNumberToObject(w, "minSeq", min_seq); cJSON_AddNumberToObject(w, "maxSeq", max_seq); cJSON_AddNumberToObject(w, "nextSeq", g->next_seq + 1);
    cJSON *sc = cJSON_AddObjectToObject(f, "startCursor");
    cJSON_AddStringToObject(sc, "epoch", g->epoch); cJSON_AddNumberToObject(sc, "seq", min_seq);
    cJSON *ec = cJSON_AddObjectToObject(f, "endCursor");
    cJSON_AddStringToObject(ec, "epoch", g->epoch); cJSON_AddNumberToObject(ec, "seq", max_seq);
    cJSON_AddBoolToObject(f, "hasOlder", older);
    cJSON_AddFalseToObject(f, "hasNewer");
    cJSON_AddItemToObject(f, "entries", entries);
    cJSON_AddNullToObject(f, "error");
    pthread_mutex_unlock(&a->mu);
    reply_to(c, "fetch_agent_timeline_response", rid, f);
}

static void handle_fetch_agent(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId");
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id), *hit = g;
    if (!g && id && *id) {
        size_t n = strlen(id);
        int count = 0;
        for (agent_t *x = a->agents; x; x = x->next) if (strncmp(x->id, id, n) == 0) { hit = x; count++; }
        if (count != 1) hit = NULL;
    }
    cJSON *f = cJSON_CreateObject();
    if (hit) { cJSON_AddItemToObject(f, "agent", agent_snapshot(hit)); cJSON_AddItemToObject(f, "project", project_json(a, hit)); cJSON_AddNullToObject(f, "error"); }
    else { cJSON_AddNullToObject(f, "agent"); cJSON_AddNullToObject(f, "project"); cJSON_AddStringToObject(f, "error", "Agent not found"); }
    pthread_mutex_unlock(&a->mu);
    reply_to(c, "fetch_agent_response", rid, f);
}

static void decline_all_permissions(hola_host_agents_t *a, const char *agent_id) {
    for (;;) {
        char rid[37] = "";
        pthread_mutex_lock(&a->mu);
        agent_t *g = find_agent_locked(a, agent_id);
        if (g && g->perms) snprintf(rid, sizeof rid, "%s", g->perms->id);
        pthread_mutex_unlock(&a->mu);
        if (!rid[0]) return;
        cJSON *m = cJSON_CreateObject(), *r = cJSON_AddObjectToObject(m, "response");
        cJSON_AddStringToObject(m, "agentId", agent_id);
        cJSON_AddStringToObject(m, "requestId", rid);
        cJSON_AddStringToObject(r, "behavior", "deny");
        handle_permission_response(a, m);
        cJSON_Delete(m);
    }
}

static void handle_cancel(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId");
    char *thread = NULL;
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id);
    if (g && g->status == ST_RUNNING) thread = dupstr(g->thread_id);
    if (g) drop_queued(g);
    pthread_mutex_unlock(&a->mu);
    if (thread) {
        decline_all_permissions(a, id);
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "threadId", thread);
        cJSON *r = rpc_call(a, "turn/interrupt", p, NULL, 0);
        cJSON_Delete(r);
        free(thread);
    }
    if (!rid) return;
    pthread_mutex_lock(&a->mu);
    g = find_agent_locked(a, id);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "agentId", id ? id : "");
    cJSON_AddItemToObject(f, "agent", g ? agent_snapshot(g) : cJSON_CreateNull());
    if (g) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Agent not found");
    pthread_mutex_unlock(&a->mu);
    reply_to(c, "cancel_agent_response", rid, f);
}

static void handle_wait_for_finish(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId");
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id);
    if (g && g->perms) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "requestId", rid ? rid : "");
        cJSON_AddStringToObject(p, "status", "permission");
        cJSON_AddItemToObject(p, "final", agent_snapshot(g));
        cJSON_AddNullToObject(p, "error");
        cJSON_AddItemToObject(p, "lastMessage", last_message_json(g));
        pthread_mutex_unlock(&a->mu);
        send_session(c, "wait_for_finish_response", p);
        return;
    }
    if (g && g->status == ST_RUNNING) {
        waiter_t *w = calloc(1, sizeof *w);
        if (w) {
            w->client = c;
            w->request_id = dupstr(rid);
            const cJSON *t = jobj(msg, "timeoutMs");
            if (cJSON_IsNumber(t) && t->valuedouble > 0) w->deadline_ms = mono_ms() + (long long)t->valuedouble;
            w->next = g->waiters;
            g->waiters = w;
            if (w->deadline_ms) reaper_ensure_locked(a);
        }
        pthread_mutex_unlock(&a->mu);
        return;
    }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "status", g ? "idle" : "error");
    cJSON_AddItemToObject(f, "final", g ? agent_snapshot(g) : cJSON_CreateNull());
    if (g) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Agent not found");
    cJSON_AddItemToObject(f, "lastMessage", g ? last_message_json(g) : cJSON_CreateNull());
    pthread_mutex_unlock(&a->mu);
    reply_to(c, "wait_for_finish_response", rid, f);
}

static cJSON *export_state_locked(hola_host_agents_t *a) {
    cJSON *root = cJSON_CreateObject(), *agents = cJSON_AddArrayToObject(root, "agents");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddItemToObject(root, "workspaces", hola_host_store_export(a->store));
    cJSON_AddItemToObject(root, "labels", hola_host_store_labels(a->store));
    for (agent_t *g = a->agents; g; g = g->next) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", g->id);
        cJSON_AddStringToObject(o, "workspaceId", g->workspace_id);
        cJSON_AddStringToObject(o, "cwd", g->cwd);
        cJSON_AddStringToObject(o, "model", g->model);
        cJSON_AddStringToObject(o, "modeId", g->mode_id);
        if (g->thread_id) cJSON_AddStringToObject(o, "threadId", g->thread_id);
        if (g->title) cJSON_AddStringToObject(o, "title", g->title);
        cJSON_AddStringToObject(o, "createdAt", g->created_at);
        cJSON_AddStringToObject(o, "updatedAt", g->updated_at);
        if (g->last_user_message_at) cJSON_AddStringToObject(o, "lastUserMessageAt", g->last_user_message_at);
        if (g->last_usage) cJSON_AddItemToObject(o, "lastUsage", cJSON_Duplicate(g->last_usage, 1));
        cJSON_AddBoolToObject(o, "requiresAttention", g->requires_attention);
        if (g->attention_reason) cJSON_AddStringToObject(o, "attentionReason", g->attention_reason);
        if (g->attention_ts) cJSON_AddStringToObject(o, "attentionTimestamp", g->attention_ts);
        if (g->archived_at) cJSON_AddStringToObject(o, "archivedAt", g->archived_at);
        cJSON_AddStringToObject(o, "epoch", g->epoch);
        cJSON_AddNumberToObject(o, "turnCounter", g->turn_counter);

        cJSON *entries = project_timeline(g), *e, *saved = cJSON_AddArrayToObject(o, "timeline");
        cJSON_ArrayForEach(e, entries) {
            cJSON *keep = cJSON_CreateObject();
            cJSON_AddItemToObject(keep, "item", cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(e, "item"), 1));
            cJSON_AddStringToObject(keep, "timestamp", jstr(e, "timestamp") ? jstr(e, "timestamp") : "");
            if (jstr(e, "turnId")) cJSON_AddStringToObject(keep, "turnId", jstr(e, "turnId"));
            cJSON_AddNumberToObject(keep, "seq", cJSON_GetObjectItemCaseSensitive(e, "seqEnd")->valuedouble);
            cJSON_AddItemToArray(saved, keep);
        }
        cJSON_Delete(entries);
        cJSON_AddItemToArray(agents, o);
    }
    return root;
}

static void persist_locked(hola_host_agents_t *a) {
    if (!a->cfg.state_path || !*a->cfg.state_path) return;
    cJSON *root = export_state_locked(a);
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) return;
    if (hola_host_write_private_file(a->cfg.state_path, text) != 0)
        fprintf(stderr, "[hola-host] could not save state to %s\n", a->cfg.state_path);
    cJSON_free(text);
}

int hola_host_agents_push(hola_host_agents_t *a, hola_host_client_t *c, const char *type, cJSON *payload) {
    int found = 0;
    if (!a || !c) { cJSON_Delete(payload); return -1; }
    pthread_mutex_lock(&a->mu);
    for (hola_host_client_t *x = a->clients; x; x = x->next) if (x == c) found = 1;
    if (found) send_session(c, type, payload); else cJSON_Delete(payload);
    pthread_mutex_unlock(&a->mu);
    return found ? 0 : -1;
}

void *hola_host_agents_ext(hola_host_agents_t *a) { return a ? a->ext : NULL; }

void *hola_host_agents_terminals(hola_host_agents_t *a) { return a ? a->terminals : NULL; }

void hola_host_agents_set_terminals(hola_host_agents_t *a, void *hub, void (*destroy)(void *)) {
    if (!a) return;
    a->terminals = hub;
    a->terminals_destroy = destroy;
}

void *hola_host_agents_schedules(hola_host_agents_t *a) { return a ? a->schedules : NULL; }

void hola_host_agents_set_schedules(hola_host_agents_t *a, void *sched, void (*destroy)(void *)) {
    if (!a) return;
    a->schedules = sched;
    a->schedules_destroy = destroy;
}

const char *hola_host_agents_state_path(hola_host_agents_t *a) { return a && a->cfg.state_path && *a->cfg.state_path ? a->cfg.state_path : NULL; }

void hola_host_agents_set_ext(hola_host_agents_t *a, void *ext, void (*destroy)(void *)) {
    if (!a) return;
    pthread_mutex_lock(&a->mu);
    a->ext = ext;
    a->ext_destroy = destroy;
    pthread_mutex_unlock(&a->mu);
}

hola_host_store_t *hola_host_agents_store(hola_host_agents_t *a) { return a ? a->store : NULL; }

hola_host_policy_t *hola_host_agents_policy(hola_host_agents_t *a) { return a ? a->cfg.policy : NULL; }

void hola_host_agents_persist(hola_host_agents_t *a) {
    if (!a) return;
    pthread_mutex_lock(&a->mu);
    persist_locked(a);
    pthread_mutex_unlock(&a->mu);
}

int hola_host_agents_open_project(hola_host_agents_t *a, const char *dir) {
    char real[PATH_MAX], id[64];
    struct stat st;
    int created = 0;
    cJSON *ws;

    if (!a || !a->store || !dir || !realpath(dir, real) || stat(real, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    ws = hola_host_store_open_project(a->store, real, &created);
    if (!ws) return -1;
    snprintf(id, sizeof id, "%s", jstr(ws, "id") ? jstr(ws, "id") : "");
    cJSON_Delete(ws);
    if (created) {
        pthread_mutex_lock(&a->mu);
        persist_locked(a);
        if (id[0]) broadcast_workspace_update(a, id);
        pthread_mutex_unlock(&a->mu);
    }
    return 0;
}

static void load_state(hola_host_agents_t *a) {
    if (!a->cfg.state_path || !*a->cfg.state_path) return;
    FILE *f = fopen(a->cfg.state_path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = n > 0 && n < 256L * 1024 * 1024 ? malloc((size_t)n + 1) : NULL;
    if (text && fread(text, 1, (size_t)n, f) == (size_t)n) text[n] = '\0'; else { free(text); text = NULL; }
    fclose(f);
    cJSON *root = text ? cJSON_Parse(text) : NULL;
    free(text);
    if (!root || !cJSON_IsArray(jobj(root, "agents"))) {
        char bad[1100];
        snprintf(bad, sizeof bad, "%s.bad", a->cfg.state_path);
        rename(a->cfg.state_path, bad);
        cJSON_Delete(root);
        return;
    }
    hola_host_store_import(a->store, jobj(root, "workspaces"));
    hola_host_store_import_labels(a->store, jobj(root, "labels"));
    const cJSON *o;
    cJSON_ArrayForEach(o, jobj(root, "agents")) {
        if (!jstr(o, "id") || !jstr(o, "workspaceId") || !jstr(o, "cwd") || !jstr(o, "model")) continue;
        agent_t *g = calloc(1, sizeof *g);
        if (!g) break;
        snprintf(g->id, sizeof g->id, "%s", jstr(o, "id"));
        g->workspace_id = dupstr(jstr(o, "workspaceId"));
        g->cwd = dupstr(jstr(o, "cwd"));
        g->model = dupstr(jstr(o, "model"));
        g->mode_id = dupstr(jstr(o, "modeId") ? jstr(o, "modeId") : "auto");
        g->thread_id = dupstr(jstr(o, "threadId"));
        g->title = dupstr(jstr(o, "title"));
        snprintf(g->created_at, sizeof g->created_at, "%s", jstr(o, "createdAt") ? jstr(o, "createdAt") : "");
        snprintf(g->updated_at, sizeof g->updated_at, "%s", jstr(o, "updatedAt") ? jstr(o, "updatedAt") : g->created_at);
        g->last_user_message_at = dupstr(jstr(o, "lastUserMessageAt"));
        if (jobj(o, "lastUsage")) g->last_usage = cJSON_Duplicate((cJSON *)jobj(o, "lastUsage"), 1);
        g->requires_attention = cJSON_IsTrue(jobj(o, "requiresAttention"));
        g->attention_reason = dupstr(jstr(o, "attentionReason"));
        g->attention_ts = dupstr(jstr(o, "attentionTimestamp"));
        g->archived_at = dupstr(jstr(o, "archivedAt"));
        snprintf(g->epoch, sizeof g->epoch, "%s", jstr(o, "epoch") ? jstr(o, "epoch") : "");
        if (!g->epoch[0]) hola_host_uuid(g->epoch);
        const cJSON *tc = jobj(o, "turnCounter");
        g->turn_counter = cJSON_IsNumber(tc) ? (int)tc->valuedouble : 0;
        g->status = ST_IDLE;
        g->backend_gen = 0;
        g->map = hola_host_map_new();
        const cJSON *e;
        cJSON_ArrayForEach(e, jobj(o, "timeline")) {
            const cJSON *item = jobj(e, "item"), *seq = jobj(e, "seq");
            if (!item || !cJSON_IsNumber(seq)) continue;
            if (g->tl_n == g->tl_cap) {
                size_t nc = g->tl_cap ? g->tl_cap * 2 : 64;
                tl_entry_t *nt = realloc(g->tl, nc * sizeof *nt);
                if (!nt) break;
                g->tl = nt;
                g->tl_cap = nc;
            }
            tl_entry_t *te = &g->tl[g->tl_n++];
            te->seq = (int)seq->valuedouble;
            te->timestamp = dupstr(jstr(e, "timestamp"));
            te->turn_id = dupstr(jstr(e, "turnId"));
            te->item = cJSON_Duplicate((cJSON *)item, 1);
            if (te->seq > g->next_seq) g->next_seq = te->seq;
        }
        g->update_seq = ++a->agent_seq;
        g->next = a->agents;
        a->agents = g;
    }
    cJSON_Delete(root);
}

static void broadcast_agent_remove(hola_host_agents_t *a, const char *agent_id) {
    a->agent_seq++;
    for (hola_host_client_t *c = a->clients; c; c = c->next) {
        if (!c->agents_sub[0]) continue;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "kind", "remove");
        cJSON_AddStringToObject(p, "agentId", agent_id);
        cJSON_AddStringToObject(p, "generation", hola_host_store_generation(a->store));
        cJSON_AddNumberToObject(p, "seq", (double)a->agent_seq);
        cJSON_AddStringToObject(p, "subscriptionId", c->agents_sub);
        send_session(c, "agent_update", p);
    }
}

static void broadcast_workspace_remove(hola_host_agents_t *a, const char *workspace_id) {
    long long seq = hola_host_store_head_seq(a->store);
    for (hola_host_client_t *c = a->clients; c; c = c->next) {
        if (!c->workspaces_sub[0]) continue;
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "kind", "remove");
        cJSON_AddStringToObject(p, "id", workspace_id);
        cJSON_AddStringToObject(p, "generation", hola_host_store_generation(a->store));
        cJSON_AddNumberToObject(p, "seq", (double)(seq > 0 ? seq : 1));
        cJSON_AddStringToObject(p, "subscriptionId", c->workspaces_sub);
        send_session(c, "workspace_update", p);
    }
}

static int clear_attention_locked(hola_host_agents_t *a, agent_t *g) {
    if (!g->requires_attention) return 0;
    g->requires_attention = 0;
    free(g->attention_reason); g->attention_reason = NULL;
    free(g->attention_ts); g->attention_ts = NULL;
    int others = 0;
    for (agent_t *x = a->agents; x; x = x->next)
        if (x != g && x->requires_attention && strcmp(x->workspace_id, g->workspace_id) == 0) others = 1;
    if (!others && g->status != ST_RUNNING) {
        hola_host_store_set_workspace_status(a->store, g->workspace_id, "done");
        broadcast_workspace_update(a, g->workspace_id);
    }
    broadcast_agent_update(a, g);
    persist_locked(a);
    return 1;
}

static void handle_clear_attention(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const cJSON *ids = jobj(msg, "agentId");
    const char *rid = req_id(msg);
    cJSON *snaps = cJSON_CreateArray();
    pthread_mutex_lock(&a->mu);
    if (cJSON_IsString(ids)) {
        agent_t *g = find_agent_locked(a, ids->valuestring);
        if (g) { clear_attention_locked(a, g); cJSON_AddItemToArray(snaps, agent_snapshot(g)); }
    } else {
        const cJSON *id;
        cJSON_ArrayForEach(id, ids) {
            agent_t *g = cJSON_IsString(id) ? find_agent_locked(a, id->valuestring) : NULL;
            if (g) { clear_attention_locked(a, g); cJSON_AddItemToArray(snaps, agent_snapshot(g)); }
        }
    }
    pthread_mutex_unlock(&a->mu);
    if (!rid) { cJSON_Delete(snaps); return; }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "agentId", cJSON_Duplicate((cJSON *)ids, 1));
    cJSON_AddItemToObject(f, "agents", snaps);
    reply_to(c, "clear_agent_attention_response", rid, f);
}

static void handle_workspace_clear_attention(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const cJSON *ws = jobj(msg, "workspaceId"), *id;
    cJSON *all = cJSON_CreateArray(), *results = cJSON_CreateArray();
    pthread_mutex_lock(&a->mu);
    cJSON *list = cJSON_IsString(ws) ? cJSON_CreateArray() : NULL;
    if (list) cJSON_AddItemToArray(list, cJSON_CreateString(ws->valuestring));
    const cJSON *iter = list ? list : ws;
    cJSON_ArrayForEach(id, iter) {
        if (!cJSON_IsString(id)) continue;
        cJSON *cleared = cJSON_CreateArray();
        for (agent_t *g = a->agents; g; g = g->next)
            if (strcmp(g->workspace_id, id->valuestring) == 0 && clear_attention_locked(a, g)) {
                cJSON_AddItemToArray(cleared, cJSON_CreateString(g->id));
                cJSON_AddItemToArray(all, cJSON_CreateString(g->id));
            }
        cJSON *r = cJSON_CreateObject();
        cJSON_AddStringToObject(r, "workspaceId", id->valuestring);
        cJSON_AddItemToObject(r, "clearedAgentIds", cleared);
        cJSON_AddTrueToObject(r, "success");
        cJSON_AddNullToObject(r, "error");
        cJSON_AddItemToArray(results, r);
    }
    pthread_mutex_unlock(&a->mu);
    cJSON_Delete(list);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "workspaceId", cJSON_Duplicate((cJSON *)ws, 1));
    cJSON_AddItemToObject(f, "clearedAgentIds", all);
    cJSON_AddItemToObject(f, "results", results);
    cJSON_AddTrueToObject(f, "success");
    cJSON_AddNullToObject(f, "error");
    reply_to(c, "workspace.clear_attention.response", req_id(msg), f);
}

static void handle_archive_or_delete(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg, int del) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId");
    char now[32];
    iso_now(now);
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id);
    char *thread = NULL;
    if (g && g->status == ST_RUNNING) thread = dupstr(g->thread_id);
    pthread_mutex_unlock(&a->mu);
    if (thread) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "threadId", thread);
        cJSON_Delete(rpc_call(a, "turn/interrupt", p, NULL, 0));
        free(thread);
    }
    pthread_mutex_lock(&a->mu);
    g = find_agent_locked(a, id);
    if (!g) { pthread_mutex_unlock(&a->mu); return; }
    char *ws_id = dupstr(g->workspace_id);
    if (del) {
        for (agent_t **pp = &a->agents; *pp; pp = &(*pp)->next)
            if (*pp == g) { *pp = g->next; break; }
        for (hola_host_client_t *cl = a->clients; cl; cl = cl->next)
            for (tl_sub_t **pt = &cl->timeline_subs; *pt;) {
                if (strcmp((*pt)->agent_id, g->id) == 0) { tl_sub_t *t = *pt; *pt = t->next; free(t); }
                else pt = &(*pt)->next;
            }
        agent_free(g);
    } else {
        setstr(&g->archived_at, now);
    }
    broadcast_agent_remove(a, id);
    pthread_mutex_unlock(&a->mu);
    if (hola_host_store_archive_workspace(a->store, ws_id) == 0) {
        pthread_mutex_lock(&a->mu);
        broadcast_workspace_remove(a, ws_id);
        pthread_mutex_unlock(&a->mu);
    }
    hola_host_agents_persist(a);
    free(ws_id);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "agentId", id);
    if (!del) cJSON_AddStringToObject(p, "archivedAt", now);
    cJSON_AddStringToObject(p, "requestId", rid ? rid : "");
    send_session(c, del ? "agent_deleted" : "agent_archived", p);
}

static void handle_update_agent(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId"), *name = jstr(msg, "name");
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id);
    if (g && name) {
        setstr(&g->title, name);
        hola_host_store_set_workspace_title(a->store, g->workspace_id, name);
        broadcast_agent_update(a, g);
        broadcast_workspace_update(a, g->workspace_id);
        persist_locked(a);
    }
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "agentId", id ? id : "");
    cJSON_AddBoolToObject(f, "accepted", g != NULL);
    if (g) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Agent not found");
    reply_to(c, "update_agent_response", rid, f);
}

static void handle_set_agent(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg, int model) {
    const char *rid = req_id(msg), *id = jstr(msg, "agentId");
    const cJSON *want = jobj(msg, model ? "modelId" : "modeId");
    const char *value = cJSON_IsString(want) ? want->valuestring : NULL;
    char error[160] = "";
    pthread_mutex_lock(&a->mu);
    agent_t *g = find_agent_locked(a, id);
    if (!g) snprintf(error, sizeof error, "Agent not found");
    else if (g->status == ST_RUNNING) snprintf(error, sizeof error, "Wait for the current turn to finish");
    else if (model) {
        const char *next = value ? value : a->default_model;
        if (!next || !*next) snprintf(error, sizeof error, "No model selected");
        else { setstr(&g->model, next); broadcast_agent_update(a, g); persist_locked(a); }
    } else if (!value || strcmp(value, "auto") != 0) {
        snprintf(error, sizeof error, "Unknown mode");
    }
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "agentId", id ? id : "");
    cJSON_AddBoolToObject(f, "accepted", error[0] == '\0');
    if (error[0]) cJSON_AddStringToObject(f, "error", error); else cJSON_AddNullToObject(f, "error");
    reply_to(c, model ? "set_agent_model_response" : "set_agent_mode_response", rid, f);
}

static void handle_project_change(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg, int remove) {
    const char *rid = req_id(msg), *pid = jstr(msg, "projectId");
    const cJSON *cn = jobj(msg, "customName");
    const char *custom = cJSON_IsString(cn) ? cn->valuestring : NULL;
    char now[32], error[120] = "";
    cJSON *ids = NULL;
    iso_now(now);
    pthread_mutex_lock(&a->mu);
    if (remove) {
        for (agent_t *g = a->agents; pid && g; g = g->next) {
            const cJSON *pj = NULL;
            cJSON *summary = hola_host_store_project_summary(a->store, g->workspace_id);
            pj = summary ? jobj(summary, "projectKey") : NULL;
            int mine = cJSON_IsString(pj) && strcmp(pj->valuestring, pid) == 0;
            cJSON_Delete(summary);
            if (mine && !g->archived_at && g->status == ST_RUNNING) snprintf(error, sizeof error, "A chat in this project is still running");
        }
        if (!error[0]) ids = hola_host_store_remove_project(a->store, pid);
    } else {
        ids = hola_host_store_rename_project(a->store, pid, custom);
    }
    if (!ids && !error[0]) snprintf(error, sizeof error, "Project not found");
    cJSON *wid;
    cJSON_ArrayForEach(wid, ids) {
        if (remove) {
            for (agent_t *g = a->agents; g; g = g->next)
                if (strcmp(g->workspace_id, wid->valuestring) == 0 && !g->archived_at) { setstr(&g->archived_at, now); broadcast_agent_remove(a, g->id); }
            broadcast_workspace_remove(a, wid->valuestring);
        } else {
            for (agent_t *g = a->agents; g; g = g->next)
                if (strcmp(g->workspace_id, wid->valuestring) == 0) broadcast_agent_update(a, g);
            broadcast_workspace_update(a, wid->valuestring);
        }
    }
    if (ids) persist_locked(a);
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "projectId", pid ? pid : "");
    cJSON_AddBoolToObject(f, "accepted", error[0] == '\0');
    if (remove) cJSON_AddItemToObject(f, "removedWorkspaceIds", ids ? cJSON_Duplicate(ids, 1) : cJSON_CreateArray());
    else if (!error[0] && custom && *custom) cJSON_AddStringToObject(f, "customName", custom);
    else cJSON_AddNullToObject(f, "customName");
    if (!remove && error[0]) { cJSON_DeleteItemFromObjectCaseSensitive(f, "customName"); cJSON_AddNullToObject(f, "customName"); }
    if (error[0]) cJSON_AddStringToObject(f, "error", error); else cJSON_AddNullToObject(f, "error");
    cJSON_Delete(ids);
    reply_to(c, remove ? "project.remove.response" : "project.rename.response", rid, f);
}

static void handle_project_icon(hola_host_client_t *c, const cJSON *msg) {
    cJSON *f = cJSON_CreateObject();
    const char *pid = jstr(msg, "projectId");
    cJSON_AddStringToObject(f, "projectId", pid ? pid : "");
    cJSON_AddBoolToObject(f, "accepted", 0);
    cJSON_AddStringToObject(f, "error", "Custom project icons are not supported");
    reply_to(c, "project.icon.set.response", req_id(msg), f);
}

static void handle_archive_workspace(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "workspaceId");
    char now[32];
    iso_now(now);
    pthread_mutex_lock(&a->mu);
    for (agent_t *g = a->agents; id && g; g = g->next)
        if (strcmp(g->workspace_id, id) == 0 && !g->archived_at) { setstr(&g->archived_at, now); broadcast_agent_remove(a, g->id); }
    int ok = id && hola_host_store_archive_workspace(a->store, id) == 0;
    if (ok) broadcast_workspace_remove(a, id);
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "workspaceId", id ? id : "");
    if (ok) cJSON_AddStringToObject(f, "archivedAt", now); else cJSON_AddNullToObject(f, "archivedAt");
    if (ok) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Workspace not found");
    reply_to(c, "archive_workspace_response", rid, f);
}

static void handle_workspace_title(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "workspaceId"), *title = jstr(msg, "title");
    int ok = id && title && hola_host_store_set_workspace_title(a->store, id, title) == 0;
    if (ok) { pthread_mutex_lock(&a->mu); broadcast_workspace_update(a, id); pthread_mutex_unlock(&a->mu); }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "workspaceId", id ? id : "");
    cJSON_AddBoolToObject(f, "accepted", ok);
    if (ok) cJSON_AddStringToObject(f, "title", title); else cJSON_AddNullToObject(f, "title");
    if (ok) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Workspace not found");
    reply_to(c, "workspace.title.set.response", rid, f);
}

static void handle_workspace_pin(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "workspaceId");
    const cJSON *pin = jobj(msg, "pinned");
    char at[32] = "";
    int ok = id && cJSON_IsBool(pin) && hola_host_store_set_pinned(a->store, id, cJSON_IsTrue(pin), at) == 0;
    if (ok) { pthread_mutex_lock(&a->mu); broadcast_workspace_update(a, id); persist_locked(a); pthread_mutex_unlock(&a->mu); }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "workspaceId", id ? id : "");
    cJSON_AddBoolToObject(f, "accepted", ok);
    if (ok && at[0]) cJSON_AddStringToObject(f, "pinnedAt", at); else cJSON_AddNullToObject(f, "pinnedAt");
    if (ok) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "Workspace not found");
    reply_to(c, "workspace.pin.set.response", rid, f);
}

static void handle_workspace_mark_unread(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "workspaceId");
    char marked[64] = "";
    pthread_mutex_lock(&a->mu);
    agent_t *best = NULL;
    for (agent_t *g = a->agents; id && g; g = g->next)
        if (strcmp(g->workspace_id, id) == 0 && !g->archived_at && g->status != ST_RUNNING &&
            (!best || strcmp(g->updated_at, best->updated_at) > 0)) best = g;
    if (best) {
        char now[32];
        iso_now(now);
        snprintf(marked, sizeof marked, "%s", best->id);
        best->requires_attention = 1;
        setstr(&best->attention_reason, "finished");
        setstr(&best->attention_ts, now);
        hola_host_store_set_workspace_status(a->store, id, "attention");
        broadcast_agent_update(a, best);
        broadcast_workspace_update(a, id);
        persist_locked(a);
    }
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "workspaceId", id ? id : "");
    if (best) cJSON_AddStringToObject(f, "markedAgentId", marked); else cJSON_AddNullToObject(f, "markedAgentId");
    cJSON_AddBoolToObject(f, "success", best != NULL);
    if (best) cJSON_AddNullToObject(f, "error"); else cJSON_AddStringToObject(f, "error", "No chat to mark as unread");
    reply_to(c, "workspace.mark_unread.response", rid, f);
}

static void label_error(hola_host_client_t *c, const char *type, const char *rid, const char *msg, const char *code) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "requestType", type);
    cJSON_AddStringToObject(f, "error", msg);
    cJSON_AddStringToObject(f, "code", code);
    reply_to(c, "rpc_error", rid, f);
}

static void broadcast_all_workspaces_locked(hola_host_agents_t *a) {
    cJSON *list = hola_host_store_workspaces(a->store), *w;
    cJSON_ArrayForEach(w, list) {
        const char *id = jstr(w, "id");
        if (id) broadcast_workspace_update(a, id);
    }
    cJSON_Delete(list);
}

static void handle_label_assign(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg), *id = jstr(msg, "workspaceId");
    const cJSON *def = jobj(msg, "label"), *flag = jobj(msg, "assigned");
    cJSON *label = NULL, *mine = NULL;
    int rc = id && cJSON_IsObject(def) && cJSON_IsBool(flag)
        ? hola_host_store_label_assign(a->store, id, jstr(def, "name"), jstr(def, "color"), cJSON_IsTrue(flag), &label, &mine) : -1;
    if (rc != 0) { label_error(c, "workspace.label.assignment.set.request", rid, rc == -2 ? "Invalid label color" : "Workspace or label not found", rc == -2 ? "invalid_label" : "not_found"); return; }
    pthread_mutex_lock(&a->mu);
    broadcast_workspace_update(a, id);
    persist_locked(a);
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "label", label);
    cJSON_AddItemToObject(f, "workspaceLabels", mine);
    reply_to(c, "workspace.label.assignment.set.response", rid, f);
}

static void handle_label_update(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *rid = req_id(msg);
    cJSON *label = NULL;
    int affected = 0, rc = hola_host_store_label_update(a->store, jstr(msg, "name"), jstr(msg, "newName"), jstr(msg, "color"), &label, &affected);
    if (rc != 0) { label_error(c, "workspace.label.update.request", rid, rc == -3 ? "A label with that name already exists" : rc == -2 ? "Invalid label" : "Label not found", rc == -3 ? "label_exists" : rc == -2 ? "invalid_label" : "not_found"); return; }
    pthread_mutex_lock(&a->mu);
    broadcast_all_workspaces_locked(a);
    persist_locked(a);
    pthread_mutex_unlock(&a->mu);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "label", label);
    cJSON_AddNumberToObject(f, "affectedWorkspaceCount", affected);
    reply_to(c, "workspace.label.update.response", rid, f);
}

static void handle_label_delete(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg, int inspect) {
    const char *rid = req_id(msg), *type = inspect ? "workspace.label.delete.inspect.request" : "workspace.label.delete.request";
    int affected = 0;
    if (inspect) affected = hola_host_store_label_count(a->store, jstr(msg, "name"));
    else if (hola_host_store_label_delete(a->store, jstr(msg, "name"), &affected) != 0) affected = -1;
    if (affected < 0) { label_error(c, type, rid, "Label not found", "not_found"); return; }
    if (!inspect) {
        pthread_mutex_lock(&a->mu);
        broadcast_all_workspaces_locked(a);
        persist_locked(a);
        pthread_mutex_unlock(&a->mu);
    }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddNumberToObject(f, "affectedWorkspaceCount", affected);
    reply_to(c, inspect ? "workspace.label.delete.inspect.response" : "workspace.label.delete.response", rid, f);
}

int hola_host_agents_handle(hola_host_agents_t *a, hola_host_client_t *c, const cJSON *msg) {
    const char *type = jstr(msg, "type");
    if (!a || !c || !type) return 0;
    if (strcmp(type, "agent.create.request") == 0) handle_create(a, c, msg);
    else if (strcmp(type, "workspace.create.request") == 0) handle_workspace_create(a, c, msg);
    else if (strcmp(type, "send_agent_message_request") == 0) handle_send(a, c, msg);
    else if (strcmp(type, "fetch_recent_provider_sessions_request") == 0) handle_fetch_recent_sessions(a, c, msg);
    else if (strcmp(type, "import_agent_request") == 0) handle_import_agent(a, c, msg);
    else if (strcmp(type, "agent.timeline.set_subscription.request") == 0) handle_timeline_subscribe(a, c, msg);
    else if (strcmp(type, "fetch_agent_timeline_request") == 0) handle_fetch_timeline(a, c, msg);
    else if (strcmp(type, "fetch_agent_request") == 0) handle_fetch_agent(a, c, msg);
    else if (strcmp(type, "cancel_agent_request") == 0) handle_cancel(a, c, msg);
    else if (strcmp(type, "agent_permission_response") == 0) handle_permission_response(a, msg);
    else if (strcmp(type, "wait_for_finish_request") == 0) handle_wait_for_finish(a, c, msg);
    else if (strcmp(type, "clear_agent_attention") == 0) handle_clear_attention(a, c, msg);
    else if (strcmp(type, "workspace.clear_attention.request") == 0) handle_workspace_clear_attention(a, c, msg);
    else if (strcmp(type, "archive_agent_request") == 0) handle_archive_or_delete(a, c, msg, 0);
    else if (strcmp(type, "delete_agent_request") == 0) handle_archive_or_delete(a, c, msg, 1);
    else if (strcmp(type, "update_agent_request") == 0) handle_update_agent(a, c, msg);
    else if (strcmp(type, "project.rename.request") == 0) handle_project_change(a, c, msg, 0);
    else if (strcmp(type, "project.remove.request") == 0) handle_project_change(a, c, msg, 1);
    else if (strcmp(type, "project.icon.set.request") == 0) handle_project_icon(c, msg);
    else if (strcmp(type, "set_agent_mode_request") == 0) handle_set_agent(a, c, msg, 0);
    else if (strcmp(type, "set_agent_model_request") == 0) handle_set_agent(a, c, msg, 1);
    else if (strcmp(type, "archive_workspace_request") == 0) handle_archive_workspace(a, c, msg);
    else if (strcmp(type, "workspace.title.set.request") == 0) handle_workspace_title(a, c, msg);
    else if (strcmp(type, "workspace.label.assignment.set.request") == 0) handle_label_assign(a, c, msg);
    else if (strcmp(type, "workspace.label.update.request") == 0) handle_label_update(a, c, msg);
    else if (strcmp(type, "workspace.label.delete.request") == 0) handle_label_delete(a, c, msg, 0);
    else if (strcmp(type, "workspace.label.delete.inspect.request") == 0) handle_label_delete(a, c, msg, 1);
    else if (strcmp(type, "workspace.pin.set.request") == 0) handle_workspace_pin(a, c, msg);
    else if (strcmp(type, "workspace.mark_unread.request") == 0) handle_workspace_mark_unread(a, c, msg);
    else return 0;
    return 1;
}

void hola_host_agents_subscribe(hola_host_agents_t *a, hola_host_client_t *c, int kind, char sub_out[37]) {
    hola_host_uuid(sub_out);
    if (!a || !c) return;
    pthread_mutex_lock(&a->mu);
    snprintf(kind == 0 ? c->agents_sub : c->workspaces_sub, 37, "%s", sub_out);
    pthread_mutex_unlock(&a->mu);
}

cJSON *hola_host_agents_models(hola_host_agents_t *a) {
    if (!a) return NULL;
    pthread_mutex_lock(&a->mu);
    if (a->models && time(NULL) - a->models_at < 60) {
        cJSON *copy = cJSON_Duplicate(a->models, 1);
        pthread_mutex_unlock(&a->mu);
        return copy;
    }
    pthread_mutex_unlock(&a->mu);
    char err[160];
    if (ensure_backend(a, err, sizeof err) != 0) return NULL;
    cJSON *r = rpc_call(a, "model/list", cJSON_CreateObject(), err, sizeof err);
    if (!r) return NULL;
    cJSON *out = cJSON_CreateArray(), *m;
    cJSON_ArrayForEach(m, jobj(r, "data")) {
        const char *id = jstr(m, "id");
        if (!id) continue;
        cJSON *e = cJSON_CreateObject(), *md = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "id", id);
        cJSON_AddStringToObject(e, "label", jstr(m, "displayName") ? jstr(m, "displayName") : id);
        if (jstr(m, "description")) cJSON_AddStringToObject(e, "description", jstr(m, "description"));
        cJSON_AddBoolToObject(e, "isDefault", cJSON_IsTrue(jobj(m, "isDefault")));
        cJSON_AddStringToObject(md, "model", jstr(m, "model") ? jstr(m, "model") : id);
        cJSON_AddItemToObject(e, "metadata", md);
        cJSON_AddItemToArray(out, e);
    }
    cJSON_Delete(r);
    int any_default = 0;
    cJSON_ArrayForEach(m, out) if (cJSON_IsTrue(jobj(m, "isDefault"))) any_default = 1;
    if (!any_default && cJSON_GetArraySize(out) > 0)
        cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetArrayItem(out, 0), "isDefault", cJSON_CreateTrue());
    pthread_mutex_lock(&a->mu);
    cJSON_Delete(a->models);
    a->models = cJSON_Duplicate(out, 1);
    a->models_at = time(NULL);
    pthread_mutex_unlock(&a->mu);
    return out;
}

long long hola_host_agents_head_seq(hola_host_agents_t *a) {
    if (!a) return 0;
    pthread_mutex_lock(&a->mu);
    long long s = a->agent_seq;
    pthread_mutex_unlock(&a->mu);
    return s;
}

cJSON *hola_host_agents_entries(hola_host_agents_t *a) {
    cJSON *arr = cJSON_CreateArray();
    if (!a) return arr;
    pthread_mutex_lock(&a->mu);
    for (agent_t *g = a->agents; g; g = g->next) {
        if (g->archived_at) continue;
        cJSON *e = cJSON_CreateObject();
        cJSON_AddItemToObject(e, "agent", agent_snapshot(g));
        cJSON_AddItemToObject(e, "project", project_json(a, g));
        cJSON_AddNumberToObject(e, "syncSeq", (double)g->update_seq);
        cJSON_AddItemToArray(arr, e);
    }
    pthread_mutex_unlock(&a->mu);
    return arr;
}

hola_host_agents_t *hola_host_agents_new(hola_host_store_t *store, const hola_host_agents_config_t *cfg) {
    hola_host_agents_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->store = store;
    if (cfg) a->cfg = *cfg;
    pthread_mutex_init(&a->mu, NULL);
    pthread_mutex_init(&a->be_mu, NULL);
    pthread_mutex_init(&a->rpc_mu, NULL);
    pthread_cond_init(&a->rpc_cv, NULL);
    pthread_cond_init(&a->idle_cv, NULL);
    a->backend_dead = 1;
    load_state(a);
    return a;
}

void hola_host_agents_free(hola_host_agents_t *a) {
    if (!a) return;
    if (a->schedules_destroy && a->schedules) a->schedules_destroy(a->schedules);
    pthread_mutex_lock(&a->mu);
    a->closing = 1;
    while (a->bg_pending > 0) pthread_cond_wait(&a->idle_cv, &a->mu);
    int reaper = a->reaper_started;
    pthread_t rt = a->reaper;
    pthread_mutex_unlock(&a->mu);
    if (reaper) pthread_join(rt, NULL);
    if (a->ext_destroy && a->ext) a->ext_destroy(a->ext);
    if (a->terminals_destroy && a->terminals) a->terminals_destroy(a->terminals);
    pthread_mutex_lock(&a->be_mu);
    if (a->backend) { a->backend->destroy(a->backend); a->backend = NULL; }
    pthread_mutex_unlock(&a->be_mu);
    while (a->agents) { agent_t *g = a->agents; a->agents = g->next; agent_free(g); }
    while (a->clients) { hola_host_client_t *c = a->clients; a->clients = c->next; while (c->timeline_subs) { tl_sub_t *t = c->timeline_subs; c->timeline_subs = t->next; free(t); } free(c); }
    free(a->default_model);
    cJSON_Delete(a->models);
    pthread_mutex_destroy(&a->mu); pthread_mutex_destroy(&a->be_mu); pthread_mutex_destroy(&a->rpc_mu);
    pthread_cond_destroy(&a->rpc_cv); pthread_cond_destroy(&a->idle_cv);
    free(a);
}
