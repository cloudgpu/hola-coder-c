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

#include "host_policy.h"

#include "hola/host_sandbox.h"
#include "host_agents.h"
#include "host_fs.h"
#include "host_home.h"
#include "host_session_internal.h"

#include "cJSON.h"

#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    int exists;
    dev_t dev;
    ino_t ino;
    off_t size;
    time_t mtime;
} stamp_t;

struct hola_host_policy {
    pthread_mutex_t mu;
    char dir[PATH_MAX];
    char file[PATH_MAX];
    char hola_home[PATH_MAX];
    char **roots;
    size_t nroots, caproots;
    stamp_t stamp;
};

static int canon_path(const char *path, char *out, size_t cap) {
    char work[PATH_MAX], tail[PATH_MAX * 2] = "";
    const char *q;

    if (!path || path[0] != '/' || strlen(path) >= sizeof work || !cap) return -1;
    for (q = path; *q;) {
        const char *e = strchr(q, '/');
        size_t n = e ? (size_t)(e - q) : strlen(q);
        if (n == 2 && q[0] == '.' && q[1] == '.') return -1;
        if (!e) break;
        q = e + 1;
    }
    memcpy(work, path, strlen(path) + 1);
    for (;;) {
        char *r = realpath(work, NULL);
        if (r) {
            int ok;
            if (tail[0]) ok = snprintf(out, cap, strcmp(r, "/") == 0 ? "/%s" : "%s/%s", r, tail) < (int)cap;
            else ok = snprintf(out, cap, "%s", r) < (int)cap;
            free(r);
            return ok ? 0 : -1;
        }
        if (strcmp(work, "/") == 0) return -1;
        {

            char *slash = strrchr(work, '/');
            size_t ll, tl, need;
            if (!slash) return -1;
            ll = strlen(slash + 1);
            tl = strlen(tail);
            need = ll + (tl ? tl + 1 : 0);
            if (need >= sizeof tail) return -1;
            if (tl) {
                memmove(tail + ll + 1, tail, tl + 1);
                tail[ll] = '/';
            }
            memcpy(tail, slash + 1, ll);
            tail[need] = '\0';
            if (slash == work) work[1] = '\0';
            else *slash = '\0';
        }
    }
}

static int inside(const char *root, const char *c) {
    size_t n = strlen(root);
    if (n == 1 && root[0] == '/') return 1;
    return strncmp(c, root, n) == 0 && (c[n] == '\0' || c[n] == '/');
}

static stamp_t stamp_of(const char *file) {
    stamp_t s;
    struct stat st;

    memset(&s, 0, sizeof s);
    if (stat(file, &st) == 0) {
        s.exists = 1;
        s.dev = st.st_dev;
        s.ino = st.st_ino;
        s.size = st.st_size;
        s.mtime = st.st_mtime;
    }
    return s;
}

static int stamp_eq(stamp_t a, stamp_t b) {
    return a.exists == b.exists && a.dev == b.dev && a.ino == b.ino && a.size == b.size && a.mtime == b.mtime;
}

static int is_directory(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static void clear_roots(hola_host_policy_t *p) {
    for (size_t i = 0; i < p->nroots; i++) free(p->roots[i]);
    free(p->roots);
    p->roots = NULL;
    p->nroots = p->caproots = 0;
}

static int has_root(const hola_host_policy_t *p, const char *c) {
    for (size_t i = 0; i < p->nroots; i++)
        if (strcmp(p->roots[i], c) == 0) return 1;
    return 0;
}

static int push_root(hola_host_policy_t *p, const char *c) {
    if (has_root(p, c)) return 0;
    if (p->nroots == p->caproots) {
        size_t nc = p->caproots ? p->caproots * 2 : 8;
        char **n = realloc(p->roots, nc * sizeof *n);
        if (!n) return -1;
        p->roots = n;
        p->caproots = nc;
    }
    p->roots[p->nroots] = strdup(c);
    if (!p->roots[p->nroots]) return -1;
    p->nroots++;
    return 0;
}

static void load_locked(hola_host_policy_t *p) {
    char *text;
    cJSON *doc, *arr;

    clear_roots(p);
    if (!p->stamp.exists) {
        char real[PATH_MAX];
        const char *home = p->hola_home;
        if (realpath(home, real)) home = real;
        if (*home) push_root(p, home);
        return;
    }
    text = hola_host_fs_read_path(p->file);
    doc = text ? cJSON_Parse(text) : NULL;
    free(text);
    arr = doc ? cJSON_GetObjectItemCaseSensitive(doc, "roots") : NULL;
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(doc);
        return;
    }
    cJSON *item;
    cJSON_ArrayForEach(item, arr)
        if (cJSON_IsString(item) && item->valuestring && item->valuestring[0] == '/') push_root(p, item->valuestring);
    cJSON_Delete(doc);
}

static void refresh_locked(hola_host_policy_t *p) {
    stamp_t now = stamp_of(p->file);
    if (!stamp_eq(now, p->stamp)) {
        p->stamp = now;
        load_locked(p);
    }
}

static int save_locked(hola_host_policy_t *p) {
    cJSON *doc = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(doc, "roots");
    char *text;
    int rc;

    cJSON_AddNumberToObject(doc, "v", 1);
    for (size_t i = 0; i < p->nroots; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(p->roots[i]));
    text = cJSON_Print(doc);
    cJSON_Delete(doc);
    if (!text) return -1;
    rc = hola_host_fs_mkdir_p(p->dir) == 0 && hola_host_fs_write_atomic(p->file, text, strlen(text), 0600) == 0 ? 0 : -1;
    cJSON_free(text);
    if (rc == 0) p->stamp = stamp_of(p->file);
    return rc;
}

hola_host_policy_t *hola_host_policy_open(const char *host_dir, const char *hola_home) {
    hola_host_policy_t *p = calloc(1, sizeof *p);

    if (!p) return NULL;
    if (!host_dir || !*host_dir || pthread_mutex_init(&p->mu, NULL) != 0) {
        free(p);
        return NULL;
    }
    snprintf(p->dir, sizeof p->dir, "%s", host_dir);
    snprintf(p->file, sizeof p->file, "%s/roots.json", host_dir);
    snprintf(p->hola_home, sizeof p->hola_home, "%s", hola_home ? hola_home : "");
    pthread_mutex_lock(&p->mu);
    p->stamp = stamp_of(p->file);
    load_locked(p);
    pthread_mutex_unlock(&p->mu);
    return p;
}

void hola_host_policy_free(hola_host_policy_t *p) {
    if (!p) return;
    clear_roots(p);
    pthread_mutex_destroy(&p->mu);
    free(p);
}

const char *hola_host_policy_home(const hola_host_policy_t *p) { return p ? p->hola_home : ""; }

int hola_host_policy_add(hola_host_policy_t *p, const char *dir) {
    char c[PATH_MAX];
    int rc = 0;

    if (!p || !dir || !is_directory(dir) || !realpath(dir, c)) return -1;
    pthread_mutex_lock(&p->mu);
    refresh_locked(p);
    if (!has_root(p, c)) {
        if (push_root(p, c) != 0) rc = -1;
        else rc = save_locked(p);
    }
    pthread_mutex_unlock(&p->mu);
    return rc;
}

int hola_host_policy_remove(hola_host_policy_t *p, const char *dir) {
    char c[PATH_MAX];
    int found = 0, rc;

    if (!p || !dir || canon_path(dir, c, sizeof c) != 0) return -1;
    pthread_mutex_lock(&p->mu);
    refresh_locked(p);
    for (size_t i = 0; i < p->nroots; i++) {
        if (strcmp(p->roots[i], c) != 0) continue;
        free(p->roots[i]);
        p->roots[i] = p->roots[--p->nroots];
        found = 1;
        break;
    }
    rc = found ? save_locked(p) : 1;
    pthread_mutex_unlock(&p->mu);
    return rc;
}

static int allows_locked(const hola_host_policy_t *p, const char *c) {
    for (size_t i = 0; i < p->nroots; i++)
        if (inside(p->roots[i], c)) return 1;
    return 0;
}

int hola_host_policy_allows(hola_host_policy_t *p, const char *path) {
    char c[PATH_MAX];
    int ok = 0;

    if (!p) return 1;
    if (canon_path(path, c, sizeof c) != 0) return 0;
    pthread_mutex_lock(&p->mu);
    refresh_locked(p);
    ok = allows_locked(p, c);
    pthread_mutex_unlock(&p->mu);
    return ok;
}

int hola_host_policy_check(hola_host_policy_t *p, hola_host_store_t *store, const char *path) {
    char c[PATH_MAX], cand[PATH_MAX];
    int ok = 0;

    if (!p) return 1;
    if (canon_path(path, c, sizeof c) != 0) return 0;
    pthread_mutex_lock(&p->mu);
    refresh_locked(p);
    ok = allows_locked(p, c);

    snprintf(cand, sizeof cand, "%s", c);
    while (!ok && store && strcmp(cand, "/") != 0) {
        if (hola_host_store_has_dir(store, cand)) ok = 1;
        else {
            char *slash = strrchr(cand, '/');
            if (!slash) break;
            if (slash == cand) cand[1] = '\0';
            else *slash = '\0';
        }
    }
    pthread_mutex_unlock(&p->mu);
    return ok;
}

int hola_host_policy_for_each_root(hola_host_policy_t *p, int (*fn)(void *ctx, const char *root), void *ctx) {
    int rc = 0;

    if (!p || !fn) return 0;
    pthread_mutex_lock(&p->mu);
    refresh_locked(p);
    for (size_t i = 0; i < p->nroots && rc == 0; i++) rc = fn(ctx, p->roots[i]);
    pthread_mutex_unlock(&p->mu);
    return rc;
}

hola_host_policy_t *hola_host_session_policy(hola_host_session_t *s) {
    hola_host_agents_t *ag = s ? hola_host_session_agents(s) : NULL;
    return ag ? hola_host_agents_policy(ag) : NULL;
}

int hola_host_session_path_allowed(hola_host_session_t *s, const char *path) {
    return hola_host_policy_check(hola_host_session_policy(s), s ? hola_host_session_store(s) : NULL, path);
}

static hola_host_policy_t *open_for(const char *hola_dir) {
    char host[PATH_MAX], home[PATH_MAX];

    if (!hola_dir || !*hola_dir) return NULL;
    if (snprintf(host, sizeof host, "%s/host", hola_dir) >= (int)sizeof host) return NULL;
    if (snprintf(home, sizeof home, "%s/home", hola_dir) >= (int)sizeof home) return NULL;
    return hola_host_policy_open(host, home);
}

int hola_host_roots_add(const char *hola_dir, const char *dir) {
    hola_host_policy_t *p = open_for(hola_dir);
    int rc = p ? hola_host_policy_add(p, dir) : -1;

    hola_host_policy_free(p);
    return rc;
}

int hola_host_roots_remove(const char *hola_dir, const char *dir) {
    hola_host_policy_t *p = open_for(hola_dir);
    int rc = p ? hola_host_policy_remove(p, dir) : -1;

    hola_host_policy_free(p);
    return rc;
}

int hola_host_roots_list(const char *hola_dir, int (*fn)(void *ctx, const char *root), void *ctx) {
    hola_host_policy_t *p = open_for(hola_dir);
    int rc = p ? hola_host_policy_for_each_root(p, fn, ctx) : -1;

    hola_host_policy_free(p);
    return rc;
}

static size_t trimmed_len(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') n--;
    return n;
}

int hola_host_dir_is_project_candidate(const char *real, const char *home) {
    size_t n, parts = 0;
    const char *q;

    if (!real || real[0] != '/') return 0;
    n = trimmed_len(real);
    if (n == 1) return 0;
    if (home && *home) {
        size_t hn = trimmed_len(home);
        if (hn == n && strncmp(real, home, n) == 0) return 0;
    }
    for (q = real; *q;) {
        while (*q == '/') q++;
        if (!*q) break;
        parts++;
        while (*q && *q != '/') q++;
    }
    return parts >= 2;
}
