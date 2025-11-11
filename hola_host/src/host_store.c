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

#include "host_store.h"
#include "host_session_internal.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char *path;
    char *project_id;
    char *ws_id;
    char *name;
    char *kind;
    char *status;
    char *status_at;
    char *title;
    char *pinned_at;
    cJSON *labels;
    int primary;
    int archived;
    long long seq;
} project_t;

struct hola_host_store {
    char generation[37];
    char *server_id;
    pthread_mutex_t mu;
    long long seq;
    project_t *items;
    size_t n, cap;
    cJSON *catalog;
};

static void fnv_hex(const char *s, char out[17])
{
    unsigned long long h = 14695981039346656037ULL;
    static const char *hex = "0123456789abcdef";

    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 1099511628211ULL;
    }
    for (int i = 0; i < 16; i++)
        out[i] = hex[(h >> (60 - 4 * i)) & 15];
    out[16] = '\0';
}

static void iso_now(char out[32])
{
    struct timespec ts;
    struct tm tm;
    size_t n;

    clock_gettime(CLOCK_REALTIME, &ts);
    gmtime_r(&ts.tv_sec, &tm);
    n = strftime(out, 32, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(out + n, 32 - n, ".%03ldZ", ts.tv_nsec / 1000000);
}

static char *dup_str(const char *v)
{
    size_t n;
    char *c;

    if (!v)
        return NULL;
    n = strlen(v) + 1;
    c = malloc(n);
    if (c)
        memcpy(c, v, n);
    return c;
}

hola_host_store_t *hola_host_store_new(const char *server_id)
{
    hola_host_store_t *st = calloc(1, sizeof *st);

    if (!st)
        return NULL;
    hola_host_uuid(st->generation);
    st->server_id = dup_str(server_id ? server_id : "");
    if (!st->server_id || pthread_mutex_init(&st->mu, NULL) != 0) {
        free(st->server_id);
        free(st);
        return NULL;
    }
    return st;
}

void hola_host_store_free(hola_host_store_t *store)
{
    size_t i;

    if (!store)
        return;
    for (i = 0; i < store->n; i++) {
        free(store->items[i].path);
        free(store->items[i].project_id);
        free(store->items[i].ws_id);
        free(store->items[i].name);
        free(store->items[i].kind);
        free(store->items[i].status);
        free(store->items[i].status_at);
        free(store->items[i].title);
        free(store->items[i].pinned_at);
        cJSON_Delete(store->items[i].labels);
    }
    cJSON_Delete(store->catalog);
    free(store->items);
    free(store->server_id);
    pthread_mutex_destroy(&store->mu);
    free(store);
}

const char *hola_host_store_generation(hola_host_store_t *store)
{
    return store ? store->generation : "";
}

long long hola_host_store_head_seq(hola_host_store_t *store)
{
    long long seq = 0;

    if (!store)
        return 0;
    pthread_mutex_lock(&store->mu);
    seq = store->seq;
    pthread_mutex_unlock(&store->mu);
    return seq;
}

static project_t *find_by_path(hola_host_store_t *store, const char *canon)
{
    size_t i;

    for (i = 0; i < store->n; i++) {
        if (store->items[i].primary && strcmp(store->items[i].path, canon) == 0)
            return &store->items[i];
    }
    return NULL;
}

static cJSON *workspace_json(hola_host_store_t *store, const project_t *p,
                             int with_sync)
{
    cJSON *w = cJSON_CreateObject(), *proj, *co;
    int is_git = strcmp(p->kind, "git") == 0;

    if (!w)
        return NULL;
    cJSON_AddStringToObject(w, "id", p->ws_id);
    cJSON_AddStringToObject(w, "projectId", p->project_id);
    cJSON_AddStringToObject(w, "projectDisplayName", p->name);
    cJSON_AddNullToObject(w, "projectCustomName");
    cJSON_AddNullToObject(w, "projectCustomIconRevision");
    cJSON_AddStringToObject(w, "projectRootPath", p->path);
    cJSON_AddStringToObject(w, "workspaceDirectory", p->path);
    cJSON_AddStringToObject(w, "projectKind", p->kind);
    cJSON_AddStringToObject(w, "workspaceKind", "directory");

    cJSON_AddStringToObject(w, "name", p->title ? p->title : p->name);
    if (p->title)
        cJSON_AddStringToObject(w, "title", p->title);
    else
        cJSON_AddNullToObject(w, "title");
    if (p->pinned_at)
        cJSON_AddStringToObject(w, "pinnedAt", p->pinned_at);
    else
        cJSON_AddNullToObject(w, "pinnedAt");
    if (p->labels)
        cJSON_AddItemToObject(w, "labels", cJSON_Duplicate(p->labels, 1));
    cJSON_AddNullToObject(w, "archivingAt");
    cJSON_AddStringToObject(w, "status", p->status);
    if (p->status_at)
        cJSON_AddStringToObject(w, "statusEnteredAt", p->status_at);
    else
        cJSON_AddNullToObject(w, "statusEnteredAt");
    cJSON_AddNullToObject(w, "activityAt");
    cJSON_AddNullToObject(w, "diffStat");
    cJSON_AddArrayToObject(w, "scripts");
    proj = cJSON_AddObjectToObject(w, "project");
    cJSON_AddStringToObject(proj, "projectKey", p->project_id);
    cJSON_AddStringToObject(proj, "projectName", p->name);
    cJSON_AddStringToObject(proj, "workspaceName", p->title ? p->title : p->name);
    co = cJSON_AddObjectToObject(proj, "checkout");
    cJSON_AddStringToObject(co, "cwd", p->path);
    cJSON_AddBoolToObject(co, "isGit", is_git);
    cJSON_AddNullToObject(co, "currentBranch");
    cJSON_AddNullToObject(co, "remoteUrl");
    if (is_git)
        cJSON_AddStringToObject(co, "worktreeRoot", p->path);
    else
        cJSON_AddNullToObject(co, "worktreeRoot");
    cJSON_AddFalseToObject(co, "isPaseoOwnedWorktree");
    cJSON_AddNullToObject(co, "mainRepoRoot");
    if (with_sync)
        cJSON_AddNumberToObject(w, "syncSeq", (double)p->seq);
    (void)store;
    return w;
}

static cJSON *project_entry_json(hola_host_store_t *store, const project_t *p)
{
    cJSON *e = cJSON_CreateObject();
    char key[1024];

    if (!e)
        return NULL;
    snprintf(key, sizeof key, "host:%s:%s", store->server_id, p->path);
    cJSON_AddStringToObject(e, "projectId", p->project_id);
    cJSON_AddStringToObject(e, "projectKey", key);
    cJSON_AddStringToObject(e, "projectDisplayName", p->name);
    cJSON_AddNullToObject(e, "projectCustomName");
    cJSON_AddNullToObject(e, "projectCustomIconRevision");
    cJSON_AddStringToObject(e, "projectIconRevision", "automatic:none:v1");
    cJSON_AddStringToObject(e, "projectRootPath", p->path);
    cJSON_AddStringToObject(e, "projectKind", p->kind);
    cJSON_AddNumberToObject(e, "syncSeq", (double)p->seq);
    return e;
}

cJSON *hola_host_store_open_project(hola_host_store_t *store, const char *dir, int *created)
{
    char canon[4096], git_probe[4352], pid[21], wid[21], wkey[4108];
    char *resolved, *base, *kind;
    struct stat st;
    project_t *p;
    cJSON *out = NULL;

    if (!store || !dir || !*dir)
        return NULL;
    resolved = realpath(dir, NULL);
    if (!resolved)
        return NULL;
    if (stat(resolved, &st) != 0 || !S_ISDIR(st.st_mode)) {
        free(resolved);
        return NULL;
    }
    if (strlen(resolved) >= sizeof canon) {
        free(resolved);
        return NULL;
    }
    strcpy(canon, resolved);
    free(resolved);

    snprintf(pid, sizeof pid, "prj_");
    fnv_hex(canon, pid + 4);
    snprintf(wkey, sizeof wkey, "wks:%s", canon);
    snprintf(wid, sizeof wid, "wks_");
    fnv_hex(wkey, wid + 4);

    snprintf(git_probe, sizeof git_probe, "%s/.git", canon);
    kind = (stat(git_probe, &st) == 0) ? "git" : "non_git";
    base = strrchr(canon, '/');
    base = (base && base[1]) ? base + 1 : canon;

    pthread_mutex_lock(&store->mu);
    p = find_by_path(store, canon);
    if (p) {
        if (p->archived) {
            p->archived = 0;
            store->seq++;
            p->seq = store->seq;
            if (created)
                *created = 1;
        } else if (created) {
            *created = 0;
        }
        out = workspace_json(store, p, 0);
        pthread_mutex_unlock(&store->mu);
        return out;
    }
    if (store->n == store->cap) {
        size_t ncap = store->cap ? store->cap * 2 : 8;
        project_t *ni = realloc(store->items, ncap * sizeof *ni);

        if (!ni) {
            pthread_mutex_unlock(&store->mu);
            return NULL;
        }
        store->items = ni;
        store->cap = ncap;
    }
    p = &store->items[store->n];
    memset(p, 0, sizeof *p);
    p->path = dup_str(canon);
    p->project_id = dup_str(pid);
    p->ws_id = dup_str(wid);
    p->name = dup_str(base);
    p->kind = dup_str(kind);
    p->primary = 1;
    p->status = dup_str("done");
    {
        char now[32];
        iso_now(now);
        p->status_at = dup_str(now);
    }
    if (!p->path || !p->project_id || !p->ws_id || !p->name || !p->kind || !p->status) {
        free(p->path);
        free(p->project_id);
        free(p->ws_id);
        free(p->name);
        free(p->kind);
        free(p->status);
        pthread_mutex_unlock(&store->mu);
        return NULL;
    }
    store->seq++;
    p->seq = store->seq;
    store->n++;
    if (created)
        *created = 1;
    out = workspace_json(store, p, 0);
    pthread_mutex_unlock(&store->mu);
    return out;
}

cJSON *hola_host_store_projects(hola_host_store_t *store)
{
    cJSON *arr = cJSON_CreateArray();
    size_t i;

    if (!arr)
        return NULL;
    if (!store)
        return arr;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (store->items[i].primary && !store->items[i].archived)
            cJSON_AddItemToArray(arr, project_entry_json(store, &store->items[i]));
    pthread_mutex_unlock(&store->mu);
    return arr;
}

cJSON *hola_host_store_workspaces(hola_host_store_t *store)
{
    cJSON *arr = cJSON_CreateArray();
    size_t i;

    if (!arr)
        return NULL;
    if (!store)
        return arr;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (!store->items[i].archived)
            cJSON_AddItemToArray(arr, workspace_json(store, &store->items[i], 1));
    pthread_mutex_unlock(&store->mu);
    return arr;
}

int hola_host_store_set_workspace_status(hola_host_store_t *store,
                                         const char *workspace_id,
                                         const char *status)
{
    char now[32];
    size_t i;
    int rc = -1;

    if (!store || !workspace_id || !status)
        return -1;
    if (strcmp(status, "running") != 0 && strcmp(status, "done") != 0
        && strcmp(status, "attention") != 0)
        return -1;
    iso_now(now);
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++) {
        if (strcmp(store->items[i].ws_id, workspace_id) == 0) {
            char *ns = dup_str(status), *nt = dup_str(now);

            if (ns && nt) {
                free(store->items[i].status);
                free(store->items[i].status_at);
                store->items[i].status = ns;
                store->items[i].status_at = nt;
                store->seq++;
                store->items[i].seq = store->seq;
                rc = 0;
            } else {
                free(ns);
                free(nt);
            }
            break;
        }
    }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

static project_t *clone_workspace_locked(hola_host_store_t *store, const project_t *primary)
{
    char uuid[37], wid[21];
    project_t *p;

    if (store->n == store->cap) {
        size_t ncap = store->cap ? store->cap * 2 : 8;
        project_t *ni = realloc(store->items, ncap * sizeof *ni);

        if (!ni)
            return NULL;
        store->items = ni;
        store->cap = ncap;
        primary = NULL;
    }
    (void)primary;
    hola_host_uuid(uuid);
    snprintf(wid, sizeof wid, "wks_");
    fnv_hex(uuid, wid + 4);
    p = &store->items[store->n];
    memset(p, 0, sizeof *p);
    p->ws_id = dup_str(wid);
    p->status = dup_str("done");
    return p;
}

cJSON *hola_host_store_add_workspace(hola_host_store_t *store, const char *dir)
{
    char canon[4096];
    char *resolved;
    project_t *prim, *p;
    cJSON *out = NULL;
    char now[32];

    if (!store || !dir || !*dir)
        return NULL;
    resolved = realpath(dir, NULL);
    if (!resolved)
        return NULL;
    if (strlen(resolved) >= sizeof canon) {
        free(resolved);
        return NULL;
    }
    strcpy(canon, resolved);
    free(resolved);
    {
        cJSON *w = hola_host_store_open_project(store, canon, NULL);

        if (!w)
            return NULL;
        cJSON_Delete(w);
    }
    iso_now(now);
    pthread_mutex_lock(&store->mu);
    prim = find_by_path(store, canon);
    if (!prim || !(p = clone_workspace_locked(store, prim))) {
        pthread_mutex_unlock(&store->mu);
        return NULL;
    }
    prim = find_by_path(store, canon);
    p->path = dup_str(prim->path);
    p->project_id = dup_str(prim->project_id);
    p->name = dup_str(prim->name);
    p->kind = dup_str(prim->kind);
    p->status_at = dup_str(now);
    if (!p->path || !p->project_id || !p->ws_id || !p->name || !p->kind || !p->status || !p->status_at) {
        free(p->path); free(p->project_id); free(p->ws_id); free(p->name); free(p->kind); free(p->status); free(p->status_at);
        pthread_mutex_unlock(&store->mu);
        return NULL;
    }
    p->primary = 0;
    store->seq++;
    p->seq = store->seq;
    store->n++;
    out = workspace_json(store, p, 1);
    pthread_mutex_unlock(&store->mu);
    return out;
}

cJSON *hola_host_store_workspace(hola_host_store_t *store, const char *workspace_id)
{
    cJSON *out = NULL;
    size_t i;

    if (!store || !workspace_id)
        return NULL;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (strcmp(store->items[i].ws_id, workspace_id) == 0) {
            out = workspace_json(store, &store->items[i], 1);
            break;
        }
    pthread_mutex_unlock(&store->mu);
    return out;
}

int hola_host_store_set_workspace_title(hola_host_store_t *store, const char *workspace_id, const char *title)
{
    size_t i;
    int rc = -1;

    if (!store || !workspace_id || !title)
        return -1;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (strcmp(store->items[i].ws_id, workspace_id) == 0) {
            char *t = dup_str(title);

            if (t) {
                free(store->items[i].title);
                store->items[i].title = t;
                store->seq++;
                store->items[i].seq = store->seq;
                rc = 0;
            }
            break;
        }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

int hola_host_store_set_pinned(hola_host_store_t *store, const char *workspace_id, int pinned, char *pinned_at_out)
{
    size_t i;
    int rc = -1;

    if (!store || !workspace_id)
        return -1;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (strcmp(store->items[i].ws_id, workspace_id) == 0 && !store->items[i].archived) {
            project_t *p = &store->items[i];

            if (pinned && !p->pinned_at) {
                char now[32];

                iso_now(now);
                p->pinned_at = dup_str(now);
            } else if (!pinned) {
                free(p->pinned_at);
                p->pinned_at = NULL;
            }
            if (pinned_at_out)
                snprintf(pinned_at_out, 32, "%s", p->pinned_at ? p->pinned_at : "");
            store->seq++;
            p->seq = store->seq;
            rc = 0;
            break;
        }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

cJSON *hola_host_store_project_summary(hola_host_store_t *store, const char *workspace_id)
{
    cJSON *w = hola_host_store_workspace(store, workspace_id), *proj = NULL;

    if (!w)
        return NULL;
    proj = cJSON_DetachItemFromObjectCaseSensitive(w, "project");
    cJSON_Delete(w);
    return proj;
}

int hola_host_store_archive_workspace(hola_host_store_t *store, const char *workspace_id)
{
    size_t i;
    int rc = -1;

    if (!store || !workspace_id)
        return -1;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (strcmp(store->items[i].ws_id, workspace_id) == 0 && !store->items[i].archived) {
            store->items[i].archived = 1;
            store->seq++;
            store->items[i].seq = store->seq;
            rc = 0;
            break;
        }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

cJSON *hola_host_store_project_entry(hola_host_store_t *store, const char *dir)
{
    char *resolved;
    cJSON *out = NULL;
    project_t *p;

    if (!store || !dir || !*dir)
        return NULL;
    resolved = realpath(dir, NULL);
    if (!resolved)
        return NULL;
    pthread_mutex_lock(&store->mu);
    p = find_by_path(store, resolved);
    if (p && !p->archived)
        out = project_entry_json(store, p);
    pthread_mutex_unlock(&store->mu);
    free(resolved);
    return out;
}

cJSON *hola_host_store_rename_project(hola_host_store_t *store, const char *project_id, const char *custom_name)
{
    cJSON *ids = NULL;
    const char *fallback = NULL;
    size_t i;

    if (!store || !project_id)
        return NULL;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++)
        if (!store->items[i].archived && store->items[i].primary && strcmp(store->items[i].project_id, project_id) == 0) {
            const char *slash = strrchr(store->items[i].path, '/');
            fallback = slash && slash[1] ? slash + 1 : store->items[i].path;
            break;
        }
    if (fallback) {
        const char *name = custom_name && *custom_name ? custom_name : fallback;
        ids = cJSON_CreateArray();
        for (i = 0; i < store->n; i++) {
            project_t *p = &store->items[i];
            char *copy;

            if (p->archived || strcmp(p->project_id, project_id) != 0)
                continue;
            copy = dup_str(name);
            if (!copy)
                continue;
            free(p->name);
            p->name = copy;
            store->seq++;
            p->seq = store->seq;
            cJSON_AddItemToArray(ids, cJSON_CreateString(p->ws_id));
        }
    }
    pthread_mutex_unlock(&store->mu);
    return ids;
}

cJSON *hola_host_store_remove_project(hola_host_store_t *store, const char *project_id)
{
    cJSON *ids = NULL;
    size_t i;

    if (!store || !project_id)
        return NULL;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++) {
        project_t *p = &store->items[i];

        if (p->archived || strcmp(p->project_id, project_id) != 0)
            continue;
        if (!ids)
            ids = cJSON_CreateArray();
        p->archived = 1;
        store->seq++;
        p->seq = store->seq;
        cJSON_AddItemToArray(ids, cJSON_CreateString(p->ws_id));
    }
    pthread_mutex_unlock(&store->mu);
    return ids;
}

cJSON *hola_host_store_export(hola_host_store_t *store)
{
    cJSON *arr = cJSON_CreateArray();
    size_t i;

    if (!store)
        return arr;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++) {
        const project_t *p = &store->items[i];
        cJSON *o = cJSON_CreateObject();

        cJSON_AddStringToObject(o, "path", p->path);
        cJSON_AddStringToObject(o, "projectId", p->project_id);
        cJSON_AddStringToObject(o, "workspaceId", p->ws_id);
        cJSON_AddStringToObject(o, "name", p->name);
        cJSON_AddStringToObject(o, "kind", p->kind);
        cJSON_AddStringToObject(o, "status", strcmp(p->status, "running") == 0 ? "done" : p->status);
        if (p->status_at) cJSON_AddStringToObject(o, "statusAt", p->status_at);
        if (p->title) cJSON_AddStringToObject(o, "title", p->title);
        if (p->pinned_at) cJSON_AddStringToObject(o, "pinnedAt", p->pinned_at);
        if (p->labels && cJSON_GetArraySize(p->labels)) cJSON_AddItemToObject(o, "labels", cJSON_Duplicate(p->labels, 1));
        cJSON_AddBoolToObject(o, "primary", p->primary);
        cJSON_AddBoolToObject(o, "archived", p->archived);
        cJSON_AddItemToArray(arr, o);
    }
    pthread_mutex_unlock(&store->mu);
    return arr;
}

static const char *jstr_of(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

int hola_host_store_import(hola_host_store_t *store, const cJSON *arr)
{
    const cJSON *o;
    int n = 0;

    if (!store || !cJSON_IsArray(arr))
        return -1;
    pthread_mutex_lock(&store->mu);
    cJSON_ArrayForEach(o, arr) {
        const char *path = jstr_of(o, "path"), *pid = jstr_of(o, "projectId"), *wid = jstr_of(o, "workspaceId");
        const char *name = jstr_of(o, "name"), *kind = jstr_of(o, "kind"), *status = jstr_of(o, "status");
        project_t *p;

        if (!path || !pid || !wid || !name || !kind || !status)
            continue;
        if (store->n == store->cap) {
            size_t ncap = store->cap ? store->cap * 2 : 8;
            project_t *ni = realloc(store->items, ncap * sizeof *ni);

            if (!ni)
                break;
            store->items = ni;
            store->cap = ncap;
        }
        p = &store->items[store->n];
        memset(p, 0, sizeof *p);
        p->path = dup_str(path);
        p->project_id = dup_str(pid);
        p->ws_id = dup_str(wid);
        p->name = dup_str(name);
        p->kind = dup_str(kind);
        p->status = dup_str(status);
        p->status_at = dup_str(jstr_of(o, "statusAt"));
        p->title = dup_str(jstr_of(o, "title"));
        p->pinned_at = dup_str(jstr_of(o, "pinnedAt"));
        {
            const cJSON *l = cJSON_GetObjectItemCaseSensitive((cJSON *)o, "labels");
            p->labels = cJSON_IsArray(l) ? cJSON_Duplicate(l, 1) : NULL;
        }
        p->primary = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive((cJSON *)o, "primary"));
        p->archived = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive((cJSON *)o, "archived"));
        if (!p->path || !p->project_id || !p->ws_id || !p->name || !p->kind || !p->status) {
            free(p->path); free(p->project_id); free(p->ws_id); free(p->name); free(p->kind); free(p->status);
            free(p->status_at); free(p->title); free(p->pinned_at); cJSON_Delete(p->labels);
            continue;
        }
        store->seq++;
        p->seq = store->seq;
        store->n++;
        n++;
    }
    pthread_mutex_unlock(&store->mu);
    return n;
}

int hola_host_store_has_dir(hola_host_store_t *store, const char *dir)
{
    char canon[4096];
    char *r;
    size_t i, n;
    int ok = 0;

    if (!store || !dir || !*dir)
        return 0;
    r = realpath(dir, NULL);
    if (!r)
        return 0;
    snprintf(canon, sizeof canon, "%s", r);
    free(r);
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n && !ok; i++) {
        n = strlen(store->items[i].path);
        if (strncmp(canon, store->items[i].path, n) == 0 && (canon[n] == '\0' || canon[n] == '/'))
            ok = 1;
    }
    pthread_mutex_unlock(&store->mu);
    return ok;
}

static int label_norm(const char *in, char *out, size_t n)
{
    size_t j = 0;
    int space = 0;

    for (; in && *in; in++) {
        if (*in == ' ' || *in == '\t' || *in == '\n') { space = j > 0; continue; }
        if (space && j + 1 < n) out[j++] = ' ';
        space = 0;
        if (j + 1 < n) out[j++] = *in;
    }
    out[j] = '\0';
    return j > 0;
}

static cJSON *catalog_find(hola_host_store_t *s, const char *name)
{
    cJSON *e;

    if (!s->catalog) s->catalog = cJSON_CreateArray();
    cJSON_ArrayForEach(e, s->catalog) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(e, "name");
        if (cJSON_IsString(n) && strcasecmp(n->valuestring, name) == 0) return e;
    }
    return NULL;
}

static int ws_has_label(const project_t *p, const char *name, int *index)
{
    int i = 0;
    const cJSON *e;

    cJSON_ArrayForEach(e, p->labels) {
        if (cJSON_IsString(e) && strcasecmp(e->valuestring, name) == 0) { if (index) *index = i; return 1; }
        i++;
    }
    return 0;
}

static int label_color_ok(const char *c)
{
    static const char *const ok[] = {"violet", "sky", "emerald", "orange", "pink", "indigo", "teal", "red", "amber", "blue"};
    size_t i;

    for (i = 0; c && i < sizeof ok / sizeof *ok; i++)
        if (strcmp(c, ok[i]) == 0) return 1;
    return 0;
}

cJSON *hola_host_store_labels(hola_host_store_t *store)
{
    cJSON *out;

    if (!store) return cJSON_CreateArray();
    pthread_mutex_lock(&store->mu);
    out = store->catalog ? cJSON_Duplicate(store->catalog, 1) : cJSON_CreateArray();
    pthread_mutex_unlock(&store->mu);
    return out;
}

int hola_host_store_label_assign(hola_host_store_t *store, const char *workspace_id, const char *name_in, const char *color,
                                 int assigned, cJSON **label_out, cJSON **ws_labels_out)
{
    char name[256];
    size_t i;
    int rc = -1;

    if (!store || !workspace_id || !label_norm(name_in, name, sizeof name)) return -1;
    pthread_mutex_lock(&store->mu);
    for (i = 0; i < store->n; i++) {
        project_t *p = &store->items[i];
        cJSON *def;

        if (strcmp(p->ws_id, workspace_id) != 0 || p->archived) continue;
        def = catalog_find(store, name);
        if (!def && assigned) {
            if (!label_color_ok(color)) { rc = -2; break; }
            def = cJSON_CreateObject();
            cJSON_AddStringToObject(def, "name", name);
            cJSON_AddStringToObject(def, "color", color);
            cJSON_AddItemToArray(store->catalog, def);
        }
        if (!def) { rc = -1; break; }
        if (!p->labels) p->labels = cJSON_CreateArray();
        {
            int idx = 0, has = ws_has_label(p, name, &idx);
            if (assigned && !has) cJSON_AddItemToArray(p->labels, cJSON_CreateString(cJSON_GetObjectItemCaseSensitive(def, "name")->valuestring));
            else if (!assigned && has) cJSON_DeleteItemFromArray(p->labels, idx);
        }
        store->seq++;
        p->seq = store->seq;
        if (label_out) *label_out = cJSON_Duplicate(def, 1);
        if (ws_labels_out) *ws_labels_out = cJSON_Duplicate(p->labels, 1);
        rc = 0;
        break;
    }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

int hola_host_store_label_count(hola_host_store_t *store, const char *name_in)
{
    char name[256];
    size_t i;
    int n = 0;

    if (!store || !label_norm(name_in, name, sizeof name)) return -1;
    pthread_mutex_lock(&store->mu);
    if (!catalog_find(store, name)) n = -1;
    else
        for (i = 0; i < store->n; i++)
            if (!store->items[i].archived && ws_has_label(&store->items[i], name, NULL)) n++;
    pthread_mutex_unlock(&store->mu);
    return n;
}

int hola_host_store_label_update(hola_host_store_t *store, const char *name_in, const char *new_name_in, const char *color,
                                 cJSON **label_out, int *affected)
{
    char name[256], nn[256];
    cJSON *def;
    size_t i;
    int rc = 0, n = 0;

    if (!store || !label_norm(name_in, name, sizeof name)) return -1;
    pthread_mutex_lock(&store->mu);
    def = catalog_find(store, name);
    if (!def) rc = -1;
    else if (color && !label_color_ok(color)) rc = -2;
    else if (new_name_in && !label_norm(new_name_in, nn, sizeof nn)) rc = -2;
    else if (new_name_in) {
        cJSON *other = catalog_find(store, nn);
        if (other && other != def) rc = -3;
    }
    if (rc == 0) {
        if (new_name_in) {
            cJSON_ReplaceItemInObjectCaseSensitive(def, "name", cJSON_CreateString(nn));
            for (i = 0; i < store->n; i++) {
                project_t *p = &store->items[i];
                int idx = 0;

                if (!ws_has_label(p, name, &idx)) continue;
                cJSON_ReplaceItemInArray(p->labels, idx, cJSON_CreateString(nn));
                store->seq++;
                p->seq = store->seq;
                if (!p->archived) n++;
            }
        } else {
            for (i = 0; i < store->n; i++)
                if (!store->items[i].archived && ws_has_label(&store->items[i], name, NULL)) n++;
        }
        if (color) cJSON_ReplaceItemInObjectCaseSensitive(def, "color", cJSON_CreateString(color));
        store->seq++;
        if (label_out) *label_out = cJSON_Duplicate(def, 1);
        if (affected) *affected = n;
    }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

int hola_host_store_label_delete(hola_host_store_t *store, const char *name_in, int *affected)
{
    char name[256];
    cJSON *def;
    size_t i;
    int n = 0, rc = -1;

    if (!store || !label_norm(name_in, name, sizeof name)) return -1;
    pthread_mutex_lock(&store->mu);
    def = catalog_find(store, name);
    if (def) {
        int idx = 0;

        for (i = 0; i < store->n; i++) {
            project_t *p = &store->items[i];
            if (!ws_has_label(p, name, &idx)) continue;
            cJSON_DeleteItemFromArray(p->labels, idx);
            store->seq++;
            p->seq = store->seq;
            if (!p->archived) n++;
        }
        for (idx = 0, def = store->catalog->child; def; def = def->next, idx++) {
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive(def, "name");
            if (cJSON_IsString(nm) && strcasecmp(nm->valuestring, name) == 0) break;
        }
        cJSON_DeleteItemFromArray(store->catalog, idx);
        store->seq++;
        if (affected) *affected = n;
        rc = 0;
    }
    pthread_mutex_unlock(&store->mu);
    return rc;
}

void hola_host_store_import_labels(hola_host_store_t *store, const cJSON *arr)
{
    if (!store || !cJSON_IsArray(arr)) return;
    pthread_mutex_lock(&store->mu);
    cJSON_Delete(store->catalog);
    store->catalog = cJSON_Duplicate(arr, 1);
    pthread_mutex_unlock(&store->mu);
}

const char *hola_host_json_str(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

char *hola_host_read_text_file(const char *path)
{
    FILE *f = path ? fopen(path, "rb") : NULL;
    long n;
    char *text;

    if (!f)
        return NULL;
    text = NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && n < 256L * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0) {
        text = malloc((size_t)n + 1);
        if (text && fread(text, 1, (size_t)n, f) == (size_t)n)
            text[n] = '\0';
        else {
            free(text);
            text = NULL;
        }
    }
    fclose(f);
    return text;
}

int hola_host_write_private_file(const char *path, const char *text)
{
    char tmp[1100];
    size_t len, off = 0;
    int fd, ok;

    if (!path || !text || snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return -1;
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ok = fd >= 0;
    len = strlen(text);
    while (ok && off < len) {
        ssize_t w = write(fd, text + off, len - off);
        if (w <= 0)
            ok = 0;
        else
            off += (size_t)w;
    }
    if (fd >= 0 && close(fd) != 0)
        ok = 0;
    if (ok && rename(tmp, path) != 0)
        ok = 0;
    if (!ok)
        unlink(tmp);
    return ok ? 0 : -1;
}
