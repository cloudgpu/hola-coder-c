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
#include "host_policy.h"
#include "host_session_internal.h"

#ifdef __APPLE__
#define HOLA_ST_MTIM st_mtimespec
#else
#define HOLA_ST_MTIM st_mtim
#endif
#include "host_b64.h"
#include "host_store.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_FILE_BYTES (5u * 1024u * 1024u)

#pragma GCC diagnostic ignored "-Wformat-truncation"

static const char *str_member(const cJSON *obj, const char *key) {
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static void iso_from(const struct timespec *ts, char out[32]) {
    struct tm tm;
    gmtime_r(&ts->tv_sec, &tm);
    size_t n = strftime(out, 32, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(out + n, 32 - n, ".%03ldZ", ts->tv_nsec / 1000000);
}

static int resolve_inside(const char *cwd, const char *rel, char out[PATH_MAX]) {
    char root[PATH_MAX], joined[PATH_MAX * 2];
    if (!cwd || !*cwd || !realpath(cwd, root)) return -1;
    if (!rel || !*rel || strcmp(rel, ".") == 0) snprintf(joined, sizeof joined, "%s", root);
    else if (rel[0] == '/') snprintf(joined, sizeof joined, "%s", rel);
    else snprintf(joined, sizeof joined, "%s/%s", root, rel);
    if (!realpath(joined, out)) return -1;
    size_t n = strlen(root);
    if (strncmp(out, root, n) != 0 || (out[n] != '\0' && out[n] != '/')) return -1;
    return 0;
}

static void h_project_add(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    hola_host_store_t *store = hola_host_session_store(s);
    const char *cwd = str_member(msg, "cwd");
    cJSON *f = cJSON_CreateObject();
    int created = 0;
    cJSON *ws = NULL;
    if (store && cwd && !hola_host_session_path_allowed(s, cwd)) {
        cJSON_AddNullToObject(f, "project");
        cJSON_AddStringToObject(f, "error", HOLA_HOST_OUTSIDE_SHARED_MSG);
        hola_host_session_reply(s, "project.add.response", rid, f);
        return;
    }
    ws = store && cwd ? hola_host_store_open_project(store, cwd, &created) : NULL;
    if (ws && created) hola_host_agents_persist(hola_host_session_agents(s));
    cJSON *project = NULL;
    if (ws) {
        const char *root = str_member(ws, "projectRootPath");
        cJSON *all = hola_host_store_projects(store), *p;
        cJSON_ArrayForEach(p, all)
            if (root && str_member(p, "projectRootPath") && strcmp(str_member(p, "projectRootPath"), root) == 0) {
                project = cJSON_Duplicate(p, 1);
                cJSON_DeleteItemFromObjectCaseSensitive(project, "syncSeq");
                break;
            }
        cJSON_Delete(all);
        cJSON_Delete(ws);
    }
    if (project) {
        cJSON_AddItemToObject(f, "project", project);
        cJSON_AddNullToObject(f, "error");
    } else {
        cJSON_AddNullToObject(f, "project");
        cJSON_AddStringToObject(f, "error", "directory_not_found");
    }
    hola_host_session_reply(s, "project.add.response", rid, f);
}

typedef struct { char path[PATH_MAX]; int dir; } sugg_t;

static int sugg_cmp(const void *a, const void *b) { return strcmp(((const sugg_t *)a)->path, ((const sugg_t *)b)->path); }

typedef struct { cJSON *dirs, *entries; int limit, n; } roots_ctx_t;

static int add_root_entry(void *ctx, const char *root) {
    roots_ctx_t *r = ctx;
    cJSON *en;

    if (r->n >= r->limit) return 0;
    en = cJSON_CreateObject();
    cJSON_AddStringToObject(en, "path", root);
    cJSON_AddStringToObject(en, "kind", "directory");
    cJSON_AddItemToArray(r->entries, en);
    cJSON_AddItemToArray(r->dirs, cJSON_CreateString(root));
    r->n++;
    return 0;
}

static void h_directory_suggestions(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *query = str_member(msg, "query");
    const cJSON *lim = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "limit");
    int limit = cJSON_IsNumber(lim) && lim->valuedouble > 0 ? (int)lim->valuedouble : 20;
    int want_files = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "includeFiles"));
    int want_dirs = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "includeDirectories"));
    hola_host_policy_t *pol = hola_host_session_policy(s);
    cJSON *f = cJSON_CreateObject(), *dirs = cJSON_AddArrayToObject(f, "directories"), *entries = cJSON_AddArrayToObject(f, "entries");
    char expanded[PATH_MAX], parent[PATH_MAX], prefix[256];

    if (pol && (!query || !*query)) {
        roots_ctx_t r = {dirs, entries, limit, 0};
        hola_host_policy_for_each_root(pol, add_root_entry, &r);
    } else if (query && *query) {

        const char *home = pol ? hola_host_policy_home(pol) : getenv("HOME");
        if (query[0] == '~' && home) snprintf(expanded, sizeof expanded, "%s%s", home, query + 1);
        else if (query[0] == '/') snprintf(expanded, sizeof expanded, "%s", query);
        else snprintf(expanded, sizeof expanded, "%s/%s", home ? home : "/", query);
        char *slash = strrchr(expanded, '/');
        if (slash) {
            snprintf(prefix, sizeof prefix, "%s", slash + 1);
            if (slash == expanded) snprintf(parent, sizeof parent, "/");
            else { *slash = '\0'; snprintf(parent, sizeof parent, "%s", expanded); }
            DIR *d = pol && !hola_host_session_path_allowed(s, parent) ? NULL : opendir(parent);
            if (d) {
                sugg_t *found = calloc(2048, sizeof *found);
                int n = 0;
                struct dirent *e;
                while (found && (e = readdir(d)) && n < 2048) {
                    if (e->d_name[0] == '.' && prefix[0] != '.') continue;
                    if (strncasecmp(e->d_name, prefix, strlen(prefix)) != 0) continue;
                    char full[PATH_MAX * 2];
                    snprintf(full, sizeof full, "%s%s%s", parent, strcmp(parent, "/") == 0 ? "" : "/", e->d_name);
                    struct stat st;
                    if (stat(full, &st) != 0) continue;
                    int is_dir = S_ISDIR(st.st_mode);
                    if ((is_dir && !want_dirs) || (!is_dir && !want_files)) continue;
                    if (pol && !hola_host_session_path_allowed(s, full)) continue;
                    snprintf(found[n].path, sizeof found[n].path, "%.*s", PATH_MAX - 1, full);
                    found[n++].dir = is_dir;
                }
                closedir(d);
                if (found) qsort(found, (size_t)n, sizeof *found, sugg_cmp);
                for (int i = 0; i < n && i < limit; i++) {
                    cJSON *en = cJSON_CreateObject();
                    cJSON_AddStringToObject(en, "path", found[i].path);
                    cJSON_AddStringToObject(en, "kind", found[i].dir ? "directory" : "file");
                    cJSON_AddItemToArray(entries, en);
                    if (found[i].dir) cJSON_AddItemToArray(dirs, cJSON_CreateString(found[i].path));
                }
                free(found);
            }
        }
    }
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "directory_suggestions_response", rid, f);
}

static const char *mime_of(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return "text/plain";
    static const struct { const char *ext, *mime; } map[] = {
        {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".gif", "image/gif"}, {".webp", "image/webp"},
        {".svg", "image/svg+xml"}, {".md", "text/markdown"}, {".json", "application/json"}, {".html", "text/html"},
        {".css", "text/css"}, {".js", "text/javascript"}, {".ts", "text/typescript"}, {".c", "text/x-c"}, {".h", "text/x-c"},
        {".py", "text/x-python"}, {".sh", "text/x-shellscript"}, {".pdf", "application/pdf"}, {".zip", "application/zip"},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) if (strcasecmp(dot, map[i].ext) == 0) return map[i].mime;
    return "text/plain";
}

static int valid_utf8(const unsigned char *p, size_t n) {
    for (size_t i = 0; i < n;) {
        if (p[i] == 0) return 0;
        size_t len = p[i] < 0x80 ? 1 : (p[i] >> 5) == 6 ? 2 : (p[i] >> 4) == 14 ? 3 : (p[i] >> 3) == 30 ? 4 : 0;
        if (!len || i + len > n) return 0;
        for (size_t k = 1; k < len; k++) if ((p[i + k] & 0xC0) != 0x80) return 0;
        i += len;
    }
    return 1;
}

static cJSON *explorer_error(const char *cwd, const char *path, const char *mode, const char *err) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    cJSON_AddStringToObject(f, "path", path ? path : "");
    cJSON_AddStringToObject(f, "mode", mode);
    cJSON_AddNullToObject(f, "directory");
    cJSON_AddNullToObject(f, "file");
    cJSON_AddStringToObject(f, "error", err);
    return f;
}

typedef struct { char name[NAME_MAX + 1]; int dir; off_t size; struct timespec mtime; } ent_t;

static int ent_cmp(const void *a, const void *b) {
    const ent_t *x = a, *y = b;
    if (x->dir != y->dir) return y->dir - x->dir;
    return strcasecmp(x->name, y->name);
}

static void h_file_explorer(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = str_member(msg, "cwd"), *rel = str_member(msg, "path"), *mode = str_member(msg, "mode");
    if (!mode) mode = "list";
    int list = strcmp(mode, "list") == 0;
    char abs[PATH_MAX];
    struct stat st;
    if (!cwd || resolve_inside(cwd, rel, abs) != 0 || stat(abs, &st) != 0) {
        hola_host_session_reply(s, "file_explorer_response", rid, explorer_error(cwd, rel ? rel : ".", list ? "list" : "file", "File not found"));
        return;
    }
    char shown[PATH_MAX];
    snprintf(shown, sizeof shown, "%s", rel && *rel ? rel : ".");

    if (list) {
        if (!S_ISDIR(st.st_mode)) {
            hola_host_session_reply(s, "file_explorer_response", rid, explorer_error(cwd, shown, "list", "Not a directory"));
            return;
        }
        DIR *d = opendir(abs);
        ent_t *ents = calloc(4096, sizeof *ents);
        int n = 0;
        struct dirent *e;
        while (d && ents && (e = readdir(d)) && n < 4096) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            char full[PATH_MAX * 2];
            snprintf(full, sizeof full, "%s/%s", abs, e->d_name);
            struct stat es;
            if (stat(full, &es) != 0) continue;
            snprintf(ents[n].name, sizeof ents[n].name, "%s", e->d_name);
            ents[n].dir = S_ISDIR(es.st_mode);
            ents[n].size = es.st_size;
            ents[n].mtime = es.HOLA_ST_MTIM;
            n++;
        }
        if (d) closedir(d);
        if (ents) qsort(ents, (size_t)n, sizeof *ents, ent_cmp);
        cJSON *f = cJSON_CreateObject(), *dir = cJSON_CreateObject(), *arr = cJSON_CreateArray();
        for (int i = 0; i < n; i++) {
            char p[PATH_MAX * 2], ts[32];
            snprintf(p, sizeof p, "%s%s%s", strcmp(shown, ".") == 0 ? "" : shown, strcmp(shown, ".") == 0 ? "" : "/", ents[i].name);
            iso_from(&ents[i].mtime, ts);
            cJSON *en = cJSON_CreateObject();
            cJSON_AddStringToObject(en, "name", ents[i].name);
            cJSON_AddStringToObject(en, "path", p);
            cJSON_AddStringToObject(en, "kind", ents[i].dir ? "directory" : "file");
            cJSON_AddNumberToObject(en, "size", (double)ents[i].size);
            cJSON_AddStringToObject(en, "modifiedAt", ts);
            cJSON_AddItemToArray(arr, en);
        }
        free(ents);
        cJSON_AddStringToObject(dir, "path", shown);
        cJSON_AddItemToObject(dir, "entries", arr);
        cJSON_AddStringToObject(f, "cwd", cwd);
        cJSON_AddStringToObject(f, "path", shown);
        cJSON_AddStringToObject(f, "mode", "list");
        cJSON_AddItemToObject(f, "directory", dir);
        cJSON_AddNullToObject(f, "file");
        cJSON_AddNullToObject(f, "error");
        hola_host_session_reply(s, "file_explorer_response", rid, f);
        return;
    }

    if (!S_ISREG(st.st_mode)) {
        hola_host_session_reply(s, "file_explorer_response", rid, explorer_error(cwd, shown, "file", "Not a file"));
        return;
    }
    if ((size_t)st.st_size > MAX_FILE_BYTES) {
        hola_host_session_reply(s, "file_explorer_response", rid, explorer_error(cwd, shown, "file", "File is too large to open"));
        return;
    }
    FILE *fp = fopen(abs, "rb");
    unsigned char *buf = malloc((size_t)st.st_size + 1);
    size_t got = fp && buf ? fread(buf, 1, (size_t)st.st_size, fp) : 0;
    if (fp) fclose(fp);
    if (!fp || !buf) {
        free(buf);
        hola_host_session_reply(s, "file_explorer_response", rid, explorer_error(cwd, shown, "file", "Unable to read the file"));
        return;
    }
    const char *name = strrchr(abs, '/') ? strrchr(abs, '/') + 1 : abs;
    const char *mime = mime_of(name);
    int image = strncmp(mime, "image/", 6) == 0 && strcmp(mime, "image/svg+xml") != 0;
    int text = !image && valid_utf8(buf, got);
    char ts[32], rev[96];
    iso_from(&st.HOLA_ST_MTIM, ts);
    snprintf(rev, sizeof rev, "%lld:%lld:%lld", (long long)st.st_size, (long long)st.HOLA_ST_MTIM.tv_sec, (long long)st.HOLA_ST_MTIM.tv_nsec);
    cJSON *file = cJSON_CreateObject(), *f = cJSON_CreateObject();
    cJSON_AddStringToObject(file, "path", shown);
    cJSON_AddStringToObject(file, "kind", image ? "image" : text ? "text" : "binary");
    cJSON_AddStringToObject(file, "encoding", text ? "utf-8" : "base64");
    if (text) {
        buf[got] = '\0';
        cJSON_AddStringToObject(file, "content", (const char *)buf);
    } else {
        char *b64 = hola_host_b64_encode(buf, got);
        cJSON_AddStringToObject(file, "content", b64 ? b64 : "");
        free(b64);
    }
    cJSON_AddStringToObject(file, "mimeType", mime);
    cJSON_AddNumberToObject(file, "size", (double)got);
    cJSON_AddStringToObject(file, "modifiedAt", ts);
    cJSON_AddStringToObject(file, "revision", rev);
    free(buf);
    cJSON_AddStringToObject(f, "cwd", cwd);
    cJSON_AddStringToObject(f, "path", shown);
    cJSON_AddStringToObject(f, "mode", "file");
    cJSON_AddNullToObject(f, "directory");
    cJSON_AddItemToObject(f, "file", file);
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "file_explorer_response", rid, f);
}

static void h_project_icon(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", str_member(msg, "cwd") ? str_member(msg, "cwd") : "");
    cJSON_AddNullToObject(f, "icon");
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "project_icon_response", rid, f);
}

static void h_project_icon_get(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "projectId", str_member(msg, "projectId") ? str_member(msg, "projectId") : "");
    cJSON_AddNullToObject(f, "icon");
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "project.icon.get.response", rid, f);
}

static void h_create_directory(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *parent = str_member(msg, "parentPath"), *name = str_member(msg, "name");
    hola_host_store_t *st = hola_host_session_store(s);
    const char *code = NULL, *text = NULL;
    char path[PATH_MAX] = "";
    cJSON *project = NULL;
    struct stat sb;
    int name_ok = name && *name && strlen(name) <= 200 && strcmp(name, ".") != 0 && strcmp(name, "..") != 0 && !strchr(name, '/') && !strchr(name, '\\');

    if (!st || !parent || !name_ok) { code = "invalid_name"; text = "That is not a valid directory name"; }
    else if (!hola_host_session_path_allowed(s, parent)) { code = "create_failed"; text = HOLA_HOST_OUTSIDE_SHARED_MSG; }
    else if (stat(parent, &sb) != 0 || !S_ISDIR(sb.st_mode)) { code = "parent_not_found"; text = "The parent directory does not exist"; }
    else {
        snprintf(path, sizeof path, "%s/%s", parent, name);
        if (mkdir(path, 0755) != 0) {
            code = errno == EEXIST ? "already_exists" : "create_failed";
            text = errno == EEXIST ? "A file or directory with that name already exists" : "Could not create the directory";
            path[0] = '\0';
        } else {
            int created = 0;
            cJSON *ws = hola_host_store_open_project(st, path, &created);
            cJSON_Delete(ws);
            project = hola_host_store_project_entry(st, path);
            if (!project) { code = "create_failed"; text = "Could not open the new directory"; }
            else hola_host_agents_persist(hola_host_session_agents(s));
        }
    }
    cJSON *f = cJSON_CreateObject();
    if (path[0] && project) { char *real = realpath(path, NULL); cJSON_AddStringToObject(f, "directoryPath", real ? real : path); free(real); }
    else cJSON_AddNullToObject(f, "directoryPath");
    cJSON_AddItemToObject(f, "project", project ? project : cJSON_CreateNull());
    if (text) cJSON_AddStringToObject(f, "error", text); else cJSON_AddNullToObject(f, "error");
    if (code) cJSON_AddStringToObject(f, "errorCode", code); else cJSON_AddNullToObject(f, "errorCode");
    hola_host_session_reply(s, "project.create_directory.response", rid, f);
}

static int valid_leaf(const char *name) {
    size_t n;
    if (!name || (n = strlen(name)) == 0 || n > 200) return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
    if (strchr(name, '/') || strchr(name, '\\')) return 0;
    return 1;
}

static int resolve_leaf(const char *cwd, const char *rel, char out[PATH_MAX]) {
    char root[PATH_MAX], parent[PATH_MAX], tmp[PATH_MAX * 2], leaf[NAME_MAX + 2], pre[PATH_MAX];
    char *slash;
    struct stat sb;
    size_t rl, ll;
    if (!cwd || !*cwd || !realpath(cwd, root)) return -1;
    if (!rel || !*rel || strcmp(rel, ".") == 0) return -1;
    rl = strlen(rel);
    if (rl >= sizeof tmp) return -1;
    memcpy(tmp, rel, rl + 1);
    slash = strrchr(tmp, '/');
    if (slash && slash != tmp) {
        *slash = '\0';
        ll = strlen(slash + 1);
        if (ll >= sizeof leaf || (size_t)(slash - tmp) >= sizeof pre) return -1;
        memcpy(leaf, slash + 1, ll + 1);
        memcpy(pre, tmp, (size_t)(slash - tmp) + 1);
    } else if (slash) {
        ll = strlen(slash + 1);
        if (ll >= sizeof leaf) return -1;
        memcpy(leaf, slash + 1, ll + 1);
        memcpy(pre, "/", 2);
    } else {
        if (rl >= sizeof leaf) return -1;
        memcpy(leaf, tmp, rl + 1);
        memcpy(pre, ".", 2);
    }
    if (!valid_leaf(leaf) || resolve_inside(root, pre, parent) != 0) return -1;
    if (strlen(parent) + 1 + strlen(leaf) >= PATH_MAX) return -1;
    strcpy(out, parent);
    strcat(out, "/");
    strcat(out, leaf);
    if (lstat(out, &sb) == 0 && S_ISLNK(sb.st_mode)) {
        char real[PATH_MAX];
        size_t n;
        if (!realpath(out, real)) return -1;
        n = strlen(root);
        if (strncmp(real, root, n) != 0 || (real[n] != '\0' && real[n] != '/')) return -1;
    }
    return 0;
}

static void rev_of(const struct stat *st, char out[96])
{
    snprintf(out, 96, "%lld:%lld:%lld", (long long)st->st_size, (long long)st->HOLA_ST_MTIM.tv_sec, (long long)st->HOLA_ST_MTIM.tv_nsec);
}

static cJSON *version_of(const char *cwd, const char *shown, const struct stat *st) {
    char ts[32], rev[96];
    iso_from(&st->HOLA_ST_MTIM, ts);
    rev_of(st, rev);
    cJSON *v = cJSON_CreateObject();
    cJSON_AddStringToObject(v, "status", "ready");
    cJSON_AddStringToObject(v, "cwd", cwd);
    cJSON_AddStringToObject(v, "path", shown);
    cJSON_AddNumberToObject(v, "size", (double)st->st_size);
    cJSON_AddStringToObject(v, "modifiedAt", ts);
    cJSON_AddStringToObject(v, "revision", rev);
    return v;
}

static void entry_reply(hola_host_session_t *s, const char *type, const char *rid, const char *cwd, const char *path,
                        const char *parent_key, const char *parent_val, const char *out_key, const char *out_val,
                        const char *err)
{
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    if (!path && parent_key) cJSON_AddNullToObject(f, "path");
    else cJSON_AddStringToObject(f, "path", path ? path : "");
    if (parent_key) cJSON_AddStringToObject(f, parent_key, parent_val ? parent_val : "");
    if (out_key) {
        if (out_val && !err) cJSON_AddStringToObject(f, out_key, out_val);
        else cJSON_AddNullToObject(f, out_key);
    }
    cJSON_AddBoolToObject(f, "success", err == NULL);
    if (err) cJSON_AddStringToObject(f, "error", err);
    else cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, type, rid, f);
}

static void write_reply(hola_host_session_t *s, const char *rid, cJSON *result)
{
    cJSON *f = cJSON_CreateObject();
    cJSON_AddItemToObject(f, "result", result);
    hola_host_session_reply(s, "fs.file.write.response", rid, f);
}

static void write_error(hola_host_session_t *s, const char *rid, const char *err)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "status", "error");
    cJSON_AddStringToObject(r, "error", err);
    write_reply(s, rid, r);
}

static const char *known_dir(hola_host_session_t *s, const char *cwd) {
    hola_host_store_t *st = hola_host_session_store(s);
    return cwd && st && hola_host_store_has_dir(st, cwd) ? cwd : NULL;
}

cJSON *hola_host_file_version(const char *cwd, const char *rel) {
    char abs[PATH_MAX];
    struct stat sb;
    if (resolve_leaf(cwd, rel, abs) != 0) {
        cJSON *v = cJSON_CreateObject();
        cJSON_AddStringToObject(v, "status", "error");
        cJSON_AddStringToObject(v, "cwd", cwd);
        cJSON_AddStringToObject(v, "path", rel);
        cJSON_AddStringToObject(v, "error", "path_not_found");
        return v;
    }
    if (stat(abs, &sb) != 0 || !S_ISREG(sb.st_mode)) {
        cJSON *v = cJSON_CreateObject();
        cJSON_AddStringToObject(v, "status", "missing");
        cJSON_AddStringToObject(v, "cwd", cwd);
        cJSON_AddStringToObject(v, "path", rel);
        return v;
    }
    return version_of(cwd, rel, &sb);
}

static const char *shown_of(const char *rel) { return rel && *rel ? rel : "."; }

static int join_rel(const char *dir, const char *leaf, char *out, size_t n) {
    size_t a = strlen(dir), b = strlen(leaf);
    if (strcmp(dir, ".") == 0) {
        if (b >= n) return -1;
        memcpy(out, leaf, b + 1);
        return 0;
    }
    if (a + 1 + b >= n) return -1;
    memcpy(out, dir, a);
    out[a] = '/';
    memcpy(out + a + 1, leaf, b + 1);
    return 0;
}

static void h_entry_create(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *kind = str_member(msg, "kind");
    char dir[PATH_MAX * 2], rel[PATH_MAX * 2], abs[PATH_MAX];
    const char *name = str_member(msg, "name");
    const char *base = str_member(msg, "parentPath");
    int is_dir = kind && strcmp(kind, "directory") == 0;
    struct stat sb;
    if (!base) base = ".";
    if (!name || !valid_leaf(name)) {
        entry_reply(s, "fs.entry.create.response", rid, cwd, NULL, "parentPath", base, NULL, NULL, "invalid_name");
        return;
    }
    if (strcmp(base, ".") == 0) memcpy(dir, ".", 2);
    else if (strlen(base) >= sizeof dir) return;
    else memcpy(dir, base, strlen(base) + 1);
    if (join_rel(dir, name, rel, sizeof rel) != 0 || !cwd || resolve_leaf(cwd, rel, abs) != 0) {
        entry_reply(s, "fs.entry.create.response", rid, cwd, NULL, "parentPath", base, NULL, NULL, "path_not_found");
        return;
    }
    if (lstat(abs, &sb) == 0) {
        entry_reply(s, "fs.entry.create.response", rid, cwd, NULL, "parentPath", base, NULL, NULL, "already_exists");
        return;
    }
    if (is_dir) {
        if (mkdir(abs, 0755) != 0) {
            entry_reply(s, "fs.entry.create.response", rid, cwd, NULL, "parentPath", base, NULL, NULL, "create_failed");
            return;
        }
    } else {
        int fd = open(abs, O_CREAT | O_EXCL | O_WRONLY, 0644);
        if (fd < 0) {
            entry_reply(s, "fs.entry.create.response", rid, cwd, NULL, "parentPath", base, NULL, NULL, errno == EEXIST ? "already_exists" : "create_failed");
            return;
        }
        close(fd);
    }
    entry_reply(s, "fs.entry.create.response", rid, cwd, rel, "parentPath", base, NULL, NULL, NULL);
}

static void h_entry_rename(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *rel = str_member(msg, "path"), *name = str_member(msg, "name");
    char src[PATH_MAX], dir[PATH_MAX * 2], nrel[PATH_MAX * 2], dst[PATH_MAX];
    char *slash;
    if (!rel || !name || !valid_leaf(name) || !cwd || resolve_leaf(cwd, rel, src) != 0) {
        entry_reply(s, "fs.entry.rename.response", rid, cwd, rel, NULL, NULL, "renamedPath", NULL, !name || !valid_leaf(name) ? "invalid_name" : "path_not_found");
        return;
    }
    snprintf(dir, sizeof dir, "%s", rel);
    slash = strrchr(dir, '/');
    if (slash) *slash = '\0'; else memcpy(dir, ".", 2);
    if (join_rel(dir, name, nrel, sizeof nrel) != 0 || resolve_leaf(cwd, nrel, dst) != 0) {
        entry_reply(s, "fs.entry.rename.response", rid, cwd, rel, NULL, NULL, "renamedPath", NULL, "path_not_found");
        return;
    }
    if (strcmp(src, dst) != 0 && rename(src, dst) != 0) {
        entry_reply(s, "fs.entry.rename.response", rid, cwd, rel, NULL, NULL, "renamedPath", NULL, errno == ENOENT ? "path_not_found" : errno == EEXIST ? "already_exists" : "rename_failed");
        return;
    }
    entry_reply(s, "fs.entry.rename.response", rid, cwd, rel, NULL, NULL, "renamedPath", nrel, NULL);
}

static int copy_tree(const char *src, const char *dst) {
    struct stat st;
    if (lstat(src, &st) != 0 || S_ISLNK(st.st_mode)) return -1;
    if (S_ISDIR(st.st_mode)) {
        DIR *d;
        struct dirent *e;
        if (mkdir(dst, 0755) != 0 && errno != EEXIST) return -1;
        d = opendir(src);
        if (!d) return -1;
        while ((e = readdir(d))) {
            char s[PATH_MAX * 2], t[PATH_MAX * 2];
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            snprintf(s, sizeof s, "%s/%s", src, e->d_name);
            snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
            if (copy_tree(s, t) != 0) { closedir(d); return -1; }
        }
        closedir(d);
        return 0;
    }
    if (!S_ISREG(st.st_mode)) return -1;
    FILE *in = fopen(src, "rb"), *out = fopen(dst, "wb");
    char buf[65536];
    size_t n;
    if (!in || !out) { if (in) fclose(in); if (out) fclose(out); return -1; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); return -1; }
    fclose(in);
    if (fclose(out) != 0) return -1;
    return 0;
}

static void h_entry_duplicate(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *rel = str_member(msg, "path");
    char src[PATH_MAX], dir[PATH_MAX * 2], leaf[NAME_MAX + 2], stem[NAME_MAX + 2], ext[NAME_MAX + 2];
    char nrel[PATH_MAX * 2], dst[PATH_MAX];
    char *slash;
    const char *dot;
    struct stat sb;
    int n;
    if (!rel || !cwd || resolve_leaf(cwd, rel, src) != 0 || lstat(src, &sb) != 0) {
        entry_reply(s, "fs.entry.duplicate.response", rid, cwd, rel, NULL, NULL, "duplicatedPath", NULL, "path_not_found");
        return;
    }
    snprintf(dir, sizeof dir, "%s", rel);
    slash = strrchr(dir, '/');
    if (slash) { snprintf(leaf, sizeof leaf, "%s", slash + 1); *slash = '\0'; }
    else { snprintf(leaf, sizeof leaf, "%s", dir); snprintf(dir, sizeof dir, "."); }
    dot = strrchr(leaf, '.');
    if (dot && dot != leaf) {
        snprintf(stem, sizeof stem, "%.*s", (int)(dot - leaf), leaf);
        snprintf(ext, sizeof ext, "%s", dot);
    } else {
        snprintf(stem, sizeof stem, "%s", leaf);
        ext[0] = '\0';
    }
    dst[0] = '\0';
    for (n = 0; n < 1000; n++) {
        char cand[NAME_MAX * 2 + 16];
        if (n == 0) snprintf(cand, sizeof cand, "%s copy%s", stem, ext);
        else snprintf(cand, sizeof cand, "%s copy %d%s", stem, n + 1, ext);
        if (join_rel(dir, cand, nrel, sizeof nrel) != 0 ||
            resolve_leaf(cwd, nrel, dst) != 0) {
            entry_reply(s, "fs.entry.duplicate.response", rid, cwd, rel, NULL, NULL, "duplicatedPath", NULL, "path_not_found");
            return;
        }
        if (lstat(dst, &sb) != 0) break;
        dst[0] = '\0';
    }
    if (!dst[0] || copy_tree(src, dst) != 0) {
        entry_reply(s, "fs.entry.duplicate.response", rid, cwd, rel, NULL, NULL, "duplicatedPath", NULL, "duplicate_failed");
        return;
    }
    entry_reply(s, "fs.entry.duplicate.response", rid, cwd, rel, NULL, NULL, "duplicatedPath", nrel, NULL);
}

static int rm_cb(const char *p, const struct stat *sb, int flag, struct FTW *ft) {
    (void)sb; (void)flag; (void)ft;
    return remove(p);
}

static void h_entry_delete(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *rel = str_member(msg, "path");
    char root[PATH_MAX], abs[PATH_MAX];
    struct stat sb;
    if (!rel || !cwd || !realpath(cwd, root)) {
        entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, "path_not_found");
        return;
    }
    if (strcmp(rel, ".") == 0 || strcmp(rel, "") == 0 || strcmp(rel, "./") == 0 ||
        resolve_leaf(cwd, rel, abs) != 0) {
        const char *err = (strcmp(rel, ".") == 0 || strcmp(rel, "") == 0 || strcmp(rel, "./") == 0)
            ? "cannot_delete_root" : "path_not_found";
        entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, err);
        return;
    }
    if (strcmp(abs, root) == 0) {
        entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, "cannot_delete_root");
        return;
    }
    if (lstat(abs, &sb) != 0) {
        entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, "path_not_found");
        return;
    }
    if (nftw(abs, rm_cb, 16, FTW_DEPTH | FTW_PHYS) != 0) {
        entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, "delete_failed");
        return;
    }
    entry_reply(s, "fs.entry.delete.response", rid, cwd, rel, NULL, NULL, NULL, NULL, NULL);
}

static void h_file_write(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *rel = str_member(msg, "path");
    const char *content = str_member(msg, "content"), *encoding = str_member(msg, "encoding");
    const char *exp_mtime = str_member(msg, "expectedModifiedAt"), *exp_rev = str_member(msg, "expectedRevision");
    char abs[PATH_MAX], tmp[PATH_MAX + 24], dir[PATH_MAX];
    struct stat sb;
    const unsigned char *bytes;
    size_t nbytes = 0;
    uint8_t *decoded = NULL;
    int fd = -1, have = 0;
    if (!rel || !cwd || !content || resolve_leaf(cwd, rel, abs) != 0) {
        write_error(s, rid, "path_not_found");
        return;
    }
    if (encoding && strcmp(encoding, "base64") == 0) {
        decoded = hola_host_b64_decode(content, &nbytes);
        if (!decoded) {
            write_error(s, rid, "invalid_content");
            return;
        }
        bytes = decoded;
    } else {
        bytes = (const unsigned char *)content;
        nbytes = strlen(content);
    }
    if (nbytes > MAX_FILE_BYTES) {
        free(decoded);
        write_error(s, rid, "file_too_large");
        return;
    }
    have = lstat(abs, &sb) == 0;
    if (have && !S_ISREG(sb.st_mode)) {
        free(decoded);
        write_error(s, rid, "not_a_file");
        return;
    }
    if (have && (exp_mtime || exp_rev)) {
        char cur_ts[32], cur_rev[96];
        iso_from(&sb.HOLA_ST_MTIM, cur_ts);
        rev_of(&sb, cur_rev);
        if ((exp_mtime && strcmp(exp_mtime, cur_ts) != 0) || (exp_rev && strcmp(exp_rev, cur_rev) != 0)) {
            cJSON *r = cJSON_CreateObject();
            cJSON_AddStringToObject(r, "status", "conflict");
            cJSON_AddItemToObject(r, "version", version_of(cwd, shown_of(rel), &sb));
            free(decoded);
            write_reply(s, rid, r);
            return;
        }
    } else if (!have && (exp_mtime || exp_rev)) {
        cJSON *r = cJSON_CreateObject(), *v = cJSON_CreateObject();
        cJSON_AddStringToObject(v, "status", "missing");
        cJSON_AddStringToObject(v, "cwd", cwd);
        cJSON_AddStringToObject(v, "path", shown_of(rel));
        cJSON_AddStringToObject(r, "status", "conflict");
        cJSON_AddItemToObject(r, "version", v);
        free(decoded);
        write_reply(s, rid, r);
        return;
    }
    snprintf(dir, sizeof dir, "%s", abs);
    *strrchr(dir, '/') = '\0';
    snprintf(tmp, sizeof tmp, "%s/.hola-write-XXXXXX", dir);
    fd = mkstemp(tmp);
    if (fd < 0) {
        free(decoded);
        write_error(s, rid, "write_failed");
        return;
    }
    size_t off = 0;
    while (off < nbytes) {
        ssize_t w = write(fd, bytes + off, nbytes - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
    free(decoded);
    if (off != nbytes || fsync(fd) != 0) {
        close(fd);
        unlink(tmp);
        write_error(s, rid, "write_failed");
        return;
    }
    close(fd);
    if (rename(tmp, abs) != 0) {
        unlink(tmp);
        write_error(s, rid, "write_failed");
        return;
    }
    if (stat(abs, &sb) != 0) {
        write_error(s, rid, "write_failed");
        return;
    }
    {
        cJSON *r = cJSON_CreateObject(), *v = version_of(cwd, shown_of(rel), &sb);
        cJSON_AddStringToObject(r, "status", "written");
        cJSON_AddStringToObject(r, "modifiedAt", cJSON_GetObjectItem(v, "modifiedAt")->valuestring);
        cJSON_AddNumberToObject(r, "size", (double)sb.st_size);
        cJSON_AddStringToObject(r, "revision", cJSON_GetObjectItem(v, "revision")->valuestring);
        cJSON_Delete(v);
        write_reply(s, rid, r);
    }
}

static void project_config_reply(hola_host_session_t *s, const cJSON *msg, const char *rid, const char *type) {
    const char *root = str_member(msg, "repoRoot");
    cJSON *f = cJSON_CreateObject(), *e;

    cJSON_AddStringToObject(f, "repoRoot", root ? root : "");
    cJSON_AddFalseToObject(f, "ok");
    e = cJSON_AddObjectToObject(f, "error");
    cJSON_AddStringToObject(e, "code", "project_not_found");
    hola_host_session_reply(s, type, rid, f);
}

static void h_read_project_config(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    project_config_reply(s, msg, rid, "read_project_config_response");
}

static void h_write_project_config(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    project_config_reply(s, msg, rid, "write_project_config_response");
}

static void h_file_subscribe(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_dir(s, str_member(msg, "cwd")), *rel = str_member(msg, "path"), *given = str_member(msg, "subscriptionId");
    char sub_id[37];
    cJSON *f = cJSON_CreateObject(), *v;
    if (given && strlen(given) < sizeof sub_id) snprintf(sub_id, sizeof sub_id, "%s", given);
    else hola_host_uuid(sub_id);
    if (!cwd || !rel) {
        v = cJSON_CreateObject();
        cJSON_AddStringToObject(v, "status", "error");
        cJSON_AddStringToObject(v, "cwd", str_member(msg, "cwd") ? str_member(msg, "cwd") : "");
        cJSON_AddStringToObject(v, "path", rel ? rel : "");
        cJSON_AddStringToObject(v, "error", "path_not_found");
    } else {
        v = hola_host_file_version(cwd, rel);
        if (strcmp(str_member(v, "status") ? str_member(v, "status") : "", "error") != 0)
            hola_host_poller_watch_file(s, cwd, rel, sub_id, v);
    }
    cJSON_AddStringToObject(f, "subscriptionId", sub_id);
    cJSON_AddItemToObject(f, "initial", v);
    hola_host_session_reply(s, "fs.file.subscribe.response", rid, f);
}

static void h_file_unsubscribe(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *id = str_member(msg, "subscriptionId");
    cJSON *f = cJSON_CreateObject();
    hola_host_poller_unwatch_file(s, id);
    cJSON_AddStringToObject(f, "subscriptionId", id ? id : "");
    hola_host_session_reply(s, "fs.file.unsubscribe.response", rid, f);
}

const hola_host_handler_t HOLA_HOST_FILES_HANDLERS[] = {
    {"project_icon_request", h_project_icon},
    {"project.icon.get.request", h_project_icon_get},
    {"project.add.request", h_project_add},
    {"project.create_directory.request", h_create_directory},
    {"read_project_config_request", h_read_project_config},
    {"write_project_config_request", h_write_project_config},
    {"directory_suggestions_request", h_directory_suggestions},
    {"file_explorer_request", h_file_explorer},
    {"fs.entry.create.request", h_entry_create},
    {"fs.entry.rename.request", h_entry_rename},
    {"fs.entry.duplicate.request", h_entry_duplicate},
    {"fs.entry.delete.request", h_entry_delete},
    {"fs.file.write.request", h_file_write},
    {"fs.file.subscribe.request", h_file_subscribe},
    {"fs.file.unsubscribe.request", h_file_unsubscribe},
    {NULL, NULL},
};
