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
#include "host_session_internal.h"
#include "host_store.h"
#include "host_terminal.h"

#include "cJSON.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_OUTPUT 0x01
#define FRAME_INPUT 0x02
#define FRAME_RESIZE 0x03
#define FRAME_RESTORE 0x05
#define MAX_ARGS 64
#define MAX_SIZE 1000
#define CAPTURE_LINES 200
#define MAX_TOMBSTONES HOLA_TERM_MAX_TERMINALS

typedef struct rec {
    struct rec *next;
    char id[37];
    char *name, *cwd, *workspace_id, *title;
} rec_t;

typedef struct sub {
    struct sub *next;
    hola_host_session_t *s;
    char id[37];
    char term[37];
    int slot;
    unsigned long long skip;
} sub_t;

typedef struct lsub {
    struct lsub *next;
    hola_host_session_t *s;
    char id[37];
    char *cwd, *workspace_id;
} lsub_t;

typedef struct hub {
    pthread_mutex_t mu;
    hola_term_mgr_t *mgr;
    rec_t *recs;
    sub_t *subs;
    lsub_t *lsubs;
    char tombs[MAX_TOMBSTONES][37];
    int ntombs;
} hub_t;

static const char *str_member(const cJSON *obj, const char *key) {
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static int int_member(const cJSON *obj, const char *key, int *out) {
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    if (!cJSON_IsNumber(v)) return 0;
    *out = (int)v->valuedouble;
    return 1;
}

static int copy_id(char out[37], const char *id) {
    if (!id || strlen(id) >= 37) return 0;
    strcpy(out, id);
    return 1;
}

static char *dup_or_null(const char *v) { return v ? strdup(v) : NULL; }

static const char *known_cwd(hola_host_session_t *s, const cJSON *msg) {
    const char *cwd = str_member(msg, "cwd");
    hola_host_store_t *st = hola_host_session_store(s);
    return cwd && st && hola_host_store_has_dir(st, cwd) ? cwd : NULL;
}

static size_t strip_ansi(unsigned char *p, size_t n) {
    size_t i = 0, o = 0;
    while (i < n) {
        unsigned char c = p[i];
        if (c == 0x1b && i + 1 < n) {
            if (p[i + 1] == '[') {
                i += 2;
                while (i < n && !(p[i] >= 0x40 && p[i] <= 0x7e)) i++;
                if (i < n) i++;
            } else if (p[i + 1] == ']') {
                i += 2;
                while (i < n && p[i] != 0x07 && p[i] != 0x1b) i++;
                if (i < n && p[i] == 0x1b) i += 2;
                else if (i < n) i++;
            } else {
                size_t j = i + 1;
                while (j < n && p[j] >= 0x20 && p[j] <= 0x2f) j++;
                i = j < n ? j + 1 : n;
            }
            continue;
        }
        if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7f)) p[o++] = c;
        i++;
    }
    return o;
}

static rec_t *rec_find(hub_t *h, const char *id) {
    for (rec_t *r = h->recs; r; r = r->next) if (strcmp(r->id, id) == 0) return r;
    return NULL;
}

static cJSON *term_info(const rec_t *r, int with_cwd) {
    cJSON *o = cJSON_CreateObject();
    if (!o) return NULL;
    cJSON_AddStringToObject(o, "id", r->id);
    cJSON_AddStringToObject(o, "name", r->name ? r->name : "Terminal");
    if (with_cwd) cJSON_AddStringToObject(o, "cwd", r->cwd);
    if (r->workspace_id) cJSON_AddStringToObject(o, "workspaceId", r->workspace_id);
    if (r->title) cJSON_AddStringToObject(o, "title", r->title);
    return o;
}

static cJSON *term_list(hub_t *h, const char *cwd, int with_cwd) {
    cJSON *arr = cJSON_CreateArray();
    if (!arr) return NULL;
    for (rec_t *r = h->recs; r; r = r->next)
        if (!cwd || strcmp(r->cwd, cwd) == 0) cJSON_AddItemToArray(arr, term_info(r, with_cwd));
    return arr;
}

static void rec_append(hub_t *h, rec_t *r) {
    rec_t **pp = &h->recs;
    while (*pp) pp = &(*pp)->next;
    *pp = r;
}

static void rec_free(rec_t *r) {
    free(r->name);
    free(r->cwd);
    free(r->workspace_id);
    free(r->title);
    free(r);
}

static void notify_lists(hub_t *h, const char *cwd) {
    for (lsub_t *l = h->lsubs; l; l = l->next) {
        cJSON *p;
        if (strcmp(l->cwd, cwd) != 0) continue;
        p = cJSON_CreateObject();
        if (!p) continue;
        cJSON_AddStringToObject(p, "subscriptionId", l->id);
        cJSON_AddStringToObject(p, "cwd", l->cwd);
        if (l->workspace_id) cJSON_AddStringToObject(p, "workspaceId", l->workspace_id);
        cJSON_AddItemToObject(p, "terminals", term_list(h, l->cwd, 0));
        hola_host_session_emit(l->s, "terminals_changed", p);
    }
}

static sub_t **sub_find_pp(hub_t *h, const hola_host_session_t *s, const char *term) {
    sub_t **pp = &h->subs;
    while (*pp && !((*pp)->s == s && strcmp((*pp)->term, term) == 0)) pp = &(*pp)->next;
    return pp;
}

static int free_slot(hub_t *h, const hola_host_session_t *s) {
    for (int slot = 0; slot < 256; slot++) {
        int used = 0;
        for (sub_t *u = h->subs; u && !used; u = u->next) used = u->s == s && u->slot == slot;
        if (!used) return slot;
    }
    return -1;
}

static void tomb_add(hub_t *h, const char *id) {
    if (h->ntombs < MAX_TOMBSTONES) copy_id(h->tombs[h->ntombs++], id);
}

static int tomb_take(hub_t *h, const char *id) {
    for (int i = 0; i < h->ntombs; i++) {
        if (strcmp(h->tombs[i], id) == 0) {
            h->tombs[i][0] = '\0';
            memmove(h->tombs[i], h->tombs[i + 1], (size_t)(h->ntombs - i - 1) * 37);
            h->ntombs--;
            return 1;
        }
    }
    return 0;
}

static void send_frame(sub_t *u, uint8_t opcode, const unsigned char *data, size_t len) {
    uint8_t *buf = malloc(len + 2);
    if (!buf) return;
    buf[0] = opcode;
    buf[1] = (uint8_t)u->slot;
    if (len) memcpy(buf + 2, data, len);
    hola_host_session_send_binary(u->s, buf, len + 2);
    free(buf);
}

static void term_output(void *ctx, const char *term_id, const unsigned char *data, size_t len, unsigned long long end) {
    hub_t *h = ctx;
    unsigned long long start = end - len;

    pthread_mutex_lock(&h->mu);
    for (sub_t *u = h->subs; u; u = u->next) {
        size_t off;
        if (strcmp(u->term, term_id) != 0 || end <= u->skip) continue;
        off = start < u->skip ? (size_t)(u->skip - start) : 0;
        send_frame(u, FRAME_OUTPUT, data + off, len - off);
    }
    pthread_mutex_unlock(&h->mu);
}

static void term_exited(void *ctx, const char *term_id, int exit_code) {
    hub_t *h = ctx;
    rec_t **rp;

    (void)exit_code;
    pthread_mutex_lock(&h->mu);
    for (rp = &h->recs; *rp && strcmp((*rp)->id, term_id) != 0; rp = &(*rp)->next) {}
    if (!*rp) {
        tomb_add(h, term_id);
        pthread_mutex_unlock(&h->mu);
        return;
    }
    rec_t *r = *rp;
    *rp = r->next;
    for (sub_t **pp = &h->subs; *pp;) {
        sub_t *u = *pp;
        if (strcmp(u->term, term_id) == 0) {
            cJSON *p = cJSON_CreateObject();
            if (p) {
                cJSON_AddStringToObject(p, "subscriptionId", u->id);
                cJSON_AddStringToObject(p, "terminalId", u->term);
                hola_host_session_emit(u->s, "terminal_stream_exit", p);
            }
            *pp = u->next;
            free(u);
        } else {
            pp = &u->next;
        }
    }
    notify_lists(h, r->cwd);
    pthread_mutex_unlock(&h->mu);
    rec_free(r);
}

static hub_t *hub_new(void) {
    hub_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    pthread_mutex_init(&h->mu, NULL);
    h->mgr = hola_term_mgr_new(term_output, term_exited, h);
    if (!h->mgr) { pthread_mutex_destroy(&h->mu); free(h); return NULL; }
    return h;
}

static void hub_destroy(void *p) {
    hub_t *h = p;

    pthread_mutex_lock(&h->mu);
    while (h->subs) { sub_t *u = h->subs; h->subs = u->next; free(u); }
    while (h->lsubs) { lsub_t *l = h->lsubs; h->lsubs = l->next; free(l->cwd); free(l->workspace_id); free(l); }
    while (h->recs) { rec_t *r = h->recs; h->recs = r->next; rec_free(r); }
    pthread_mutex_unlock(&h->mu);
    hola_term_mgr_free(h->mgr);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

static hub_t *hub_of(hola_host_session_t *s, int create) {
    static pthread_mutex_t create_mu = PTHREAD_MUTEX_INITIALIZER;
    hola_host_agents_t *a = hola_host_session_agents(s);
    hub_t *h;

    if (!a) return NULL;
    pthread_mutex_lock(&create_mu);
    h = hola_host_agents_terminals(a);
    if (!h && create) {
        h = hub_new();
        if (h) hola_host_agents_set_terminals(a, h, hub_destroy);
    }
    pthread_mutex_unlock(&create_mu);
    return h;
}

static void reply_empty_list(hola_host_session_t *s, const char *rid, const char *cwd) {
    cJSON *f = cJSON_CreateObject();
    if (cwd) cJSON_AddStringToObject(f, "cwd", cwd);
    cJSON_AddArrayToObject(f, "terminals");
    hola_host_session_reply(s, "list_terminals_response", rid, f);
}

static void h_list(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = str_member(msg, "cwd");
    hub_t *h = hub_of(s, 1);
    cJSON *f, *arr;

    if (!h) return reply_empty_list(s, rid, cwd);
    f = cJSON_CreateObject();
    pthread_mutex_lock(&h->mu);
    arr = term_list(h, cwd, 1);
    pthread_mutex_unlock(&h->mu);
    if (cwd) cJSON_AddStringToObject(f, "cwd", cwd);
    cJSON_AddItemToObject(f, "terminals", arr ? arr : cJSON_CreateArray());
    hola_host_session_reply(s, "list_terminals_response", rid, f);
}

static void h_subscribe_list(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *req_cwd = str_member(msg, "cwd");
    const char *wsid = str_member(msg, "workspaceId");
    hub_t *h = hub_of(s, 1);
    cJSON *f = cJSON_CreateObject();
    char sub[37];

    hola_host_uuid(sub);
    if (cwd && h) {
        lsub_t *l;
        pthread_mutex_lock(&h->mu);
        for (lsub_t **pp = &h->lsubs; *pp;) {
            if ((*pp)->s == s && strcmp((*pp)->cwd, cwd) == 0) {
                lsub_t *old = *pp;
                *pp = old->next;
                free(old->cwd); free(old->workspace_id); free(old);
            } else {
                pp = &(*pp)->next;
            }
        }
        l = calloc(1, sizeof *l);
        if (l) {
            l->s = s;
            memcpy(l->id, sub, 37);
            l->cwd = strdup(cwd);
            l->workspace_id = dup_or_null(wsid);
            l->next = h->lsubs;
            h->lsubs = l;
        }
        if (f) {
            cJSON_AddStringToObject(f, "subscriptionId", sub);
            cJSON_AddStringToObject(f, "cwd", cwd);
            if (wsid) cJSON_AddStringToObject(f, "workspaceId", wsid);
            cJSON_AddItemToObject(f, "terminals", term_list(h, cwd, 0));
        }
        pthread_mutex_unlock(&h->mu);
    } else if (f) {
        cJSON_AddStringToObject(f, "subscriptionId", sub);
        cJSON_AddStringToObject(f, "cwd", req_cwd ? req_cwd : "");
        if (wsid) cJSON_AddStringToObject(f, "workspaceId", wsid);
        cJSON_AddArrayToObject(f, "terminals");
    }
    hola_host_session_reply(s, "terminals_changed", rid, f);
}

static void reply_create_error(hola_host_session_t *s, const char *rid, const char *error) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddNullToObject(f, "terminal");
    cJSON_AddStringToObject(f, "error", error);
    hola_host_session_reply(s, "create_terminal_response", rid, f);
}

static void h_create(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *known = known_cwd(s, msg);
    const char *name = str_member(msg, "name"), *command = str_member(msg, "command");
    const char *wsid = str_member(msg, "workspaceId");
    const cJSON *size = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "size");
    const cJSON *args = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "args");
    const char *argv[MAX_ARGS + 2];
    hub_t *h = hub_of(s, 1);
    char id[37], err[256] = "";
    int cols = 0, rows = 0, na = 0, rc;

    if (!h || !known) return reply_create_error(s, rid, "Unknown directory");
    if (command && *command) {
        argv[na++] = command;
        for (const cJSON *a = cJSON_IsArray(args) ? args->child : NULL; a && na <= MAX_ARGS; a = a->next)
            if (cJSON_IsString(a) && a->valuestring) argv[na++] = a->valuestring;
    }
    argv[na] = NULL;
    if (int_member(size, "cols", &cols) && int_member(size, "rows", &rows)) {
        if (cols < 1 || rows < 1 || cols > MAX_SIZE || rows > MAX_SIZE) cols = rows = 0;
    }
    rc = hola_term_create(h->mgr, known, na ? (const char *const *)argv : NULL, cols, rows, id, err, sizeof err);
    if (rc != 0) return reply_create_error(s, rid, err[0] ? err : "Could not start the terminal");

    rec_t *r = calloc(1, sizeof *r);
    cJSON *info = NULL;
    int dead = 0;
    if (r) {
        copy_id(r->id, id);
        r->name = strdup(name && *name ? name : "Terminal");
        r->cwd = strdup(known);
        r->workspace_id = dup_or_null(wsid);
    }
    pthread_mutex_lock(&h->mu);
    dead = tomb_take(h, id);
    if (r && !dead) {
        rec_append(h, r);
        info = term_info(r, 1);
        notify_lists(h, known);
    }
    pthread_mutex_unlock(&h->mu);
    if (!r || dead) {
        if (r) rec_free(r);
        return reply_create_error(s, rid, dead ? "The terminal exited while it was starting" : "out of memory");
    }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "terminal", info ? info : cJSON_CreateNull());
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "create_terminal_response", rid, f);
}

static void reply_rename(hola_host_session_t *s, const char *rid, int ok, const char *error) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddBoolToObject(f, "success", ok);
    if (error) cJSON_AddStringToObject(f, "error", error);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "terminal.rename.response", rid, f);
}

static void h_rename(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *tid = str_member(msg, "terminalId"), *title = str_member(msg, "title");
    hub_t *h = hub_of(s, 0);
    int ok = 0;

    if (!h || !tid || !title) return reply_rename(s, rid, 0, "Terminal not found");
    int found = 0;
    pthread_mutex_lock(&h->mu);
    rec_t *r = rec_find(h, tid);
    if (r && strlen(title) <= 200) {
        free(r->title);
        r->title = strdup(title);
        notify_lists(h, r->cwd);
        ok = 1;
    }
    found = r != NULL;
    pthread_mutex_unlock(&h->mu);
    reply_rename(s, rid, ok, ok ? NULL : (found ? "Title too long" : "Terminal not found"));
}

static void h_kill(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *tid = str_member(msg, "terminalId");
    hub_t *h = hub_of(s, 0);
    char id[37];
    int ok = 0;

    if (h && copy_id(id, tid)) {
        pthread_mutex_lock(&h->mu);
        int known = rec_find(h, id) != NULL;
        pthread_mutex_unlock(&h->mu);

        ok = known && hola_term_kill(h->mgr, id) == 0;
    }
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "terminalId", tid ? tid : "");
    cJSON_AddBoolToObject(f, "success", ok);
    hola_host_session_reply(s, "kill_terminal_response", rid, f);
}

static void h_capture(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *tid = str_member(msg, "terminalId");
    hub_t *h = hub_of(s, 0);
    const cJSON *strip_v = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "stripAnsi");
    int strip = cJSON_IsFalse(strip_v) ? 0 : 1, start = 0, end = 0, has_start, has_end;
    unsigned char *buf = NULL;
    long n = -1;
    size_t total = 0, from, to, lno = 0;
    cJSON *lines = cJSON_CreateArray(), *f = cJSON_CreateObject();

    has_start = int_member(msg, "start", &start);
    has_end = int_member(msg, "end", &end);
    if (h && tid) {
        buf = malloc(HOLA_TERM_REPLAY_BYTES);
        if (buf) n = hola_term_replay(h->mgr, tid, buf, HOLA_TERM_REPLAY_BYTES);
    }
    if (n < 0) n = 0;
    if (strip && buf) n = (long)strip_ansi(buf, (size_t)n);

    for (long i = 0; i < n; i++) if (buf[i] == '\n') total++;
    if (n > 0 && buf[n - 1] != '\n') total++;
    from = total > CAPTURE_LINES ? total - CAPTURE_LINES : 0;
    to = total;
    if (has_start) from = start < 0 ? (size_t)((long)total + start > 0 ? (long)total + start : 0) : (size_t)start;
    if (has_end) to = end < 0 ? (size_t)((long)total + end > 0 ? (long)total + end : 0) : (size_t)end;
    if (to > total) to = total;
    if (from > to) from = to;
    for (long i = 0, a = 0; i <= n && buf && lno < to; i++) {
        if (i < n && buf[i] != '\n') continue;
        if (i == n && (a == n)) break;
        if (lno >= from) {
            long b = i;
            if (b > a && buf[b - 1] == '\r') b--;
            char *tmp = malloc((size_t)(b - a) + 1);
            if (tmp) {
                memcpy(tmp, buf + a, (size_t)(b - a));
                tmp[b - a] = '\0';
                cJSON_AddItemToArray(lines, cJSON_CreateString(tmp));
                free(tmp);
            }
        }
        lno++;
        a = i + 1;
    }
    free(buf);
    cJSON_AddStringToObject(f, "terminalId", tid ? tid : "");
    cJSON_AddItemToObject(f, "lines", lines ? lines : cJSON_CreateArray());
    cJSON_AddNumberToObject(f, "totalLines", (double)total);
    hola_host_session_reply(s, "capture_terminal_response", rid, f);
}

static void reply_subscribe_error(hola_host_session_t *s, const char *rid, const char *tid, const char *error) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "terminalId", tid ? tid : "");
    cJSON_AddStringToObject(f, "error", error);
    hola_host_session_reply(s, "subscribe_terminal_response", rid, f);
}

static void h_subscribe(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *tid = str_member(msg, "terminalId");
    const char *mode = str_member(cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "restore"), "mode");
    hub_t *h = hub_of(s, 1);
    int live = mode && strcmp(mode, "live") == 0;
    char term[37], sub_id[37], *err = NULL;
    unsigned char *buf = NULL;
    cJSON *f;

    if (!h || !copy_id(term, tid)) return reply_subscribe_error(s, rid, tid, "Terminal not found");
    if (!hola_host_session_can_binary(s)) return reply_subscribe_error(s, rid, tid, "This client did not negotiate binary frames");
    buf = malloc(HOLA_TERM_REPLAY_BYTES);
    if (!buf) return reply_subscribe_error(s, rid, tid, "out of memory");

    hola_host_uuid(sub_id);
    f = cJSON_CreateObject();
    pthread_mutex_lock(&h->mu);
    if (!rec_find(h, term)) {
        err = "Terminal not found";
    } else {
        sub_t **old = sub_find_pp(h, s, term);
        int slot = *old ? (*old)->slot : free_slot(h, s);
        if (*old) {
            sub_t *d = *old;
            *old = d->next;
            free(d);
        }
        if (slot < 0) {
            err = "Too many terminal subscriptions";
        } else {
            sub_t *u = calloc(1, sizeof *u);
            unsigned long long end = 0;

            long n = u ? hola_term_replay_at(h->mgr, term, live ? NULL : buf, live ? 0 : HOLA_TERM_REPLAY_BYTES, &end) : -1;
            if (!u) {
                err = "out of memory";
            } else if (n < 0) {
                err = "Terminal not found";
                free(u);
            } else {
                u->s = s;
                memcpy(u->id, sub_id, 37);
                memcpy(u->term, term, 37);
                u->slot = slot;
                u->skip = end;
                u->next = h->subs;
                h->subs = u;
                cJSON_AddStringToObject(f, "terminalId", term);
                cJSON_AddNumberToObject(f, "slot", slot);
                cJSON_AddStringToObject(f, "subscriptionId", sub_id);
                cJSON_AddNullToObject(f, "error");
                hola_host_session_reply(s, "subscribe_terminal_response", rid, f);
                f = NULL;
                if (!live) {
                    uint8_t *frame = malloc((size_t)n + 2);
                    if (frame) {
                        frame[0] = FRAME_RESTORE;
                        frame[1] = (uint8_t)slot;
                        if (n) memcpy(frame + 2, buf, (size_t)n);
                        hola_host_session_send_binary(s, frame, (size_t)n + 2);
                        free(frame);
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&h->mu);
    cJSON_Delete(f);
    free(buf);
    if (err) reply_subscribe_error(s, rid, tid, err);
}

static void h_unsubscribe(hola_host_session_t *s, const cJSON *msg) {
    const char *tid = str_member(msg, "terminalId");
    hub_t *h = hub_of(s, 0);
    char term[37];

    if (!h || !copy_id(term, tid)) return;
    pthread_mutex_lock(&h->mu);
    sub_t **pp = sub_find_pp(h, s, term);
    if (*pp) { sub_t *u = *pp; *pp = u->next; free(u); }
    pthread_mutex_unlock(&h->mu);
}

static void h_unsubscribe_list(hola_host_session_t *s, const cJSON *msg) {
    const char *cwd = str_member(msg, "cwd");
    hub_t *h = hub_of(s, 0);

    if (!h || !cwd) return;
    pthread_mutex_lock(&h->mu);
    for (lsub_t **pp = &h->lsubs; *pp;) {
        if ((*pp)->s == s && strcmp((*pp)->cwd, cwd) == 0) {
            lsub_t *l = *pp;
            *pp = l->next;
            free(l->cwd); free(l->workspace_id); free(l);
        } else {
            pp = &(*pp)->next;
        }
    }
    pthread_mutex_unlock(&h->mu);
}

static void h_input(hola_host_session_t *s, const cJSON *msg) {
    const char *tid = str_member(msg, "terminalId");
    const cJSON *m = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "message");
    const char *mtype = str_member(m, "type");
    hub_t *h = hub_of(s, 0);
    char term[37];
    int known;

    if (!h || !mtype || !copy_id(term, tid)) return;
    pthread_mutex_lock(&h->mu);
    known = rec_find(h, term) != NULL;
    pthread_mutex_unlock(&h->mu);
    if (!known) return;
    if (strcmp(mtype, "input") == 0) {
        const char *data = str_member(m, "data");
        if (data) hola_term_write(h->mgr, term, data, strlen(data));
    } else if (strcmp(mtype, "resize") == 0) {
        int rows = 0, cols = 0;
        if (int_member(m, "rows", &rows) && int_member(m, "cols", &cols) && rows >= 1 && cols >= 1 &&
            rows <= MAX_SIZE && cols <= MAX_SIZE)
            hola_term_resize(h->mgr, term, cols, rows);
    }

}

void hola_host_terminal_nowait(hola_host_session_t *s, const cJSON *msg, const char *type) {
    if (strcmp(type, "terminal_input") == 0) h_input(s, msg);
    else if (strcmp(type, "unsubscribe_terminal_request") == 0) h_unsubscribe(s, msg);
    else if (strcmp(type, "unsubscribe_terminals_request") == 0) h_unsubscribe_list(s, msg);
}

void hola_host_terminal_binary(hola_host_session_t *s, const uint8_t *data, size_t len) {
    hub_t *h = hub_of(s, 0);
    char term[37] = "";
    int found = 0;

    if (!h || len < 2) return;
    pthread_mutex_lock(&h->mu);
    for (sub_t *u = h->subs; u && !found; u = u->next)
        if (u->s == s && u->slot == data[1]) { memcpy(term, u->term, 37); found = 1; }
    pthread_mutex_unlock(&h->mu);
    if (!found) return;
    if (data[0] == FRAME_INPUT) {
        hola_term_write(h->mgr, term, data + 2, len - 2);
    } else if (data[0] == FRAME_RESIZE && len > 2 && len < 4096) {
        char *txt = malloc(len - 1);
        if (!txt) return;
        memcpy(txt, data + 2, len - 2);
        txt[len - 2] = '\0';
        cJSON *j = cJSON_Parse(txt);
        int rows = 0, cols = 0;
        if (int_member(j, "rows", &rows) && int_member(j, "cols", &cols) && rows >= 1 && cols >= 1 &&
            rows <= MAX_SIZE && cols <= MAX_SIZE)
            hola_term_resize(h->mgr, term, cols, rows);
        cJSON_Delete(j);
        free(txt);
    }
}

void hola_host_terminal_session_closed(hola_host_session_t *s) {
    hub_t *h = hub_of(s, 0);

    if (!h) return;
    pthread_mutex_lock(&h->mu);
    for (sub_t **pp = &h->subs; *pp;) {
        if ((*pp)->s == s) { sub_t *u = *pp; *pp = u->next; free(u); }
        else pp = &(*pp)->next;
    }
    for (lsub_t **pp = &h->lsubs; *pp;) {
        if ((*pp)->s == s) { lsub_t *l = *pp; *pp = l->next; free(l->cwd); free(l->workspace_id); free(l); }
        else pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&h->mu);
}

const hola_host_handler_t HOLA_HOST_TERMINAL_HANDLERS[] = {
    {"list_terminals_request", h_list},
    {"subscribe_terminals_request", h_subscribe_list},
    {"create_terminal_request", h_create},
    {"terminal.rename.request", h_rename},
    {"subscribe_terminal_request", h_subscribe},
    {"kill_terminal_request", h_kill},
    {"capture_terminal_request", h_capture},
    {NULL, NULL},
};
