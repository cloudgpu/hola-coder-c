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

#include "host_home.h"

#include "hola/host_sandbox.h"
#include "host_fs.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;

typedef struct { char *p; size_t n, cap; } sbuf_t;

static int sb_add(sbuf_t *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 256;
        char *p;
        while (nc < b->n + n + 1) nc *= 2;
        p = realloc(b->p, nc);
        if (!p) return -1;
        b->p = p;
        b->cap = nc;
    }
    if (n) memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = '\0';
    return 0;
}

static int sb_str(sbuf_t *b, const char *s) { return sb_add(b, s, strlen(s)); }

static char *sb_done(sbuf_t *b) {
    if (!b->p) return calloc(1, 1);
    return b->p;
}

static int has_ci(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (strncasecmp(hay, needle, n) == 0) return 1;
    return 0;
}

static int ends_ci(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcasecmp(s + n - m, suffix) == 0;
}

static char *trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
    return s;
}

static void sb_squote(sbuf_t *b, const char *s) {
    sb_str(b, "'");
    for (; *s; s++) {
        if (*s == '\'') sb_str(b, "'\\''");
        else sb_add(b, s, 1);
    }
    sb_str(b, "'");
}

static int banned_name(const char *name) {
    static const char *const exact[] = {"cloudgpu.json", "daemon-keypair.json", "host", "home", "snapshots", "jobs", "server-id", NULL};
    static const char *const suffix[] = {".pem", ".key", ".db", ".sqlite", ".sqlite3", ".db-wal", ".db-shm", NULL};
    for (size_t i = 0; exact[i]; i++)
        if (strcmp(name, exact[i]) == 0) return 1;
    for (size_t i = 0; suffix[i]; i++)
        if (ends_ci(name, suffix[i])) return 1;
    return strncmp(name, "hola-coder.db", 13) == 0 || strstr(name, ".bak") != NULL;
}

int hola_host_home_for_host_dir(const char *host_dir, char *out, size_t cap) {
    char tmp[PATH_MAX];
    char *slash;
    size_t n;

    if (!host_dir || !*host_dir) return -1;
    n = strlen(host_dir);
    while (n > 1 && host_dir[n - 1] == '/') n--;
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, host_dir, n);
    tmp[n] = '\0';
    slash = strrchr(tmp, '/');
    if (!slash) return -1;
    if (slash == tmp) slash[1] = '\0';
    else *slash = '\0';
    if (snprintf(out, cap, "%s%shome", tmp, strcmp(tmp, "/") == 0 ? "" : "/") >= (int)cap) return -1;
    return 0;
}

static int zsh_line_allowed(const char *ln) {
    static const char *const prefixes[] = {"alias ", "setopt ", "unsetopt ", "bindkey ", "export PATH=", "path+=",
                                           "export EDITOR=", "export LANG=", "export LC_", NULL};
    static const char *const managers[] = {"oh-my-zsh", "ohmyzsh", "zinit", "zplug", "antigen", "zgen", "prezto",
                                           "sheldon", "zi ", "plugins=(", NULL};
    size_t len = strlen(ln), i;
    int ok = 0, sq = 0, dq = 0;

    if (len == 0 || len > 1000 || ln[0] == '#') return 0;
    if (ln[len - 1] == '\\') return 0;
    if (strpbrk(ln, ";|&`") || strstr(ln, "$(")) return 0;
    if (has_ci(ln, "KEY") || has_ci(ln, "TOKEN") || has_ci(ln, "SECRET") || has_ci(ln, "PASSWORD") || has_ci(ln, "PASSWD")
        || has_ci(ln, "CREDENTIAL") || has_ci(ln, "AUTH") || has_ci(ln, "COOKIE") || has_ci(ln, "PRIVATE"))
        return 0;
    if (has_ci(ln, "curl") || has_ci(ln, "wget") || has_ci(ln, "eval") || has_ci(ln, "source")) return 0;
    for (i = 0; managers[i]; i++)
        if (has_ci(ln, managers[i])) return 0;
    for (i = 0; i < len; i++) {
        if (ln[i] == '\'' && !dq) sq = !sq;
        else if (ln[i] == '"' && !sq) dq = !dq;
    }
    if (sq || dq) return 0;
    for (i = 0; prefixes[i]; i++)
        if (strncmp(ln, prefixes[i], strlen(prefixes[i])) == 0) ok = 1;
    return ok;
}

char *hola_host_home_sanitize_zshrc(const char *src, const char *hola_home) {
    sbuf_t b = {0};
    const char *p = src ? src : "";
    char path[PATH_MAX + 32];

    sb_str(&b, "# Hola home .zshrc. Generated by hola-host on every start; do not edit it.\n");
    sb_str(&b, "# Your ~/.zshrc minus anything that could carry a secret or run code from another file.\n");
    sb_str(&b, "HISTFILE=");
    snprintf(path, sizeof path, "%s/.zsh_history", hola_home ? hola_home : "");
    sb_squote(&b, path);
    sb_str(&b, "\nHISTSIZE=5000\nSAVEHIST=5000\n");
    sb_str(&b, "setopt APPEND_HISTORY HIST_IGNORE_DUPS INTERACTIVE_COMMENTS\n");
    sb_str(&b, "PROMPT='%F{cyan}hola%f %~ %# '\n");
    sb_str(&b, "autoload -Uz compinit && compinit -d ");
    snprintf(path, sizeof path, "%s/.zcompdump", hola_home ? hola_home : "");
    sb_squote(&b, path);
    sb_str(&b, "\n");
    sb_str(&b, "# ---- copied from ~/.zshrc (safe lines only) ----\n");
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t n = eol ? (size_t)(eol - p) : strlen(p);
        char *ln = malloc(n + 1);
        if (!ln) break;
        memcpy(ln, p, n);
        ln[n] = '\0';
        {
            char *t = trim(ln);
            if (zsh_line_allowed(t)) {
                sb_str(&b, t);
                sb_str(&b, "\n");
            }
        }
        free(ln);
        p = eol ? eol + 1 : p + n;
    }
    return sb_done(&b);
}

typedef struct { const char *section, *key, *name; char *value; } git_slot_t;

static char *git_value(const char *raw) {
    sbuf_t b = {0};
    const char *p = raw;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++) {
            if (*p == '\\' && p[1]) p++;
            sb_add(&b, p, 1);
        }
    } else {
        for (; *p && *p != '#' && *p != ';'; p++) sb_add(&b, p, 1);
    }
    if (!b.p) return strdup("");
    {
        char *v = trim(b.p);
        if (v != b.p) memmove(b.p, v, strlen(v) + 1);
    }
    return b.p;
}

char *hola_host_home_filter_gitconfig(const char *src) {
    git_slot_t slots[] = {{"user", "name", "name", NULL}, {"user", "email", "email", NULL},
                          {"init", "defaultbranch", "defaultBranch", NULL}, {"pull", "rebase", "rebase", NULL},
                          {"core", "editor", "editor", NULL}};
    size_t nslots = sizeof slots / sizeof slots[0];
    char *copy = strdup(src ? src : "");
    char *line, *save = NULL;
    char section[128] = "";
    sbuf_t b = {0};
    const char *last = NULL;

    if (!copy) return NULL;
    for (line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *t = trim(line);
        if (*t == '[') {
            char *end = strchr(t, ']');
            size_t n = 0;
            section[0] = '\0';
            if (!end || (strchr(t + 1, '"') && strchr(t + 1, '"') < end)) continue;
            for (char *q = t + 1; q < end && *q != ' ' && *q != '\t' && n + 1 < sizeof section; q++)
                section[n++] = (char)(*q >= 'A' && *q <= 'Z' ? *q + 32 : *q);
            section[n] = '\0';
            continue;
        }
        if (!section[0] || *t == '#' || *t == ';') continue;
        {
            char *eq = strchr(t, '=');
            char key[128];
            size_t n = 0;
            if (!eq) continue;
            for (char *q = t; q < eq && n + 1 < sizeof key; q++)
                if (*q != ' ' && *q != '\t') key[n++] = (char)(*q >= 'A' && *q <= 'Z' ? *q + 32 : *q);
            key[n] = '\0';
            for (size_t i = 0; i < nslots; i++)
                if (strcmp(slots[i].section, section) == 0 && strcmp(slots[i].key, key) == 0) {
                    free(slots[i].value);
                    slots[i].value = git_value(eq + 1);
                }
        }
    }
    free(copy);
    for (size_t i = 0; i < nslots; i++) {
        if (!slots[i].value) continue;
        if (last != slots[i].section) {
            sb_str(&b, "[");
            sb_str(&b, slots[i].section);
            sb_str(&b, "]\n");
            last = slots[i].section;
        }
        sb_str(&b, "\t");
        sb_str(&b, slots[i].name);
        sb_str(&b, " = \"");
        for (const char *v = slots[i].value; *v; v++) {
            if (*v == '"' || *v == '\\') sb_add(&b, "\\", 1);
            sb_add(&b, v, 1);
        }
        sb_str(&b, "\"\n");
        free(slots[i].value);
    }
    return sb_done(&b);
}

static const char *const ENV_EXACT[] = {
    "PATH", "LANG", "TERM", "COLORTERM", "TZ", "USER", "LOGNAME", "SHELL", "TMPDIR", "EDITOR",
    "HTTP_PROXY", "HTTPS_PROXY", "NO_PROXY", "http_proxy", "https_proxy", "no_proxy",
    "SSL_CERT_FILE", "SSL_CERT_DIR", "CURL_CA_BUNDLE", NULL};
static const char *const ENV_PREFIX[] = {"LC_", "HOLA_PLUGIN_DIR", "HOLA_VERBOSE", "HOLA_BLOCK_DANGEROUS", "HOLA_REQUIRE_APPROVAL", NULL};

static int passed_by_user(const char *name, size_t n) {
    const char *list = getenv("HOLA_HOST_PASS_ENV");
    if (!list) return 0;
    while (*list) {
        size_t k = 0;
        while (*list == ',' || *list == ' ' || *list == '\t') list++;
        while (list[k] && list[k] != ',' && list[k] != ' ' && list[k] != '\t') k++;
        if (k == n && strncmp(list, name, n) == 0) return 1;
        list += k;
    }
    return 0;
}

static int env_name_allowed(const char *name, size_t n) {
    for (size_t i = 0; ENV_EXACT[i]; i++)
        if (strlen(ENV_EXACT[i]) == n && strncmp(ENV_EXACT[i], name, n) == 0) return 1;
    for (size_t i = 0; ENV_PREFIX[i]; i++) {
        size_t m = strlen(ENV_PREFIX[i]);
        if (n >= m && strncmp(ENV_PREFIX[i], name, m) == 0) return 1;
    }
    return passed_by_user(name, n);
}

typedef struct { char **v; size_t n, cap; } envlist_t;

static int envlist_add(envlist_t *l, const char *entry) {
    if (l->n + 2 > l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 32;
        char **p = realloc(l->v, nc * sizeof *p);
        if (!p) return -1;
        l->v = p;
        l->cap = nc;
    }
    l->v[l->n] = strdup(entry);
    if (!l->v[l->n]) return -1;
    l->v[++l->n] = NULL;
    return 0;
}

void hola_host_home_env_free(char **env) {
    if (!env) return;
    for (size_t i = 0; env[i]; i++) free(env[i]);
    free(env);
}

char **hola_host_home_sandbox_env(const char *hola_home) {
    envlist_t l = {0};
    char entry[PATH_MAX + 64];

    if (!hola_home || !*hola_home) return NULL;
    for (char **e = environ; e && *e; e++) {
        const char *eq = strchr(*e, '=');
        if (!eq || eq == *e) continue;
        if (env_name_allowed(*e, (size_t)(eq - *e)) && envlist_add(&l, *e) != 0) goto fail;
    }
    snprintf(entry, sizeof entry, "HOME=%s", hola_home);
    if (envlist_add(&l, entry) != 0) goto fail;
    snprintf(entry, sizeof entry, "HOLA_HOME=%s", hola_home);
    if (envlist_add(&l, entry) != 0) goto fail;
    snprintf(entry, sizeof entry, "ZDOTDIR=%s", hola_home);
    if (envlist_add(&l, entry) != 0) goto fail;
    if (envlist_add(&l, "HOLA_CONFINE_TO_PROJECT_ROOT=1") != 0) goto fail;
    return l.v;
fail:
    hola_host_home_env_free(l.v);
    return NULL;
}

static void sync_file(const char *src, const char *dst) {
    if (hola_host_fs_copy_file(src, dst, 0600) != 0) unlink(dst);
}

static void sync_config(const char *src_dir, const char *dst_dir) {
    DIR *d;
    struct dirent *e;

    if (hola_host_fs_mkdir_p(dst_dir) != 0) return;
    chmod(dst_dir, 0700);
    d = opendir(src_dir);
    if (!d) return;
    while ((e = readdir(d))) {
        char s[PATH_MAX], t[PATH_MAX];
        if (e->d_name[0] == '.' || banned_name(e->d_name)) continue;
        if (snprintf(s, sizeof s, "%s/%s", src_dir, e->d_name) >= (int)sizeof s) continue;
        if (snprintf(t, sizeof t, "%s/%s", dst_dir, e->d_name) >= (int)sizeof t) continue;
        hola_host_fs_copy_file(s, t, 0600);
    }
    closedir(d);
}

static void sync_skills(const char *src_dir, const char *link_path) {
    struct stat st;
    char real[PATH_MAX];
    struct stat lst;
    int have_link = lstat(link_path, &lst) == 0;

    if (stat(src_dir, &st) == 0 && S_ISDIR(st.st_mode) && realpath(src_dir, real)) {
        if (have_link && !S_ISLNK(lst.st_mode)) return;
        if (have_link) unlink(link_path);
        if (symlink(real, link_path) != 0) return;
        return;
    }
    if (have_link && S_ISLNK(lst.st_mode)) unlink(link_path);
}

static char *read_user_file(const char *real_home, const char *name) {
    char p[PATH_MAX];
    if (!real_home || !*real_home) return NULL;
    if (snprintf(p, sizeof p, "%s/%s", real_home, name) >= (int)sizeof p) return NULL;
    return hola_host_fs_read_path(p);
}

int hola_host_home_prepare(const char *hola_dir, const char *real_home, char *home_out, size_t cap) {
    char home[PATH_MAX], p[PATH_MAX], q[PATH_MAX], src[PATH_MAX];
    static const char *const managed[] = {"profiles.json", "mcp.json", "SOUL.md", "AGENTS.md", NULL};
    char *text, *out;
    int rc = -1;

    if (!hola_dir || !*hola_dir || !home_out || cap == 0) return -1;
    if (snprintf(home, sizeof home, "%s/home", hola_dir) >= (int)sizeof home) return -1;
    if (hola_host_fs_mkdir_p(home) != 0) return -1;
    chmod(home, 0700);
    if (snprintf(p, sizeof p, "%s/projects", home) < (int)sizeof p) hola_host_fs_mkdir_p(p);
    if (snprintf(p, sizeof p, "%s/.hola", home) >= (int)sizeof p) return -1;
    if (hola_host_fs_mkdir_p(p) != 0) goto out;
    chmod(p, 0700);

    for (size_t i = 0; managed[i]; i++) {
        if (snprintf(src, sizeof src, "%s/%s", hola_dir, managed[i]) >= (int)sizeof src) continue;
        if (snprintf(q, sizeof q, "%s/%s", p, managed[i]) >= (int)sizeof q) continue;
        sync_file(src, q);
    }
    if (snprintf(src, sizeof src, "%s/config", hola_dir) < (int)sizeof src && snprintf(q, sizeof q, "%s/config", p) < (int)sizeof q)
        sync_config(src, q);
    if (snprintf(src, sizeof src, "%s/skills", hola_dir) < (int)sizeof src && snprintf(q, sizeof q, "%s/skills", p) < (int)sizeof q)
        sync_skills(src, q);

    text = read_user_file(real_home, ".zshrc");
    out = hola_host_home_sanitize_zshrc(text, home);
    free(text);
    if (snprintf(q, sizeof q, "%s/.zshrc", home) < (int)sizeof q && out) hola_host_fs_write_atomic(q, out, strlen(out), 0600);
    free(out);

    text = read_user_file(real_home, ".gitconfig");
    out = hola_host_home_filter_gitconfig(text);
    free(text);
    if (snprintf(q, sizeof q, "%s/.gitconfig", home) < (int)sizeof q && out) hola_host_fs_write_atomic(q, out, strlen(out), 0600);
    free(out);

    if (snprintf(home_out, cap, "%s", home) >= (int)cap) goto out;
    rc = 0;
out:
    return rc;
}
