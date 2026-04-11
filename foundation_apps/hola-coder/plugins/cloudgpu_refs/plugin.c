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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "hola/hola.h"
#include "hola/message.h"
#include "hola/http_transport.h"
#include "hola/prompt_engine.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#ifndef NAME_MAX
#define NAME_MAX 255
#endif
#include <poll.h>
#include <spawn.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define REF_MAX_BYTES (6u * 1024u * 1024u)
#define ATTACH_PREFIX "paseo-attachments-"
#define MCP_CONFIG_MAX (64 * 1024)

static char g_mcp_url[2048];

typedef struct {
    char *data;
    size_t len;
} reply_buf_t;

static bool check_always(void) { return true; }

static size_t collect_reply(void *contents, size_t size, size_t nmemb, void *userdata) {
    reply_buf_t *b = userdata;
    size_t n = size * nmemb;
    if (n > REF_MAX_BYTES) return 0;
    char *grown = realloc(b->data, b->len + n + 1);
    if (!grown) return 0;
    memcpy(grown + b->len, contents, n);
    b->data = grown;
    b->len += n;
    b->data[b->len] = '\0';
    return n;
}

static int load_mcp_url(const char *home, char *out, size_t out_size) {
    char path[PATH_MAX];
    if (!home || snprintf(path, sizeof(path), "%s/.hola/mcp.json", home) >= (int)sizeof(path)) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char *text = calloc(1, MCP_CONFIG_MAX + 1);
    if (!text) { fclose(f); return -1; }
    size_t n = fread(text, 1, MCP_CONFIG_MAX, f);
    fclose(f);
    text[n] = '\0';
    cJSON *root = cJSON_Parse(text);
    free(text);
    if (!root) return -1;
    const cJSON *servers = cJSON_GetObjectItemCaseSensitive(root, "servers");
    const cJSON *cg = servers ? cJSON_GetObjectItemCaseSensitive(servers, "cloudgpu") : NULL;
    const cJSON *url = cg ? cJSON_GetObjectItemCaseSensitive(cg, "url") : NULL;
    int rc = -1;
    if (cJSON_IsString(url) && url->valuestring && strncmp(url->valuestring, "http", 4) == 0 &&
        strlen(url->valuestring) < out_size) {
        snprintf(out, out_size, "%s", url->valuestring);
        rc = 0;
    }
    cJSON_Delete(root);
    return rc;
}

static int attachment_temp_root(char *out, size_t out_size) {
    const char *t = getenv("TMPDIR");
    if (!t || !*t) t = "/tmp";
    char *real = realpath(t, NULL);
    if (!real) return -1;
    snprintf(out, out_size, "%s", real);
    free(real);
    return 0;
}

static bool is_attachment_dir(const char *dir, const char *temp_root) {
    const char *slash = strrchr(dir, '/');
    if (!slash || slash[1] == '\0') return false;
    if (strncmp(slash + 1, ATTACH_PREFIX, strlen(ATTACH_PREFIX)) != 0) return false;
    size_t parent_len = (size_t)(slash - dir);
    if (parent_len == 0) parent_len = 1;
    return strlen(temp_root) == parent_len && strncmp(dir, temp_root, parent_len) == 0;
}

static int resolve_attachment(const char *arg, char *out, size_t out_size, char *err, size_t err_size) {
    if (!arg || !*arg || strlen(arg) > 512) {
        snprintf(err, err_size, "file is required: the attachment name shown in the message");
        return -1;
    }
    char temp_root[PATH_MAX];
    if (attachment_temp_root(temp_root, sizeof(temp_root)) != 0) {
        snprintf(err, err_size, "no attachment directory");
        return -1;
    }
    char candidate[PATH_MAX + 600];
    if (strchr(arg, '/')) {
        if (arg[0] != '/') {
            snprintf(err, err_size, "file must be an attachment name, not a relative path");
            return -1;
        }
        snprintf(candidate, sizeof(candidate), "%s", arg);
    } else {
        if (arg[0] == '.' || strcmp(arg, "..") == 0) {
            snprintf(err, err_size, "file must be an attachment name");
            return -1;
        }
        DIR *d = opendir(temp_root);
        if (!d) { snprintf(err, err_size, "no attachment named %s", arg); return -1; }
        bool found = false;
        struct dirent *e;
        while (!found && (e = readdir(d)) != NULL) {
            if (strncmp(e->d_name, ATTACH_PREFIX, strlen(ATTACH_PREFIX)) != 0) continue;
            char dir[PATH_MAX + NAME_MAX + 2];
            snprintf(dir, sizeof(dir), "%s/%s", temp_root, e->d_name);
            char *real_dir = realpath(dir, NULL);
            if (!real_dir) continue;
            if (is_attachment_dir(real_dir, temp_root)) {
                snprintf(candidate, sizeof(candidate), "%s/%s", real_dir, arg);
                struct stat st;
                found = stat(candidate, &st) == 0;
            }
            free(real_dir);
        }
        closedir(d);
        if (!found) {
            snprintf(err, err_size, "no attachment named %s", arg);
            return -1;
        }
    }
    char *real = realpath(candidate, NULL);
    if (!real) { snprintf(err, err_size, "no attachment named %s", arg); return -1; }
    char *slash = strrchr(real, '/');
    bool inside = false;
    if (slash && slash != real) {
        char dir[PATH_MAX + 2];
        size_t dl = (size_t)(slash - real);
        if (dl < sizeof(dir)) {
            memcpy(dir, real, dl);
            dir[dl] = '\0';
            inside = is_attachment_dir(dir, temp_root);
        }
    }
    struct stat st;
    if (!inside || stat(real, &st) != 0 || !S_ISREG(st.st_mode)) {
        free(real);
        snprintf(err, err_size, "file must be an attachment of this chat");
        return -1;
    }
    if (st.st_size <= 0 || (unsigned long long)st.st_size > REF_MAX_BYTES) {
        free(real);
        snprintf(err, err_size, "image must be a non-empty file of at most 6 MiB");
        return -1;
    }
    snprintf(out, out_size, "%s", real);
    free(real);
    return 0;
}

static cJSON *call_studio(const char *base64_data, const char *label, char *err, size_t err_size) {
    cJSON *req = cJSON_CreateObject();
    cJSON *params = cJSON_CreateObject();
    cJSON *args = cJSON_CreateObject();
    if (!req || !params || !args) {
        cJSON_Delete(req); cJSON_Delete(params); cJSON_Delete(args);
        snprintf(err, err_size, "out of memory");
        return NULL;
    }
    cJSON_AddStringToObject(req, "jsonrpc", "2.0");
    cJSON_AddNumberToObject(req, "id", 1);
    cJSON_AddStringToObject(req, "method", "tools/call");
    cJSON_AddStringToObject(params, "name", "upload_reference_bytes");
    cJSON_AddStringToObject(args, "data_base64", base64_data);
    cJSON_AddStringToObject(args, "label", label);
    cJSON_AddItemToObject(params, "arguments", args);
    cJSON_AddItemToObject(req, "params", params);
    char *body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    if (!body) { snprintf(err, err_size, "out of memory"); return NULL; }

    reply_buf_t reply = {0};
    CURL *curl = curl_easy_init();
    if (!curl) { free(body); snprintf(err, err_size, "could not start the upload"); return NULL; }
    struct curl_slist *hdr = curl_slist_append(NULL, "Content-Type: application/json");
    hdr = curl_slist_append(hdr, "Accept: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, g_mcp_url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect_reply);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &reply);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 90L);
    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    if (rc == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(hdr);
    curl_easy_cleanup(curl);
    free(body);
    if (rc != CURLE_OK || status != 200 || !reply.data) {
        free(reply.data);
        snprintf(err, err_size, "could not reach the studio, so the photo was not uploaded");
        return NULL;
    }
    cJSON *parsed = cJSON_Parse(reply.data);
    free(reply.data);
    if (!parsed) snprintf(err, err_size, "the studio sent an unreadable reply");
    return parsed;
}

static hola_tool_result_t *fail(const char *msg) {
    return hola_tool_result_new_error(msg, 1);
}

static hola_tool_result_t *tool_upload_reference(const char *name, const cJSON *args, const char *task_id,
                                                 void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    char err[512] = "";
    char path[PATH_MAX + 2];
    const cJSON *file = args ? cJSON_GetObjectItemCaseSensitive(args, "file") : NULL;
    const cJSON *label = args ? cJSON_GetObjectItemCaseSensitive(args, "label") : NULL;
    if (!cJSON_IsString(file) || resolve_attachment(file->valuestring, path, sizeof(path), err, sizeof(err)) != 0) {
        return fail(err[0] ? err : "file is required: the attachment name shown in the message");
    }

    char *mime = NULL;
    char *b64 = NULL;
    if (hola_image_load_file(path, &mime, &b64, err, sizeof(err)) != 0) return fail(err);
    char mime_buf[32];
    snprintf(mime_buf, sizeof(mime_buf), "%s", mime);
    free(mime);
    const char *lbl = cJSON_IsString(label) && label->valuestring ? label->valuestring : "";
    cJSON *reply = call_studio(b64, lbl, err, sizeof(err));
    free(b64);
    if (!reply) return fail(err);

    const cJSON *is_error = cJSON_GetObjectItemCaseSensitive(reply, "error");
    const cJSON *result = cJSON_GetObjectItemCaseSensitive(reply, "result");
    const cJSON *text = NULL;
    if (result) {
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(result, "content");
        if (cJSON_IsArray(content)) text = cJSON_GetArrayItem(content, 0);
        text = text ? cJSON_GetObjectItemCaseSensitive(text, "text") : NULL;
    }
    if (is_error || !result || !cJSON_IsString(text)) {
        cJSON_Delete(reply);
        return fail("the studio refused the photo, so it was not uploaded");
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "isError"))) {

        hola_tool_result_t *res = fail(text->valuestring);
        cJSON_Delete(reply);
        return res;
    }
    cJSON *body = cJSON_Parse(text->valuestring);
    const cJSON *ref = body ? cJSON_GetObjectItemCaseSensitive(body, "reference") : NULL;
    const cJSON *id = ref ? cJSON_GetObjectItemCaseSensitive(ref, "id") : NULL;
    const cJSON *url = ref ? cJSON_GetObjectItemCaseSensitive(ref, "public_url") : NULL;
    if (!cJSON_IsString(id) || !id->valuestring) {
        cJSON_Delete(body);
        cJSON_Delete(reply);
        return fail("the studio did not return a reference id");
    }
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "reference_id", id->valuestring);
    if (cJSON_IsString(url)) cJSON_AddStringToObject(out, "public_url", url->valuestring);
    cJSON_AddStringToObject(out, "mime", mime_buf);
    cJSON_AddStringToObject(out, "note", "Pass reference_id in generate's reference_ids.");
    char *json = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    cJSON_Delete(body);
    cJSON_Delete(reply);
    if (!json) return fail("out of memory");
    hola_tool_result_t *res = hola_tool_result_new_success(json);
    free(json);
    return res;
}

#define CRAFT_TIMEOUT_MS 90000L
#define CRAFT_MAX_OUT (1024u * 1024u)
#define CRAFT_MAX_BRIEF 4000u
#define CRAFT_MAX_MODEL 256u
#define CRAFT_MAX_ENGINE 64u
#define CRAFT_REF_SENTENCE \
    " The request edits or animates the attached reference photo(s): keep the subject's identity, " \
    "face and appearance exactly as in the photo."

typedef struct {
    const char *model;
    char best[CRAFT_MAX_ENGINE];
    size_t best_len;
} craft_match_t;

static void craft_match_cb(const char *name, const char *media, void *ud) {
    (void)media;
    craft_match_t *m = ud;
    if (strcmp(name, "auto") == 0) return;
    size_t len = strlen(name);
    if (len > m->best_len && len < sizeof(m->best) && strstr(m->model, name)) {
        memcpy(m->best, name, len + 1);
        m->best_len = len;
    }
}

void cgrefs_engine_for_model(const char *model, char *out, size_t out_size) {
    snprintf(out, out_size, "auto");
    if (!model || !*model || strlen(model) >= CRAFT_MAX_MODEL) return;
    craft_match_t m = {.best = "", .best_len = 0};
    char norm[CRAFT_MAX_MODEL];
    for (size_t i = 0; i <= strlen(model); i++) {
        char c = model[i];
        if (c == ' ' || c == '_') c = '-';
        norm[i] = (char)tolower((unsigned char)c);
    }
    m.model = norm;
    hola_prompt_engines_t *engines = hola_prompt_engines_new();
    if (!engines) return;
    if (hola_prompt_engines_load_builtin(engines) > 0) {
        hola_prompt_engines_list(engines, craft_match_cb, &m);
    }
    hola_prompt_engines_free(engines);
    if (m.best_len > 0) snprintf(out, out_size, "%s", m.best);
}

int cgrefs_compose_brief(const char *brief, int references, int duration, bool video, char *out,
                         size_t out_size) {
    if (!brief || !out || out_size == 0) return -1;
    int n = snprintf(out, out_size, "%s%s", brief[0] == '-' ? " " : "", brief);
    if (n < 0 || (size_t)n >= out_size) return -1;
    size_t used = (size_t)n;
    if (references > 0) {
        n = snprintf(out + used, out_size - used, "%s", CRAFT_REF_SENTENCE);
        if (n < 0 || (size_t)n >= out_size - used) return -1;
        used += (size_t)n;
    }
    if (video && duration > 0) {
        n = snprintf(out + used, out_size - used, " Make the clip last %d seconds.", duration);
        if (n < 0 || (size_t)n >= out_size - used) return -1;
    }
    return 0;
}

void cgrefs_build_argv(const char *bin, bool video, const char *brief, const char *engine,
                       const char *argv[6]) {
    argv[0] = bin;
    argv[1] = video ? "--video" : "--image";
    argv[2] = brief;
    argv[3] = "--engine";
    argv[4] = engine;
    argv[5] = NULL;
}

static long craft_ms_since(const struct timespec *t0) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t0->tv_sec) * 1000L + (now.tv_nsec - t0->tv_nsec) / 1000000L;
}

static const char *const CRAFT_SCRUBBED_ENV[] = {
    "HOLA_SYSTEM_PROMPT=", "HOLA_PROJECT_ROOT=", "HOLA_PLUGIN_DIR=", "HOLA_CODER_BIN=",
    "HOLA_SOUL", "HOLA_PERSONA", "HOLA_SKILLS", "HOLA_MCP", "HOLA_WORKER", "HOLA_CONFINE",
    "HOLA_APP_", "HOLA_HOST", NULL,
};

static bool craft_env_scrubbed(const char *entry) {
    for (size_t i = 0; CRAFT_SCRUBBED_ENV[i]; i++) {
        if (strncmp(entry, CRAFT_SCRUBBED_ENV[i], strlen(CRAFT_SCRUBBED_ENV[i])) == 0) return true;
    }
    return false;
}

static char **craft_child_env(void) {
    size_t n = 0;
    for (char **e = environ; e && *e; e++) n++;
    char **out = calloc(n + 1, sizeof(char *));
    if (!out) return NULL;
    size_t k = 0;
    for (char **e = environ; e && *e; e++) {
        if (!craft_env_scrubbed(*e)) out[k++] = *e;
    }
    out[k] = NULL;
    return out;
}

int cgrefs_run(const char *bin, const char *const *argv, char *out, size_t out_size, char *err,
               size_t err_size) {
    out[0] = '\0';
    int pfd[2];
    if (pipe(pfd) != 0) {
        snprintf(err, err_size, "could not start hola-coder");
        return -1;
    }
    char **envp = craft_child_env();
    if (!envp) {
        close(pfd[0]);
        close(pfd[1]);
        snprintf(err, err_size, "could not start hola-coder");
        return -1;
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, pfd[1], 1);
    posix_spawn_file_actions_addclose(&fa, pfd[0]);
    posix_spawn_file_actions_addclose(&fa, pfd[1]);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))
    posix_spawn_file_actions_addchdir_np(&fa, "/tmp");
#endif
    pid_t pid = 0;

    int rc = strchr(bin, '/') ? posix_spawn(&pid, bin, &fa, NULL, (char *const *)argv, envp)
                              : posix_spawnp(&pid, bin, &fa, NULL, (char *const *)argv, envp);
    posix_spawn_file_actions_destroy(&fa);
    free(envp);
    close(pfd[1]);
    if (rc != 0) {
        close(pfd[0]);
        snprintf(err, err_size, "could not start hola-coder");
        return -1;
    }

    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    size_t len = 0;
    bool eof = false, reaped = false, timed_out = false, too_big = false;
    int status = 0;
    while (!reaped || !eof) {
        long left = CRAFT_TIMEOUT_MS - craft_ms_since(&t0);
        if (left <= 0) { timed_out = true; break; }
        if (!eof) {
            struct pollfd p = {.fd = pfd[0], .events = POLLIN, .revents = 0};
            int pr = poll(&p, 1, (int)(left < 100 ? left : 100));
            if (pr > 0) {
                char buf[4096];
                ssize_t n = read(pfd[0], buf, sizeof(buf));
                if (n > 0) {
                    if (len + (size_t)n + 1 > out_size) { too_big = true; break; }
                    memcpy(out + len, buf, (size_t)n);
                    len += (size_t)n;
                    out[len] = '\0';
                } else if (n == 0 || (errno != EINTR && errno != EAGAIN)) {
                    eof = true;
                }
            } else if (pr < 0 && errno != EINTR) {
                eof = true;
            }
        }
        if (!reaped && waitpid(pid, &status, WNOHANG) == pid) reaped = true;
        if (eof && !reaped) {
            struct timespec nap = {0, 10 * 1000 * 1000};
            nanosleep(&nap, NULL);
        }
    }
    close(pfd[0]);
    if (!reaped) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    if (timed_out) {
        snprintf(err, err_size, "the prompt engine took longer than 90 seconds");
        return -1;
    }
    if (too_big) {
        snprintf(err, err_size, "the prompt engine output was too large");
        return -1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        snprintf(err, err_size, "the prompt engine exited with an error");
        return -1;
    }
    return 0;
}

static char *craft_trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    return s;
}

static char *craft_clean_line(char *s) {
    char *p = s;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '#') {
        p++;
        if (*p == ' ') p++;
    }
    return craft_trim(p);
}

static bool craft_ieq_prefix(const char *s, const char *word) {
    for (size_t i = 0; word[i]; i++) {
        if (!s[i] || tolower((unsigned char)s[i]) != word[i]) return false;
    }
    return true;
}

static int craft_label_kind(char *s, char **rest) {
    static const char *const neg[] = {"negative prompt", "negative"};
    static const char *const pos[] = {"image prompt", "video prompt", "prompt"};
    for (size_t k = 0; k < sizeof(neg) / sizeof(neg[0]); k++) {
        if (!craft_ieq_prefix(s, neg[k])) continue;
        char *p = s + strlen(neg[k]);
        while (isspace((unsigned char)*p)) p++;
        if (*p == ':') {
            *rest = p + 1;
            return 2;
        }
    }
    for (size_t k = 0; k < sizeof(pos) / sizeof(pos[0]); k++) {
        if (!craft_ieq_prefix(s, pos[k])) continue;
        char *p = s + strlen(pos[k]);
        while (isspace((unsigned char)*p)) p++;
        if (*p == ':') {
            *rest = p + 1;
            return 1;
        }
    }
    return 0;
}

static bool craft_noise(const char *s) {
    return s[0] == '[' || strncmp(s, "hola-coder:", 11) == 0 || strncmp(s, "Task:", 5) == 0 ||
           strncmp(s, "Verify:", 7) == 0 || strncmp(s, "Error:", 6) == 0;
}

static void craft_append(char *buf, size_t *len, char *s) {
    s = craft_trim(s);
    if (!*s) return;
    if (*len) buf[(*len)++] = ' ';
    size_t n = strlen(s);
    memcpy(buf + *len, s, n);
    *len += n;
    buf[*len] = '\0';
}

int cgrefs_extract_prompt(const char *text, char **prompt_out, char **negative_out) {
    *prompt_out = NULL;
    *negative_out = NULL;
    if (!text) return -1;
    const char *marker = "\nResult\n------\n";
    const char *start = strstr(text, marker);
    bool has_marker = start != NULL;
    char *copy = strdup(start ? start + strlen(marker) : text);
    if (!copy) return -1;
    size_t cap = 2 * strlen(copy) + 4;
    size_t nl = 1;
    for (const char *p = copy; *p; p++) {
        if (*p == '\n') nl++;
    }
    char **lines = calloc(nl, sizeof(*lines));
    char *pbuf = calloc(cap, 1);
    char *nbuf = calloc(cap, 1);
    if (!lines || !pbuf || !nbuf) {
        free(copy);
        free(lines);
        free(pbuf);
        free(nbuf);
        return -1;
    }
    size_t n = 0;
    char *s = copy;
    for (;;) {
        char *e = strchr(s, '\n');
        if (e) *e = '\0';
        lines[n++] = craft_clean_line(s);
        if (!e) break;
        s = e + 1;
    }

    bool has_label = false;
    for (size_t i = 0; i < n && !has_label; i++) {
        char *rest = NULL;
        has_label = craft_label_kind(lines[i], &rest) != 0;
    }

    int state = has_label ? 0 : 1;
    size_t plen = 0, nlen = 0;
    for (size_t i = 0; i < n; i++) {
        char *line = lines[i];
        if (strcmp(line, "Done.") == 0) continue;
        if (!has_marker && craft_noise(line)) continue;
        char *rest = line;
        int kind = has_label ? craft_label_kind(line, &rest) : 0;
        if (kind == 1) {
            state = 1;
            craft_append(pbuf, &plen, rest);
        } else if (kind == 2) {
            state = 2;
            craft_append(nbuf, &nlen, rest);
        } else if (state == 1) {
            craft_append(pbuf, &plen, line);
        } else if (state == 2) {
            craft_append(nbuf, &nlen, line);
        }
    }
    free(lines);
    free(copy);
    if (plen == 0) {
        free(pbuf);
        free(nbuf);
        return -1;
    }
    *prompt_out = pbuf;
    if (nlen) {
        *negative_out = nbuf;
    } else {
        free(nbuf);
    }
    return 0;
}

static bool craft_has_ci(const char *text, const char *needle) {
    size_t nl = strlen(needle);
    for (const char *p = text; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static bool craft_unusable(const char *text) {
    static const char *const leaks[] = {"system instructions", "upload_reference", "i do not see",
                                        "as an ai", NULL};
    for (size_t i = 0; leaks[i]; i++) {
        if (craft_has_ci(text, leaks[i])) return true;
    }
    return false;
}

int cgrefs_finish_prompt(const char *text, char **prompt_out, char **negative_out) {
    if (cgrefs_extract_prompt(text, prompt_out, negative_out) != 0) return -1;
    bool bad = strlen(*prompt_out) < 40 || craft_unusable(*prompt_out) ||
               (*negative_out && craft_unusable(*negative_out));
    if (bad) {
        free(*prompt_out);
        free(*negative_out);
        *prompt_out = NULL;
        *negative_out = NULL;
        return -2;
    }
    return 0;
}

static const char *craft_binary(char *buf, size_t buf_size) {
    const char *over = getenv("HOLA_CODER_BIN");
    if (over && *over) return over;
    ssize_t n = readlink("/proc/self/exe", buf, buf_size - 1);
    if (n > 0) {
        buf[n] = '\0';
        return buf;
    }
    return "hola-coder";
}

static hola_tool_result_t *craft_fail(const char *detail) {
    char msg[600];
    snprintf(msg, sizeof(msg),
             "could not build the prompt with the engine (%s). Write the prompt yourself from the "
             "brief instead.",
             detail);
    return hola_tool_result_new_error(msg, 1);
}

static hola_tool_result_t *tool_craft_media_prompt(const char *name, const cJSON *args, const char *task_id,
                                                   void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const cJSON *brief = args ? cJSON_GetObjectItemCaseSensitive(args, "brief") : NULL;
    const cJSON *kind = args ? cJSON_GetObjectItemCaseSensitive(args, "kind") : NULL;
    const cJSON *model = args ? cJSON_GetObjectItemCaseSensitive(args, "model") : NULL;
    const cJSON *refs = args ? cJSON_GetObjectItemCaseSensitive(args, "references") : NULL;
    const cJSON *dur = args ? cJSON_GetObjectItemCaseSensitive(args, "duration") : NULL;
    if (!cJSON_IsString(brief) || !brief->valuestring || !*brief->valuestring ||
        strlen(brief->valuestring) > CRAFT_MAX_BRIEF) {
        return hola_tool_result_new_error("brief is required (text, at most 4000 bytes)", 1);
    }
    if (!cJSON_IsString(kind) || (strcmp(kind->valuestring, "image") != 0 && strcmp(kind->valuestring, "video") != 0)) {
        return hola_tool_result_new_error("kind must be \"image\" or \"video\"", 1);
    }
    bool video = strcmp(kind->valuestring, "video") == 0;
    int references = cJSON_IsNumber(refs) && refs->valuedouble > 0 ? (int)(refs->valuedouble > 10 ? 10 : refs->valuedouble) : 0;
    int duration = cJSON_IsNumber(dur) && dur->valuedouble > 0 && dur->valuedouble <= 600 ? (int)dur->valuedouble : 0;

    char engine[CRAFT_MAX_ENGINE];
    cgrefs_engine_for_model(cJSON_IsString(model) ? model->valuestring : NULL, engine, sizeof(engine));

    char composed[CRAFT_MAX_BRIEF + 512];
    if (cgrefs_compose_brief(brief->valuestring, references, duration, video, composed, sizeof(composed)) != 0) {
        return craft_fail("the brief is too long");
    }
    char bin_buf[PATH_MAX];
    const char *bin = craft_binary(bin_buf, sizeof(bin_buf));
    const char *argv[6];
    cgrefs_build_argv(bin, video, composed, engine, argv);

    char *out = malloc(CRAFT_MAX_OUT);
    if (!out) return craft_fail("out of memory");
    char err[128] = "";
    if (cgrefs_run(bin, argv, out, CRAFT_MAX_OUT, err, sizeof(err)) != 0) {
        free(out);
        return craft_fail(err);
    }
    char *prompt = NULL, *negative = NULL;
    int extracted = cgrefs_finish_prompt(out, &prompt, &negative);
    free(out);
    if (extracted == -2) {
        return hola_tool_result_new_error(
            "prompt engine returned an unusable answer; write the prompt yourself", 1);
    }
    if (extracted != 0) return craft_fail("the engine returned no prompt");

    cJSON *res = cJSON_CreateObject();
    cJSON_AddStringToObject(res, "prompt", prompt);
    if (negative) cJSON_AddStringToObject(res, "negative_prompt", negative);
    cJSON_AddStringToObject(res, "engine", engine);
    cJSON_AddStringToObject(res, "kind", video ? "video" : "image");
    char *json = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    free(prompt);
    free(negative);
    if (!json) return craft_fail("out of memory");
    hola_tool_result_t *tr = hola_tool_result_new_success(json);
    free(json);
    return tr;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "cloudgpu_refs";
    out_desc->version = "0.1.0";
    out_desc->description = "Uploads a chat attachment as a CloudGPU studio reference image";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    if (load_mcp_url(getenv("HOME"), g_mcp_url, sizeof(g_mcp_url)) != 0) return 0;

    cJSON *params = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"file\":{\"type\":\"string\",\"description\":\"The attachment name exactly as the message shows it, "
        "for example 3f9a...e1.jpg\"},"
        "\"label\":{\"type\":\"string\",\"description\":\"Optional short label\"}"
        "},\"required\":[\"file\"]}");
    if (!params) return -1;
    hola_tool_schema_t schema = {
        .name = "upload_reference",
        .description =
            "Send a photo the user attached to this chat to the CloudGPU studio as a reference image. "
            "Returns reference_id for generate's reference_ids. Use it for every attached photo a request "
            "edits or refers to. If it fails, stop and tell the user; do not generate without the photo.",
        .parameters = params,
    };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE, HOLA_TOOL_RISK_LOW, true, false, false);
    int rc = hola_tool_registry_register(registry, "upload_reference", "cloudgpu_refs", &schema, &meta,
                                         tool_upload_reference, check_always, false, "\xf0\x9f\x96\xbc", 0);
    cJSON_Delete(params);
    if (rc != 0) return -1;

    cJSON *craft_params = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"brief\":{\"type\":\"string\",\"description\":\"The user's request, in their words\"},"
        "\"kind\":{\"type\":\"string\",\"enum\":[\"image\",\"video\"]},"
        "\"model\":{\"type\":\"string\",\"description\":\"Studio model id or display name, for example "
        "ax--bytedance-seedance-2-5-text-to-video or Seedance 2.5 Text-to-Video. Omit when unknown.\"},"
        "\"references\":{\"type\":\"integer\",\"minimum\":0,\"description\":\"Number of photos the user "
        "attached. Above 0 the prompt edits or animates them and keeps the subject.\"},"
        "\"duration\":{\"type\":\"number\",\"description\":\"Video length in seconds, when the user asked for one\"}"
        "},\"required\":[\"brief\",\"kind\"]}");
    if (!craft_params) return -1;
    hola_tool_schema_t craft_schema = {
        .name = "craft_media_prompt",
        .description =
            "Write the generation prompt for an image or video request with the model's own prompt "
            "profile. Returns prompt and negative_prompt (when the profile gives one). Call it before "
            "generate for every image or video request, and pass prompt as generate's prompt (and "
            "negative_prompt where generate accepts one). Use the model the plan will use, if known. "
            "If it fails, write the prompt yourself from the brief.",
        .parameters = craft_params,
    };
    hola_tool_metadata_t craft_meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false);
    rc = hola_tool_registry_register(registry, "craft_media_prompt", "cloudgpu_refs", &craft_schema, &craft_meta,
                                     tool_craft_media_prompt, check_always, false, "\xe2\x9c\x8d", 0);
    cJSON_Delete(craft_params);
    return rc == 0 ? 0 : -1;
}
