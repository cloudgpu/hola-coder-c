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
#include "host_store.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define GIT_TIMEOUT_MS 30000
#define MAX_GIT_OUTPUT (16 * 1024 * 1024)
#define MAX_FILE_DIFF (512 * 1024)
#define MAX_DIFF_FILES 400
#define GIT_CLONE_TIMEOUT_MS 600000

#define NOT_HOLA_DIR "--", ".", ":(exclude).hola"

typedef struct {
    char *out, *err;
    size_t out_len, err_len;
    int code;
} gitres_t;

static void git_free(gitres_t *r) { free(r->out); free(r->err); memset(r, 0, sizeof *r); }

static void append(char **buf, size_t *len, const char *data, size_t n, size_t max) {
    if (*len + n > max) n = max > *len ? max - *len : 0;
    char *nb = realloc(*buf, *len + n + 1);
    if (!nb) return;
    memcpy(nb + *len, data, n);
    *len += n;
    nb[*len] = '\0';
    *buf = nb;
}

static void run_git_for(const char *dir, const char *const *args, gitres_t *r, long timeout_ms) {
    memset(r, 0, sizeof *r);
    r->code = -1;
    int po[2], pe[2];
    if (pipe(po) != 0) return;
    if (pipe(pe) != 0) { close(po[0]); close(po[1]); return; }
    size_t na = 0;
    while (args[na]) na++;
    const char **argv = calloc(na + 4, sizeof *argv);
    if (!argv) { close(po[0]); close(po[1]); close(pe[0]); close(pe[1]); return; }
    argv[0] = "git";
    argv[1] = "-C";
    argv[2] = dir;
    for (size_t i = 0; i < na; i++) argv[3 + i] = args[i];
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        dup2(po[1], 1);
        dup2(pe[1], 2);
        close(po[0]); close(po[1]); close(pe[0]); close(pe[1]);
        setenv("GIT_TERMINAL_PROMPT", "0", 1);
        setenv("GIT_OPTIONAL_LOCKS", "0", 1);
        setenv("LC_ALL", "C", 1);
        if (args[0] && strcmp(args[0], "clone") == 0) setenv("GIT_ALLOW_PROTOCOL", "https:ssh", 1);
        execvp("git", (char *const *)argv);
        _exit(127);
    }
    free(argv);
    close(po[1]);
    close(pe[1]);
    if (pid < 0) { close(po[0]); close(pe[0]); return; }
    struct pollfd p[2] = {{po[0], POLLIN, 0}, {pe[0], POLLIN, 0}};
    int open_fds = 2;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    char buf[16384];
    while (open_fds > 0) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long waited = (now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000;
        if (waited > timeout_ms) { kill(pid, SIGKILL); break; }
        int rc = poll(p, 2, 200);
        if (rc < 0 && errno == EINTR) continue;
        for (int i = 0; i < 2; i++) {
            if (p[i].fd < 0 || !(p[i].revents & (POLLIN | POLLHUP))) continue;
            ssize_t n = read(p[i].fd, buf, sizeof buf);
            if (n <= 0) { p[i].fd = -1; open_fds--; continue; }
            if (i == 0) append(&r->out, &r->out_len, buf, (size_t)n, MAX_GIT_OUTPUT);
            else append(&r->err, &r->err_len, buf, (size_t)n, 65536);
        }
    }
    for (int i = 0; i < 2; i++) if (p[i].fd >= 0) close(p[i].fd);
    int status = 0;
    waitpid(pid, &status, 0);
    r->code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (!r->out) r->out = calloc(1, 1);
    if (!r->err) r->err = calloc(1, 1);
}

static void run_git(const char *dir, const char *const *args, gitres_t *r) { run_git_for(dir, args, r, GIT_TIMEOUT_MS); }

static char *trim_end(char *s) {
    if (!s) return s;
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = '\0';
    return s;
}

static char *git_line(const char *dir, const char *const *args) {
    gitres_t r;
    run_git(dir, args, &r);
    char *res = NULL;
    if (r.code == 0 && r.out && *trim_end(r.out)) res = strdup(r.out);
    git_free(&r);
    return res;
}

static int git_ok(const char *dir, const char *const *args) {
    gitres_t r;
    run_git(dir, args, &r);
    int ok = r.code == 0;
    git_free(&r);
    return ok;
}

static const char *str_member(const cJSON *obj, const char *key) {
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static cJSON *checkout_error(const char *code, const char *message) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "code", code);
    cJSON_AddStringToObject(e, "message", message ? message : "");
    return e;
}

static void reply_action(hola_host_session_t *s, const char *type, const char *rid, const char *cwd, int ok, const char *code,
                         const char *message, cJSON *extra) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    cJSON_AddBoolToObject(f, "success", ok);
    if (extra) {
        cJSON *it = extra->child;
        while (it) { cJSON *n = it->next; cJSON_DetachItemViaPointer(extra, it); cJSON_AddItemToObject(f, it->string, it); it = n; }
        cJSON_Delete(extra);
    }
    if (ok) cJSON_AddNullToObject(f, "error"); else cJSON_AddItemToObject(f, "error", checkout_error(code, message));
    hola_host_session_reply(s, type, rid, f);
}

static const char *known_cwd(hola_host_session_t *s, const cJSON *msg) {
    const char *cwd = str_member(msg, "cwd");
    hola_host_store_t *st = hola_host_session_store(s);
    return cwd && st && hola_host_store_has_dir(st, cwd) ? cwd : NULL;
}

static const char *error_code_for(const char *err) {
    if (err && (strstr(err, "CONFLICT") || strstr(err, "Merge conflict") || strstr(err, "conflict"))) return "MERGE_CONFLICT";
    if (err && strstr(err, "not a git repository")) return "NOT_GIT_REPO";
    return "UNKNOWN";
}

static const char *first_line(char *text) {
    if (!text) return "";
    char *nl = strchr(text, '\n');
    if (nl) *nl = '\0';
    return text;
}

static void fail_reply(hola_host_session_t *s, const char *type, const char *rid, const char *cwd, const char *why) {
    reply_action(s, type, rid, cwd, 0, "NOT_ALLOWED", why, NULL);
}

static char *detect_base(const char *cwd) {
    const char *a1[] = {"symbolic-ref", "--short", "-q", "refs/remotes/origin/HEAD", NULL};
    char *r = git_line(cwd, a1);
    if (r) {
        trim_end(r);
        char *slash = strchr(r, '/');
        char *base = strdup(slash ? slash + 1 : r);
        free(r);
        return base;
    }
    const char *a2[] = {"show-ref", "--verify", "--quiet", "refs/heads/main", NULL};
    if (git_ok(cwd, a2)) return strdup("main");
    const char *a3[] = {"show-ref", "--verify", "--quiet", "refs/heads/master", NULL};
    if (git_ok(cwd, a3)) return strdup("master");
    return NULL;
}

static int ahead_behind(const char *cwd, const char *left, const char *right, int *ahead, int *behind) {
    char range[600];
    snprintf(range, sizeof range, "%s...%s", left, right);
    const char *a[] = {"rev-list", "--left-right", "--count", range, NULL};
    char *r = git_line(cwd, a);
    int ok = r && sscanf(r, "%d %d", behind, ahead) == 2;
    free(r);
    return ok;
}

static cJSON *status_payload(const char *cwd) {
    cJSON *f = cJSON_CreateObject();
    const char *top_args[] = {"rev-parse", "--show-toplevel", NULL};
    char *top = git_line(cwd, top_args);
    cJSON_AddStringToObject(f, "cwd", cwd);
    if (!top) {
        cJSON_AddFalseToObject(f, "isGit");
        cJSON_AddNullToObject(f, "repoRoot");
        cJSON_AddNullToObject(f, "currentBranch");
        cJSON_AddNullToObject(f, "isDirty");
        cJSON_AddNullToObject(f, "baseRef");
        cJSON_AddNullToObject(f, "aheadBehind");
        cJSON_AddNullToObject(f, "upstreamRef");
        cJSON_AddNullToObject(f, "aheadOfOrigin");
        cJSON_AddNullToObject(f, "behindOfOrigin");
        cJSON_AddBoolToObject(f, "hasRemote", 0);
        cJSON_AddNullToObject(f, "remoteUrl");
        cJSON_AddFalseToObject(f, "isPaseoOwnedWorktree");
        cJSON_AddNullToObject(f, "error");
        return f;
    }
    trim_end(top);
    cJSON_AddTrueToObject(f, "isGit");
    cJSON_AddStringToObject(f, "repoRoot", top);
    free(top);
    cJSON_AddNullToObject(f, "mainRepoRoot");

    const char *br_args[] = {"symbolic-ref", "--short", "-q", "HEAD", NULL};
    char *branch = git_line(cwd, br_args);
    if (branch) trim_end(branch);
    if (branch) cJSON_AddStringToObject(f, "currentBranch", branch); else cJSON_AddNullToObject(f, "currentBranch");

    const char *st_args[] = {"status", "--porcelain", NOT_HOLA_DIR, NULL};
    char *dirty = git_line(cwd, st_args);
    cJSON_AddBoolToObject(f, "isDirty", dirty != NULL);
    free(dirty);

    char *base = detect_base(cwd);
    if (base) cJSON_AddStringToObject(f, "baseRef", base); else cJSON_AddNullToObject(f, "baseRef");
    int ahead = 0, behind = 0;
    if (branch && base && strcmp(branch, base) != 0 && ahead_behind(cwd, base, "HEAD", &ahead, &behind)) {
        cJSON *ab = cJSON_AddObjectToObject(f, "aheadBehind");
        cJSON_AddNumberToObject(ab, "ahead", ahead);
        cJSON_AddNumberToObject(ab, "behind", behind);
    } else {
        cJSON_AddNullToObject(f, "aheadBehind");
    }
    const char *up_args[] = {"rev-parse", "--symbolic-full-name", "@{upstream}", NULL};
    char *up = git_line(cwd, up_args);
    if (up) trim_end(up);
    if (up) cJSON_AddStringToObject(f, "upstreamRef", up); else cJSON_AddNullToObject(f, "upstreamRef");
    if (up && ahead_behind(cwd, "@{upstream}", "HEAD", &ahead, &behind)) {
        cJSON_AddNumberToObject(f, "aheadOfOrigin", ahead);
        cJSON_AddNumberToObject(f, "behindOfOrigin", behind);
    } else {
        cJSON_AddNullToObject(f, "aheadOfOrigin");
        cJSON_AddNullToObject(f, "behindOfOrigin");
    }
    const char *rm_args[] = {"remote", NULL};
    char *remotes = git_line(cwd, rm_args);
    cJSON_AddBoolToObject(f, "hasRemote", remotes != NULL);
    char *url = NULL;
    if (remotes) {
        char *nl = strchr(remotes, '\n');
        if (nl) *nl = '\0';
        const char *u_args[] = {"remote", "get-url", remotes, NULL};
        url = git_line(cwd, u_args);
        if (url) trim_end(url);
    }
    if (url) cJSON_AddStringToObject(f, "remoteUrl", url); else cJSON_AddNullToObject(f, "remoteUrl");
    cJSON_AddFalseToObject(f, "isPaseoOwnedWorktree");
    cJSON_AddNullToObject(f, "error");
    free(branch); free(base); free(up); free(remotes); free(url);
    return f;
}

static void h_status(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *known = known_cwd(s, msg), *cwd = known ? known : str_member(msg, "cwd");
    cJSON *f = known ? status_payload(known) : NULL;
    if (!f) {
        f = cJSON_CreateObject();
        cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
        cJSON_AddFalseToObject(f, "isGit");
        cJSON_AddNullToObject(f, "repoRoot"); cJSON_AddNullToObject(f, "currentBranch"); cJSON_AddNullToObject(f, "isDirty");
        cJSON_AddNullToObject(f, "baseRef"); cJSON_AddNullToObject(f, "aheadBehind"); cJSON_AddNullToObject(f, "upstreamRef");
        cJSON_AddNullToObject(f, "aheadOfOrigin"); cJSON_AddNullToObject(f, "behindOfOrigin");
        cJSON_AddBoolToObject(f, "hasRemote", 0); cJSON_AddNullToObject(f, "remoteUrl");
        cJSON_AddFalseToObject(f, "isPaseoOwnedWorktree"); cJSON_AddNullToObject(f, "error");
    }
    hola_host_session_reply(s, "checkout_status_response", rid, f);
}

static cJSON *new_hunk(int os, int oc, int ns, int nc, const char *header) {
    cJSON *h = cJSON_CreateObject(), *lines = cJSON_AddArrayToObject(h, "lines");
    cJSON_AddNumberToObject(h, "oldStart", os);
    cJSON_AddNumberToObject(h, "oldCount", oc);
    cJSON_AddNumberToObject(h, "newStart", ns);
    cJSON_AddNumberToObject(h, "newCount", nc);
    cJSON *hl = cJSON_CreateObject();
    cJSON_AddStringToObject(hl, "type", "header");
    cJSON_AddStringToObject(hl, "content", header);
    cJSON_AddItemToArray(lines, hl);
    return h;
}

static void parse_unified_diff(const char *text, cJSON *files) {
    cJSON *file = NULL, *hunk = NULL;
    int adds = 0, dels = 0;
    const char *p = text;
    char line[8192];
    int file_has_diff_bytes = 0;
    size_t file_bytes = 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        size_t cp = n < sizeof line - 1 ? n : sizeof line - 1;
        memcpy(line, p, cp);
        line[cp] = '\0';
        p = nl ? nl + 1 : p + n;
        if (strncmp(line, "diff --git ", 11) == 0 || strncmp(line, "diff --no-index ", 16) == 0) {
            if (file) { cJSON_ReplaceItemInObjectCaseSensitive(file, "additions", cJSON_CreateNumber(adds)); cJSON_ReplaceItemInObjectCaseSensitive(file, "deletions", cJSON_CreateNumber(dels)); }
            file = cJSON_CreateObject();
            hunk = NULL;
            adds = dels = 0;
            file_bytes = 0;
            file_has_diff_bytes = 0;

            const char *b = strstr(line, " b/");
            cJSON_AddStringToObject(file, "path", b ? b + 3 : "");
            cJSON_AddBoolToObject(file, "isNew", 0);
            cJSON_AddBoolToObject(file, "isDeleted", 0);
            cJSON_AddNumberToObject(file, "additions", 0);
            cJSON_AddNumberToObject(file, "deletions", 0);
            cJSON_AddArrayToObject(file, "hunks");
            cJSON_AddStringToObject(file, "status", "ok");
            if (cJSON_GetArraySize(files) < MAX_DIFF_FILES) cJSON_AddItemToArray(files, file);
            else { cJSON_Delete(file); file = NULL; }
            continue;
        }
        if (!file) continue;
        if (strncmp(line, "new file mode", 13) == 0) { cJSON_ReplaceItemInObjectCaseSensitive(file, "isNew", cJSON_CreateTrue()); continue; }
        if (strncmp(line, "deleted file mode", 17) == 0) { cJSON_ReplaceItemInObjectCaseSensitive(file, "isDeleted", cJSON_CreateTrue()); continue; }
        if (strncmp(line, "rename from ", 12) == 0) { cJSON_AddStringToObject(file, "oldPath", line + 12); continue; }
        if (strncmp(line, "rename to ", 10) == 0) { cJSON_ReplaceItemInObjectCaseSensitive(file, "path", cJSON_CreateString(line + 10)); continue; }
        if (strncmp(line, "Binary files ", 13) == 0 || strncmp(line, "GIT binary patch", 16) == 0) {
            cJSON_ReplaceItemInObjectCaseSensitive(file, "status", cJSON_CreateString("binary"));
            continue;
        }
        if (strncmp(line, "--- ", 4) == 0 && !hunk) continue;
        if (strncmp(line, "+++ ", 4) == 0 && !hunk) {
            if (strncmp(line + 4, "b/", 2) == 0) cJSON_ReplaceItemInObjectCaseSensitive(file, "path", cJSON_CreateString(line + 6));
            continue;
        }
        if (strncmp(line, "@@ ", 3) == 0) {
            int os = 0, oc = 1, ns = 0, nc = 1;
            const char *q = line + 3;
            if (*q == '-') {
                os = atoi(q + 1);
                const char *c = strchr(q, ',');
                const char *sp = strchr(q, ' ');
                oc = c && sp && c < sp ? atoi(c + 1) : 1;
                const char *plus = strchr(q, '+');
                if (plus) {
                    ns = atoi(plus + 1);
                    const char *c2 = strchr(plus, ','), *sp2 = strchr(plus, ' ');
                    nc = c2 && sp2 && c2 < sp2 ? atoi(c2 + 1) : 1;
                }
            }
            hunk = new_hunk(os, oc, ns, nc, line);
            cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(file, "hunks"), hunk);
            continue;
        }
        if (!hunk) continue;
        file_bytes += n;
        file_has_diff_bytes = 1;
        if (file_bytes > MAX_FILE_DIFF) {
            cJSON_ReplaceItemInObjectCaseSensitive(file, "status", cJSON_CreateString("too_large"));
            cJSON_DeleteItemFromObjectCaseSensitive(file, "hunks");
            cJSON_AddArrayToObject(file, "hunks");
            hunk = NULL;
            continue;
        }
        if (line[0] == '\\') continue;
        const char *type = line[0] == '+' ? "add" : line[0] == '-' ? "remove" : "context";
        if (line[0] == '+') adds++;
        else if (line[0] == '-') dels++;
        cJSON *l = cJSON_CreateObject();
        cJSON_AddStringToObject(l, "type", type);
        cJSON_AddStringToObject(l, "content", line[0] ? line + 1 : "");
        cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(hunk, "lines"), l);
    }
    (void)file_has_diff_bytes;
    if (file) { cJSON_ReplaceItemInObjectCaseSensitive(file, "additions", cJSON_CreateNumber(adds)); cJSON_ReplaceItemInObjectCaseSensitive(file, "deletions", cJSON_CreateNumber(dels)); }
}

static cJSON *build_diff(const char *cwd, const char *mode, const char *base_ref, int ignore_ws) {
    cJSON *files = cJSON_CreateArray();
    gitres_t r;
    if (mode && strcmp(mode, "base") == 0) {
        char range[600];
        snprintf(range, sizeof range, "%s...HEAD", base_ref && *base_ref ? base_ref : "main");
        const char *a[] = {"diff", "--no-color", "--no-ext-diff", "-U3", ignore_ws ? "-w" : "--no-textconv", range, NOT_HOLA_DIR, NULL};
        run_git(cwd, a, &r);
        if (r.code == 0) parse_unified_diff(r.out, files);
        git_free(&r);
        return files;
    }
    const char *head_ok[] = {"rev-parse", "--verify", "-q", "HEAD", NULL};
    const char *a_head[] = {"diff", "--no-color", "--no-ext-diff", "-U3", ignore_ws ? "-w" : "--no-textconv", "HEAD", NOT_HOLA_DIR, NULL};
    const char *a_none[] = {"diff", "--no-color", "--no-ext-diff", "-U3", ignore_ws ? "-w" : "--no-textconv", NOT_HOLA_DIR, NULL};
    run_git(cwd, git_ok(cwd, head_ok) ? a_head : a_none, &r);
    if (r.code == 0) parse_unified_diff(r.out, files);
    git_free(&r);
    const char *ls[] = {"ls-files", "--others", "--exclude-standard", "-z", NOT_HOLA_DIR, NULL};
    run_git(cwd, ls, &r);
    if (r.code == 0) {
        for (const char *f = r.out; f && *f && cJSON_GetArraySize(files) < MAX_DIFF_FILES; f += strlen(f) + 1) {
            gitres_t d;
            const char *a[] = {"diff", "--no-index", "--no-color", "--no-ext-diff", "-U3", "--", "/dev/null", f, NULL};
            run_git(cwd, a, &d);
            if (d.out) {
                cJSON *one = cJSON_CreateArray();
                parse_unified_diff(d.out, one);
                cJSON *file = cJSON_GetArrayItem(one, 0);
                if (file) {
                    cJSON_ReplaceItemInObjectCaseSensitive(file, "path", cJSON_CreateString(f));
                    cJSON_ReplaceItemInObjectCaseSensitive(file, "isNew", cJSON_CreateTrue());
                    cJSON_AddItemToArray(files, cJSON_DetachItemViaPointer(one, file));
                }
                cJSON_Delete(one);
            }
            git_free(&d);
        }
    }
    git_free(&r);
    return files;
}

static cJSON *diff_payload(const char *cwd, const cJSON *compare) {
    const char *mode = str_member(compare, "mode");
    const cJSON *iw = cJSON_IsObject(compare) ? cJSON_GetObjectItemCaseSensitive((cJSON *)compare, "ignoreWhitespace") : NULL;
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd);
    cJSON_AddItemToObject(f, "files", build_diff(cwd, mode, str_member(compare, "baseRef"), cJSON_IsTrue(iw)));
    cJSON_AddNullToObject(f, "error");
    return f;
}

static void diff_error(hola_host_session_t *s, const char *type, const char *rid, const char *cwd) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    cJSON_AddArrayToObject(f, "files");
    cJSON_AddItemToObject(f, "error", checkout_error("NOT_ALLOWED", "This directory is not a project of this host"));
    hola_host_session_reply(s, type, rid, f);
}

static void h_diff_get(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    if (!cwd) return diff_error(s, "checkout.diff.get.response", rid, str_member(msg, "cwd"));
    cJSON *f = diff_payload(cwd, cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "compare"));
    hola_host_session_reply(s, "checkout.diff.get.response", rid, f);
}

typedef struct diff_sub {
    struct diff_sub *next;
    hola_host_client_t *client;
    char cwd[PATH_MAX], sub_id[37];
    cJSON *compare;
    unsigned long long fingerprint;
} diff_sub_t;

typedef struct file_sub {
    struct file_sub *next;
    hola_host_client_t *client;
    char cwd[PATH_MAX], rel[PATH_MAX], sub_id[37];
    char stamp[128];
} file_sub_t;

typedef struct {
    hola_host_agents_t *agents;
    pthread_mutex_t mu;
    diff_sub_t *subs;
    file_sub_t *files;
    pthread_t thread;
    int running;
    _Atomic int stop;
    int clones;
} poller_t;

static unsigned long long fnv(const char *s, size_t n, unsigned long long h) {
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return h;
}

static unsigned long long tree_fingerprint(const char *cwd) {
    gitres_t r;
    unsigned long long h = 14695981039346656037ULL;
    const char *a[] = {"status", "--porcelain=v1", "-z", NOT_HOLA_DIR, NULL};
    run_git(cwd, a, &r);
    if (r.out) h = fnv(r.out, r.out_len, h);
    git_free(&r);
    const char *b[] = {"diff", "--shortstat", "HEAD", NOT_HOLA_DIR, NULL};
    run_git(cwd, b, &r);
    if (r.out) h = fnv(r.out, r.out_len, h);
    git_free(&r);
    const char *c[] = {"rev-parse", "-q", "--verify", "HEAD", NULL};
    run_git(cwd, c, &r);
    if (r.out) h = fnv(r.out, r.out_len, h);
    git_free(&r);
    return h;
}

static void file_stamp(const cJSON *v, char out[128]) {
    const cJSON *st = cJSON_GetObjectItemCaseSensitive((cJSON *)v, "status"), *rv = cJSON_GetObjectItemCaseSensitive((cJSON *)v, "revision");
    snprintf(out, 128, "%s:%s", cJSON_IsString(st) ? st->valuestring : "", cJSON_IsString(rv) ? rv->valuestring : "");
}

static void poll_files(poller_t *p) {
    for (file_sub_t **pp = &p->files; *pp && !p->stop;) {
        file_sub_t *w = *pp;
        cJSON *v = hola_host_file_version(w->cwd, w->rel);
        char stamp[128];
        file_stamp(v, stamp);
        if (strcmp(stamp, w->stamp) != 0) {
            snprintf(w->stamp, sizeof w->stamp, "%s", stamp);
            cJSON *payload = cJSON_CreateObject();
            cJSON_AddStringToObject(payload, "subscriptionId", w->sub_id);
            cJSON_AddItemToObject(payload, "version", v);
            if (hola_host_agents_push(p->agents, w->client, "fs.file.update", payload) != 0) {
                *pp = w->next;
                free(w);
                continue;
            }
        } else {
            cJSON_Delete(v);
        }
        pp = &w->next;
    }
}

static void *poll_main(void *arg) {
    poller_t *p = arg;
    while (!p->stop) {
        struct timespec ts = {1, 500 * 1000000L};
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&p->mu);
        poll_files(p);
        for (diff_sub_t **pp = &p->subs; *pp && !p->stop;) {
            diff_sub_t *sub = *pp;
            unsigned long long fp = tree_fingerprint(sub->cwd);
            if (fp != sub->fingerprint) {
                sub->fingerprint = fp;
                cJSON *payload = diff_payload(sub->cwd, sub->compare);
                cJSON_AddStringToObject(payload, "subscriptionId", sub->sub_id);
                if (hola_host_agents_push(p->agents, sub->client, "checkout_diff_update", payload) != 0) {
                    *pp = sub->next;
                    cJSON_Delete(sub->compare);
                    free(sub);
                    continue;
                }
            }
            pp = &sub->next;
        }
        pthread_mutex_unlock(&p->mu);
    }
    return NULL;
}

static void poller_destroy(void *ext) {
    poller_t *p = ext;
    if (!p) return;
    p->stop = 1;
    for (;;) {
        pthread_mutex_lock(&p->mu);
        int left = p->clones;
        pthread_mutex_unlock(&p->mu);
        if (!left) break;
        struct timespec ts = {0, 100 * 1000000L};
        nanosleep(&ts, NULL);
    }
    if (p->running) pthread_join(p->thread, NULL);
    while (p->subs) { diff_sub_t *d = p->subs; p->subs = d->next; cJSON_Delete(d->compare); free(d); }
    while (p->files) { file_sub_t *w = p->files; p->files = w->next; free(w); }
    pthread_mutex_destroy(&p->mu);
    free(p);
}

static poller_t *get_poller(hola_host_agents_t *a) {
    poller_t *p = hola_host_agents_ext(a);
    if (p) return p;
    p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->agents = a;
    pthread_mutex_init(&p->mu, NULL);
    if (pthread_create(&p->thread, NULL, poll_main, p) == 0) p->running = 1;
    hola_host_agents_set_ext(a, p, poller_destroy);
    return p;
}

static void h_diff_subscribe(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    hola_host_agents_t *a = hola_host_session_agents(s);
    if (!cwd) return diff_error(s, "subscribe_checkout_diff_response", rid, str_member(msg, "cwd"));
    char sub_id[37];
    hola_host_uuid(sub_id);
    const cJSON *compare = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "compare");
    cJSON *f = diff_payload(cwd, compare);
    cJSON_AddStringToObject(f, "subscriptionId", sub_id);
    hola_host_session_reply(s, "subscribe_checkout_diff_response", rid, f);
    poller_t *p = a ? get_poller(a) : NULL;
    if (!p || !hola_host_session_client(s)) return;
    diff_sub_t *d = calloc(1, sizeof *d);
    if (!d) return;
    d->client = hola_host_session_client(s);
    snprintf(d->cwd, sizeof d->cwd, "%s", cwd);
    snprintf(d->sub_id, sizeof d->sub_id, "%s", sub_id);
    d->compare = compare ? cJSON_Duplicate((cJSON *)compare, 1) : cJSON_CreateObject();
    d->fingerprint = tree_fingerprint(cwd);
    pthread_mutex_lock(&p->mu);
    d->next = p->subs;
    p->subs = d;
    pthread_mutex_unlock(&p->mu);
}

int hola_host_poller_watch_file(hola_host_session_t *s, const char *cwd, const char *rel, const char *sub_id, const cJSON *initial) {
    hola_host_agents_t *a = hola_host_session_agents(s);
    poller_t *p = a ? get_poller(a) : NULL;
    if (!p || !hola_host_session_client(s)) return -1;
    file_sub_t *w = calloc(1, sizeof *w);
    if (!w) return -1;
    w->client = hola_host_session_client(s);
    snprintf(w->cwd, sizeof w->cwd, "%s", cwd);
    snprintf(w->rel, sizeof w->rel, "%s", rel);
    snprintf(w->sub_id, sizeof w->sub_id, "%s", sub_id);
    file_stamp(initial, w->stamp);
    pthread_mutex_lock(&p->mu);
    w->next = p->files;
    p->files = w;
    pthread_mutex_unlock(&p->mu);
    return 0;
}

void hola_host_poller_unwatch_file(hola_host_session_t *s, const char *sub_id) {
    hola_host_agents_t *a = hola_host_session_agents(s);
    poller_t *p = a ? hola_host_agents_ext(a) : NULL;
    if (!p || !sub_id) return;
    pthread_mutex_lock(&p->mu);
    for (file_sub_t **pp = &p->files; *pp; pp = &(*pp)->next)
        if (strcmp((*pp)->sub_id, sub_id) == 0 && (*pp)->client == hola_host_session_client(s)) { file_sub_t *w = *pp; *pp = w->next; free(w); break; }
    pthread_mutex_unlock(&p->mu);
}

static void drop_diff_subscription(hola_host_session_t *s, const char *sub_id) {
    hola_host_agents_t *a = hola_host_session_agents(s);
    poller_t *p = a ? hola_host_agents_ext(a) : NULL;
    if (!p || !sub_id) return;
    pthread_mutex_lock(&p->mu);
    for (diff_sub_t **pp = &p->subs; *pp; pp = &(*pp)->next)
        if (strcmp((*pp)->sub_id, sub_id) == 0) { diff_sub_t *d = *pp; *pp = d->next; cJSON_Delete(d->compare); free(d); break; }
    pthread_mutex_unlock(&p->mu);
}

static void h_diff_unsubscribe(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    drop_diff_subscription(s, str_member(msg, "subscriptionId"));
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "subscriptionId", str_member(msg, "subscriptionId") ? str_member(msg, "subscriptionId") : "");
    hola_host_session_reply(s, "unsubscribe_checkout_diff_response", rid, f);
}

void hola_host_git_drop_subscription(hola_host_session_t *s, const char *subscription_id) { drop_diff_subscription(s, subscription_id); }

static void h_commits_list(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    cJSON *f = cJSON_CreateObject(), *arr = cJSON_CreateArray();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    char *base = cwd ? detect_base(cwd) : NULL;
    const char *br_args[] = {"symbolic-ref", "--short", "-q", "HEAD", NULL};
    char *branch = cwd ? git_line(cwd, br_args) : NULL;
    if (branch) trim_end(branch);
    int on_base_branch = branch && base && strcmp(branch, base) == 0;
    if (base && !on_base_branch) cJSON_AddStringToObject(f, "baseRef", base); else cJSON_AddNullToObject(f, "baseRef");

    if (cwd) {
        const char *up_args[] = {"rev-parse", "--symbolic-full-name", "-q", "@{upstream}", NULL};
        char *up = git_line(cwd, up_args);
        gitres_t unpushed = {0};
        if (up) { const char *u[] = {"rev-list", "@{upstream}..HEAD", NULL}; run_git(cwd, u, &unpushed); }
        gitres_t r;
        const char *log[] = {"log", "-n", "30", "--format=%H%x1f%h%x1f%s%x1f%an%x1f%aI", NULL};
        run_git(cwd, log, &r);
        if (r.code == 0) {
            for (char *line = strtok(r.out, "\n"); line; line = strtok(NULL, "\n")) {
                char *fld[5] = {0};
                int n = 0;
                for (char *q = line; n < 5; ) { fld[n++] = q; char *us = strchr(q, '\x1f'); if (!us) break; *us = '\0'; q = us + 1; }
                if (n < 5) continue;
                cJSON *c = cJSON_CreateObject(), *files = cJSON_CreateArray();
                cJSON_AddStringToObject(c, "sha", fld[0]);
                cJSON_AddStringToObject(c, "shortSha", fld[1]);
                cJSON_AddStringToObject(c, "subject", fld[2]);
                cJSON_AddStringToObject(c, "authorName", fld[3]);
                cJSON_AddStringToObject(c, "authorDate", fld[4]);
                int on_remote = up && !(unpushed.out && strstr(unpushed.out, fld[0]));
                cJSON_AddBoolToObject(c, "isOnRemote", on_remote);
                int on_base = 1;
                if (base) { char anc[100]; snprintf(anc, sizeof anc, "%s", fld[0]); const char *m[] = {"merge-base", "--is-ancestor", anc, base, NULL}; on_base = git_ok(cwd, m); }
                cJSON_AddBoolToObject(c, "isOnBase", on_base);

                gitres_t ns, nu;
                const char *a1[] = {"diff-tree", "--root", "--no-commit-id", "--name-status", "-r", "-M", fld[0], NULL};
                const char *a2[] = {"diff-tree", "--root", "--no-commit-id", "--numstat", "-r", "-M", fld[0], NULL};
                run_git(cwd, a1, &ns);
                run_git(cwd, a2, &nu);
                if (ns.code == 0 && nu.code == 0) {
                    char *sv1 = NULL, *sv2 = NULL;
                    char *l1 = strtok_r(ns.out, "\n", &sv1);
                    char *l2 = strtok_r(nu.out, "\n", &sv2);
                    while (l1 && l2) {
                        char st = l1[0];
                        char *tab = strrchr(l1, '\t');
                        int adds = 0, dels = 0;
                        char *t2 = strrchr(l2, '\t');
                        if (sscanf(l2, "%d\t%d", &adds, &dels) < 2) { adds = 0; dels = 0; }
                        if (tab && t2) {
                            cJSON *fi = cJSON_CreateObject();
                            cJSON_AddStringToObject(fi, "path", tab + 1);
                            cJSON_AddNumberToObject(fi, "additions", adds);
                            cJSON_AddNumberToObject(fi, "deletions", dels);
                            cJSON_AddStringToObject(fi, "status", st == 'A' ? "added" : st == 'D' ? "deleted" : st == 'R' ? "renamed" : "modified");
                            cJSON_AddItemToArray(files, fi);
                        }
                        l1 = strtok_r(NULL, "\n", &sv1);
                        l2 = strtok_r(NULL, "\n", &sv2);
                    }
                }
                git_free(&ns);
                git_free(&nu);
                cJSON_AddItemToObject(c, "files", files);
                cJSON_AddItemToArray(arr, c);
            }
        }
        git_free(&r);
        git_free(&unpushed);
        free(up);
    }
    cJSON_AddItemToObject(f, "commits", arr);
    if (cwd) cJSON_AddNullToObject(f, "error"); else cJSON_AddItemToObject(f, "error", checkout_error("NOT_ALLOWED", "This directory is not a project of this host"));
    free(base);
    free(branch);
    hola_host_session_reply(s, "checkout.commits.list.response", rid, f);
}

static void h_commit_file_diff(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *sha = str_member(msg, "sha"), *path = str_member(msg, "path");
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    cJSON_AddStringToObject(f, "sha", sha ? sha : "");
    cJSON_AddStringToObject(f, "path", path ? path : "");
    cJSON *file = NULL;
    int sha_ok = sha && strspn(sha, "0123456789abcdefABCDEF") == strlen(sha) && strlen(sha) >= 4 && strlen(sha) <= 64;
    if (cwd && sha_ok && path && *path && path[0] != '-') {
        gitres_t r;
        const char *a[] = {"show", "--no-color", "--no-ext-diff", "-U3", "--format=", sha, "--", path, NULL};
        run_git(cwd, a, &r);
        if (r.code == 0 && r.out) {
            cJSON *files = cJSON_CreateArray();
            parse_unified_diff(r.out, files);
            if (cJSON_GetArraySize(files) > 0) file = cJSON_DetachItemFromArray(files, 0);
            cJSON_Delete(files);
        }
        git_free(&r);
    }
    cJSON_AddItemToObject(f, "file", file ? file : cJSON_CreateNull());
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "checkout.commits.file_diff.response", rid, f);
}

static void h_commit(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    if (!cwd) return fail_reply(s, "checkout_commit_response", rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    const char *message = str_member(msg, "message");
    const cJSON *all = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "addAll");
    gitres_t r;
    if (cJSON_IsTrue(all)) { const char *a[] = {"add", "-A", NOT_HOLA_DIR, NULL}; run_git(cwd, a, &r); git_free(&r); }
    const char *c[] = {"commit", "-m", message && *message ? message : "Update files", NULL};
    run_git(cwd, c, &r);
    int ok = r.code == 0;
    reply_action(s, "checkout_commit_response", rid, cwd, ok, error_code_for(r.err), ok ? "" : first_line(trim_end(*r.err ? r.err : r.out)), NULL);
    git_free(&r);
}

static void h_push(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    if (!cwd) return fail_reply(s, "checkout_push_response", rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    const char *rm[] = {"remote", NULL};
    char *remotes = git_line(cwd, rm);
    if (!remotes) { reply_action(s, "checkout_push_response", rid, cwd, 0, "UNKNOWN", "Remote 'origin' is not configured.", NULL); return; }
    free(remotes);
    gitres_t r;
    const char *p1[] = {"push", NULL};
    run_git(cwd, p1, &r);
    if (r.code != 0 && r.err && strstr(r.err, "no upstream")) {
        git_free(&r);
        const char *br[] = {"symbolic-ref", "--short", "-q", "HEAD", NULL};
        char *branch = git_line(cwd, br);
        if (branch) trim_end(branch);
        const char *p2[] = {"push", "-u", "origin", branch ? branch : "HEAD", NULL};
        run_git(cwd, p2, &r);
        free(branch);
    }
    int ok = r.code == 0;
    reply_action(s, "checkout_push_response", rid, cwd, ok, error_code_for(r.err), ok ? "" : first_line(trim_end(r.err)), NULL);
    git_free(&r);
}

static void h_pull(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    if (!cwd) return fail_reply(s, "checkout_pull_response", rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    gitres_t r;
    const char *a[] = {"pull", "--ff-only", NULL};
    run_git(cwd, a, &r);
    int ok = r.code == 0;
    reply_action(s, "checkout_pull_response", rid, cwd, ok, error_code_for(r.err), ok ? "" : first_line(trim_end(r.err)), NULL);
    git_free(&r);
}

static void do_merge(hola_host_session_t *s, const cJSON *msg, const char *rid, const char *type, int squash_allowed) {
    const char *cwd = known_cwd(s, msg);
    if (!cwd) return fail_reply(s, type, rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    char *base = str_member(msg, "baseRef") ? strdup(str_member(msg, "baseRef")) : detect_base(cwd);
    const cJSON *clean = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "requireCleanTarget");
    if (!base) { reply_action(s, type, rid, cwd, 0, "UNKNOWN", "No base branch to merge", NULL); return; }
    if (cJSON_IsTrue(clean)) {
        const char *st[] = {"status", "--porcelain", NULL};
        char *dirty = git_line(cwd, st);
        if (dirty) { free(dirty); free(base); reply_action(s, type, rid, cwd, 0, "NOT_ALLOWED", "Commit or stash your changes first", NULL); return; }
    }
    const char *strategy = str_member(msg, "strategy");
    gitres_t r;
    int squash = squash_allowed && strategy && strcmp(strategy, "squash") == 0;
    const char *a1[] = {"merge", "--squash", base, NULL};
    const char *a2[] = {"merge", "--no-edit", base, NULL};
    run_git(cwd, squash ? a1 : a2, &r);
    int ok = r.code == 0;
    if (!ok) { gitres_t ab; const char *abort_args[] = {"merge", "--abort", NULL}; run_git(cwd, abort_args, &ab); git_free(&ab); }
    const char *code = error_code_for(r.out && strstr(r.out, "CONFLICT") ? r.out : r.err);
    reply_action(s, type, rid, cwd, ok, code, ok ? "" : first_line(trim_end(*r.err ? r.err : r.out)), NULL);
    git_free(&r);
    free(base);
}

static void h_merge(hola_host_session_t *s, const cJSON *msg, const char *rid) { do_merge(s, msg, rid, "checkout_merge_response", 1); }
static void h_merge_from_base(hola_host_session_t *s, const cJSON *msg, const char *rid) { do_merge(s, msg, rid, "checkout_merge_from_base_response", 0); }

static int safe_ref(const char *b) {
    if (!b || !*b || b[0] == '-' || strlen(b) > 200 || strstr(b, "..") || strstr(b, "@{")) return 0;
    for (const char *c = b; *c; c++)
        if (!(isalnum((unsigned char)*c) || strchr("._/-+", *c))) return 0;
    return 1;
}

static void h_switch_branch(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *branch = str_member(msg, "branch");
    if (!cwd || !safe_ref(branch)) {
        cJSON *x = cJSON_CreateObject();
        cJSON_AddStringToObject(x, "branch", branch ? branch : "");
        reply_action(s, "checkout_switch_branch_response", rid, cwd ? cwd : str_member(msg, "cwd"), 0, "NOT_ALLOWED", "Invalid branch", x);
        return;
    }
    char local[300], remote[300];
    snprintf(local, sizeof local, "refs/heads/%s", branch);
    snprintf(remote, sizeof remote, "refs/remotes/origin/%s", branch);
    const char *vl[] = {"show-ref", "--verify", "--quiet", local, NULL};
    const char *vr[] = {"show-ref", "--verify", "--quiet", remote, NULL};
    int is_local = git_ok(cwd, vl), is_remote = !is_local && git_ok(cwd, vr);
    gitres_t r;
    char rname[320];
    snprintf(rname, sizeof rname, "origin/%s", branch);
    const char *a_local[] = {"checkout", branch, NULL};
    const char *a_remote[] = {"checkout", "--track", rname, NULL};
    if (!is_local && !is_remote) {
        cJSON *x = cJSON_CreateObject();
        cJSON_AddStringToObject(x, "branch", branch);
        reply_action(s, "checkout_switch_branch_response", rid, cwd, 0, "UNKNOWN", "Branch not found", x);
        return;
    }
    run_git(cwd, is_local ? a_local : a_remote, &r);
    int ok = r.code == 0;
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "branch", branch);
    if (ok) cJSON_AddStringToObject(x, "source", is_local ? "local" : "remote");
    reply_action(s, "checkout_switch_branch_response", rid, cwd, ok, error_code_for(r.err), ok ? "" : first_line(trim_end(r.err)), x);
    git_free(&r);
}

static void h_rename_branch(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *branch = str_member(msg, "branch");
    int ok = 0;
    char errtext[300] = "Invalid branch name";
    if (cwd && safe_ref(branch)) {
        gitres_t r;
        const char *a[] = {"branch", "-m", branch, NULL};
        run_git(cwd, a, &r);
        ok = r.code == 0;
        if (!ok) snprintf(errtext, sizeof errtext, "%s", first_line(trim_end(r.err)));
        git_free(&r);
    }
    cJSON *x = cJSON_CreateObject();
    if (ok) cJSON_AddStringToObject(x, "currentBranch", branch); else cJSON_AddNullToObject(x, "currentBranch");
    cJSON *f = cJSON_CreateObject();
    cJSON_AddBoolToObject(f, "success", ok);
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    cJSON_AddItemToObject(f, "currentBranch", cJSON_DetachItemFromObjectCaseSensitive(x, "currentBranch"));
    cJSON_Delete(x);
    if (ok) cJSON_AddNullToObject(f, "error"); else cJSON_AddItemToObject(f, "error", checkout_error("UNKNOWN", errtext));
    hola_host_session_reply(s, "checkout.rename_branch.response", rid, f);
}

static void h_discard(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    const cJSON *paths = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "paths"), *pth;
    if (!cwd) return fail_reply(s, "checkout.discard_changes.response", rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    int ok = 1;
    char err[300] = "";
    cJSON_ArrayForEach(pth, paths) {
        const char *rel = cJSON_IsString(pth) ? pth->valuestring : NULL;
        if (!rel || !*rel || rel[0] == '/' || rel[0] == '-' || strstr(rel, "..")) { ok = 0; snprintf(err, sizeof err, "Invalid path"); break; }
        const char *tracked[] = {"ls-files", "--error-unmatch", "--", rel, NULL};
        gitres_t r;
        if (git_ok(cwd, tracked)) { const char *a[] = {"checkout", "HEAD", "--", rel, NULL}; run_git(cwd, a, &r); }
        else { const char *a[] = {"clean", "-f", "-d", "--", rel, NULL}; run_git(cwd, a, &r); }
        if (r.code != 0) { ok = 0; snprintf(err, sizeof err, "%s", first_line(trim_end(r.err))); }
        git_free(&r);
        if (!ok) break;
    }
    reply_action(s, "checkout.discard_changes.response", rid, cwd, ok, "UNKNOWN", err, NULL);
}

static void h_refresh(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    reply_action(s, "checkout.refresh.response", rid, cwd ? cwd : str_member(msg, "cwd"), cwd != NULL, "NOT_ALLOWED", "This directory is not a project of this host", NULL);
}

static void h_stash_list(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    const cJSON *po = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "paseoOnly");
    int only = !cJSON_IsFalse(po);
    cJSON *f = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(f, "entries");
    cJSON_AddStringToObject(f, "cwd", cwd ? cwd : "");
    if (cwd) {
        gitres_t r;
        const char *a[] = {"stash", "list", "--format=%gd%x1f%s", NULL};
        run_git(cwd, a, &r);
        if (r.code == 0) {
            for (char *line = strtok(r.out, "\n"); line; line = strtok(NULL, "\n")) {
                char *us = strchr(line, '\x1f');
                if (!us) continue;
                *us = '\0';
                const char *subject = us + 1;
                int idx = 0;
                if (sscanf(line, "stash@{%d}", &idx) != 1) continue;
                int mine = strstr(subject, "hola:") != NULL;
                if (only && !mine) continue;
                cJSON *e = cJSON_CreateObject();
                cJSON_AddNumberToObject(e, "index", idx);
                cJSON_AddStringToObject(e, "message", subject);
                const char *on = strstr(subject, "On ");
                char br[200] = "";
                if (on && sscanf(on + 3, "%199[^:]", br) == 1) cJSON_AddStringToObject(e, "branch", br); else cJSON_AddNullToObject(e, "branch");
                cJSON_AddBoolToObject(e, "isPaseo", mine);
                cJSON_AddItemToArray(arr, e);
            }
        }
        git_free(&r);
    }
    if (cwd) cJSON_AddNullToObject(f, "error"); else cJSON_AddItemToObject(f, "error", checkout_error("NOT_ALLOWED", "This directory is not a project of this host"));
    hola_host_session_reply(s, "stash_list_response", rid, f);
}

static void h_stash_save(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *branch = str_member(msg, "branch");
    if (!cwd) return fail_reply(s, "stash_save_response", rid, str_member(msg, "cwd"), "This directory is not a project of this host");
    char label[300];
    snprintf(label, sizeof label, "hola: %s", branch && safe_ref(branch) ? branch : "changes");
    gitres_t r;
    const char *a[] = {"stash", "push", "-u", "-m", label, NULL};
    run_git(cwd, a, &r);
    int ok = r.code == 0;
    reply_action(s, "stash_save_response", rid, cwd, ok, "UNKNOWN", ok ? "" : first_line(trim_end(*r.err ? r.err : r.out)), NULL);
    git_free(&r);
}

static void h_stash_pop(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg);
    const cJSON *idx = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "stashIndex");
    if (!cwd || !cJSON_IsNumber(idx)) return fail_reply(s, "stash_pop_response", rid, str_member(msg, "cwd"), "Invalid stash");
    char ref[40];
    snprintf(ref, sizeof ref, "stash@{%d}", (int)idx->valuedouble);
    gitres_t r;
    const char *a[] = {"stash", "pop", ref, NULL};
    run_git(cwd, a, &r);
    int ok = r.code == 0;
    reply_action(s, "stash_pop_response", rid, cwd, ok, error_code_for(r.err), ok ? "" : first_line(trim_end(*r.err ? r.err : r.out)), NULL);
    git_free(&r);
}

typedef struct { char name[256]; long date; int local, remote; } branch_t;

static int branch_cmp(const void *a, const void *b) { return ((const branch_t *)b)->date > ((const branch_t *)a)->date ? 1 : ((const branch_t *)b)->date < ((const branch_t *)a)->date ? -1 : 0; }

static void h_branch_suggestions(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *query = str_member(msg, "query");
    const cJSON *lim = cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "limit");
    int limit = cJSON_IsNumber(lim) && lim->valuedouble >= 1 ? (int)lim->valuedouble : 50;
    cJSON *f = cJSON_CreateObject(), *names = cJSON_AddArrayToObject(f, "branches"), *details = cJSON_AddArrayToObject(f, "branchDetails");
    if (cwd) {
        gitres_t r;
        const char *a[] = {"for-each-ref", "--format=%(refname)%1f%(committerdate:unix)", "refs/heads", "refs/remotes", NULL};
        run_git(cwd, a, &r);
        branch_t *list = calloc(512, sizeof *list);
        int n = 0;
        if (r.code == 0 && list) {
            for (char *line = strtok(r.out, "\n"); line && n < 512; line = strtok(NULL, "\n")) {
                char *us = strchr(line, '\x1f');
                if (!us) continue;
                *us = '\0';
                long date = atol(us + 1);
                int is_local = strncmp(line, "refs/heads/", 11) == 0;
                const char *nm = is_local ? line + 11 : strncmp(line, "refs/remotes/", 13) == 0 ? line + 13 : NULL;
                if (!nm) continue;
                if (!is_local) { const char *slash = strchr(nm, '/'); nm = slash ? slash + 1 : nm; if (strcmp(nm, "HEAD") == 0) continue; }
                if (query && *query && !strcasestr(nm, query)) continue;
                int found = -1;
                for (int i = 0; i < n; i++) if (strcmp(list[i].name, nm) == 0) { found = i; break; }
                if (found < 0) { found = n++; snprintf(list[found].name, sizeof list[found].name, "%s", nm); }
                list[found].local |= is_local;
                list[found].remote |= !is_local;
                if (date > list[found].date) list[found].date = date;
            }
            qsort(list, (size_t)n, sizeof *list, branch_cmp);
            for (int i = 0; i < n && i < limit; i++) {
                cJSON_AddItemToArray(names, cJSON_CreateString(list[i].name));
                cJSON *d = cJSON_CreateObject();
                cJSON_AddStringToObject(d, "name", list[i].name);
                cJSON_AddNumberToObject(d, "committerDate", (double)list[i].date);
                cJSON_AddBoolToObject(d, "hasLocal", list[i].local);
                cJSON_AddBoolToObject(d, "hasRemote", list[i].remote);
                cJSON_AddItemToArray(details, d);
            }
        }
        free(list);
        git_free(&r);
    }
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "branch_suggestions_response", rid, f);
}

static void h_validate_branch(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *cwd = known_cwd(s, msg), *b = str_member(msg, "branchName");
    cJSON *f = cJSON_CreateObject();
    int exists = 0, is_remote = 0;
    char resolved[320] = "";
    if (cwd && safe_ref(b)) {
        char local[300], remote[300];
        snprintf(local, sizeof local, "refs/heads/%s", b);
        snprintf(remote, sizeof remote, "refs/remotes/origin/%s", b);
        const char *vl[] = {"show-ref", "--verify", "--quiet", local, NULL};
        const char *vr[] = {"show-ref", "--verify", "--quiet", remote, NULL};
        if (git_ok(cwd, vl)) { exists = 1; snprintf(resolved, sizeof resolved, "%s", b); }
        else if (git_ok(cwd, vr)) { exists = 1; is_remote = 1; snprintf(resolved, sizeof resolved, "origin/%s", b); }
    }
    cJSON_AddBoolToObject(f, "exists", exists);
    if (exists) cJSON_AddStringToObject(f, "resolvedRef", resolved); else cJSON_AddNullToObject(f, "resolvedRef");
    cJSON_AddBoolToObject(f, "isRemote", is_remote);
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "validate_branch_response", rid, f);
}

static int parse_repo(const char *spec, int ssh, char *url, size_t urlcap, char *name, size_t namecap) {
    char owner[100] = "", repo[100] = "";
    const char *p = spec;
    size_t n;

    if (!spec) return 0;
    if (strncmp(p, "https://github.com/", 19) == 0) p += 19;
    else if (strncmp(p, "git@github.com:", 15) == 0) p += 15;
    else if (strstr(p, "://") || strchr(p, '@') || strchr(p, ':')) return 0;
    const char *slash = strchr(p, '/');
    if (!slash || slash == p || strchr(slash + 1, '/')) return 0;
    n = (size_t)(slash - p);
    if (n >= sizeof owner) return 0;
    memcpy(owner, p, n);
    snprintf(repo, sizeof repo, "%s", slash + 1);
    n = strlen(repo);
    if (n > 4 && strcmp(repo + n - 4, ".git") == 0) repo[n - 4] = '\0';
    for (const char *q = owner; *q; q++) if (!(isalnum((unsigned char)*q) || *q == '-' || *q == '_' || *q == '.')) return 0;
    for (const char *q = repo; *q; q++) if (!(isalnum((unsigned char)*q) || *q == '-' || *q == '_' || *q == '.')) return 0;
    if (!*owner || !*repo || owner[0] == '.' || repo[0] == '.' || owner[0] == '-' || repo[0] == '-') return 0;
    if (ssh) snprintf(url, urlcap, "git@github.com:%s/%s.git", owner, repo);
    else snprintf(url, urlcap, "https://github.com/%s/%s.git", owner, repo);
    snprintf(name, namecap, "%s", repo);
    return 1;
}

typedef struct {
    hola_host_agents_t *agents;
    hola_host_client_t *client;
    poller_t *poller;
    hola_host_store_t *store;
    char request_id[80], repo[200], url[300], name[100], target[PATH_MAX];
} clone_job_t;

static void *clone_main(void *arg) {
    clone_job_t *j = arg;
    char dest[PATH_MAX + 128] = "", error[300] = "";
    cJSON *project = NULL;
    gitres_t r;

    snprintf(dest, sizeof dest, "%s/%s", j->target, j->name);
    const char *args[] = {"clone", "--quiet", "--", j->url, j->name, NULL};
    run_git_for(j->target, args, &r, GIT_CLONE_TIMEOUT_MS);
    if (r.code == 0) {
        cJSON *ws = hola_host_store_open_project(j->store, dest, NULL);
        cJSON_Delete(ws);
        project = hola_host_store_project_entry(j->store, dest);
        hola_host_agents_persist(j->agents);
        if (!project) snprintf(error, sizeof error, "The repository was cloned but could not be opened");
    } else {
        snprintf(error, sizeof error, "%s", r.err && *trim_end(r.err) ? first_line(r.err) : "git clone failed");
    }
    git_free(&r);
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "requestId", j->request_id);
    cJSON_AddStringToObject(f, "repo", j->repo);
    if (project) cJSON_AddStringToObject(f, "checkoutPath", dest); else cJSON_AddNullToObject(f, "checkoutPath");
    cJSON_AddItemToObject(f, "project", project ? project : cJSON_CreateNull());
    if (error[0]) cJSON_AddStringToObject(f, "error", error); else cJSON_AddNullToObject(f, "error");
    hola_host_agents_push(j->agents, j->client, "project.github.clone.response", f);
    pthread_mutex_lock(&j->poller->mu);
    j->poller->clones--;
    pthread_mutex_unlock(&j->poller->mu);
    free(j);
    return NULL;
}

static void clone_reply(hola_host_session_t *s, const char *rid, const char *repo, const char *error) {
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "repo", repo ? repo : "");
    cJSON_AddNullToObject(f, "checkoutPath");
    cJSON_AddNullToObject(f, "project");
    cJSON_AddStringToObject(f, "error", error);
    hola_host_session_reply(s, "project.github.clone.response", rid, f);
}

static void h_clone(hola_host_session_t *s, const cJSON *msg, const char *rid) {
    const char *repo = str_member(msg, "repo"), *target = str_member(msg, "targetDirectory"), *proto = str_member(msg, "cloneProtocol");
    hola_host_agents_t *a = hola_host_session_agents(s);
    poller_t *p = a ? get_poller(a) : NULL;
    char url[300], name[100], dest[PATH_MAX + 128];
    struct stat sb;

    if (!p || !rid || !hola_host_session_client(s)) return clone_reply(s, rid, repo, "Cloning is not available");
    if (!parse_repo(repo, proto && strcmp(proto, "ssh") == 0, url, sizeof url, name, sizeof name))
        return clone_reply(s, rid, repo, "Enter a GitHub repository as owner/repo or a github.com URL");
    if (!target || stat(target, &sb) != 0 || !S_ISDIR(sb.st_mode)) return clone_reply(s, rid, repo, "The target directory does not exist");
    if (!hola_host_session_path_allowed(s, target)) return clone_reply(s, rid, repo, HOLA_HOST_OUTSIDE_SHARED_MSG);
    snprintf(dest, sizeof dest, "%s/%s", target, name);
    if (lstat(dest, &sb) == 0) return clone_reply(s, rid, repo, "A file or directory with that name already exists there");
    clone_job_t *j = calloc(1, sizeof *j);
    if (!j) return clone_reply(s, rid, repo, "Out of memory");
    j->agents = a;
    j->client = hola_host_session_client(s);
    j->poller = p;
    j->store = hola_host_session_store(s);
    snprintf(j->request_id, sizeof j->request_id, "%s", rid);
    snprintf(j->repo, sizeof j->repo, "%s", repo);
    snprintf(j->url, sizeof j->url, "%s", url);
    snprintf(j->name, sizeof j->name, "%s", name);
    snprintf(j->target, sizeof j->target, "%s", target);
    pthread_t th;
    pthread_mutex_lock(&p->mu);
    p->clones++;
    pthread_mutex_unlock(&p->mu);
    if (pthread_create(&th, NULL, clone_main, j) != 0) {
        pthread_mutex_lock(&p->mu);
        p->clones--;
        pthread_mutex_unlock(&p->mu);
        free(j);
        return clone_reply(s, rid, repo, "Could not start the clone");
    }
    pthread_detach(th);
}

const hola_host_handler_t HOLA_HOST_GIT_HANDLERS[] = {
    {"checkout_status_request", h_status},
    {"checkout.diff.get.request", h_diff_get},
    {"subscribe_checkout_diff_request", h_diff_subscribe},
    {"unsubscribe_checkout_diff_request", h_diff_unsubscribe},
    {"checkout.commits.list.request", h_commits_list},
    {"checkout.commits.file_diff.request", h_commit_file_diff},
    {"checkout_commit_request", h_commit},
    {"checkout_push_request", h_push},
    {"checkout_pull_request", h_pull},
    {"checkout_merge_request", h_merge},
    {"checkout_merge_from_base_request", h_merge_from_base},
    {"checkout_switch_branch_request", h_switch_branch},
    {"checkout.rename_branch.request", h_rename_branch},
    {"checkout.discard_changes.request", h_discard},
    {"checkout.refresh.request", h_refresh},
    {"stash_list_request", h_stash_list},
    {"stash_save_request", h_stash_save},
    {"stash_pop_request", h_stash_pop},
    {"branch_suggestions_request", h_branch_suggestions},
    {"validate_branch_request", h_validate_branch},
    {"project.github.clone.request", h_clone},
    {NULL, NULL},
};
