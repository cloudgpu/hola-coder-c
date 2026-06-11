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

#include "laya_model.h"
#include "hola/hola_dir.h"
#include "hola/fs.h"
#include "hola/http_transport.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void set_error(char *error, size_t error_size, const char *fmt, ...) {
    if (!error || error_size == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error, error_size, fmt, ap);
    va_end(ap);
}

static int is_nonempty_file(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static int safe_relative_path(const char *path) {
    if (!path || !*path || path[0] == '/' || path[0] == '\\') return 0;
    if (strchr(path, '\\') || strchr(path, ':')) return 0;

    const char *segment = path;
    for (const char *p = path;; p++) {
        if (*p != '/' && *p != '\0') continue;
        size_t n = (size_t)(p - segment);
        if (n == 0 || (n == 1 && segment[0] == '.') ||
            (n == 2 && segment[0] == '.' && segment[1] == '.'))
            return 0;
        if (*p == '\0') break;
        segment = p + 1;
    }
    return 1;
}

static int http_url(const char *url) {
    return url && (strncmp(url, "https://", 8) == 0 ||
                   strncmp(url, "http://", 7) == 0);
}

int laya_model_dir(char *out, size_t out_size) {
    if (!out || out_size == 0) return -1;
    const char *home = hola_home_dir();
    if (!home || !*home) return -1;

    int n = snprintf(out, out_size, "%s/.hola/laya/laya/models", home);
    if (n < 0 || (size_t)n >= out_size) return -1;
    return 0;
}

static size_t write_file_cb(void *contents, size_t size, size_t nmemb, void *userdata) {
    FILE *f = (FILE *)userdata;
    if (!f || size == 0 || nmemb == 0) return 0;
    size_t written = fwrite(contents, size, nmemb, f);
    return written * size;
}

static int parent_dir(char *out, size_t out_size, const char *path) {
    if (!out || out_size == 0 || !path) return -1;
    int n = snprintf(out, out_size, "%s", path);
    if (n < 0 || (size_t)n >= out_size) return -1;
    char *slash = strrchr(out, '/');
    if (!slash || slash == out) return -1;
    *slash = '\0';
    return 0;
}

int laya_model_ensure_file(const char *url,
                           const char *relative_path,
                           char *out_path,
                           size_t out_path_size,
                           char *error,
                           size_t error_size) {
    if (error && error_size) error[0] = '\0';

    if (!http_url(url)) {
        set_error(error, error_size, "Laya model URL must use http:// or https://");
        return -1;
    }
    if (!safe_relative_path(relative_path)) {
        set_error(error, error_size, "unsafe Laya model relative path: %s",
                  relative_path ? relative_path : "(null)");
        return -1;
    }

    char root[PATH_MAX];
    if (laya_model_dir(root, sizeof(root)) != 0) {
        set_error(error, error_size, "cannot resolve ~/.hola/laya/laya/models");
        return -1;
    }
    if (hola_fs_mkdir_p(root, 0755) != 0) {
        set_error(error, error_size, "cannot create Laya model directory %s: %s",
                  root, strerror(errno));
        return -1;
    }

    char target[PATH_MAX];
    int n = snprintf(target, sizeof(target), "%s/%s", root, relative_path);
    if (n < 0 || (size_t)n >= sizeof(target)) {
        set_error(error, error_size, "Laya model path is too long");
        return -1;
    }

    char parent[PATH_MAX];
    if (parent_dir(parent, sizeof(parent), target) != 0 || hola_fs_mkdir_p(parent, 0755) != 0) {
        set_error(error, error_size, "cannot create parent directory for %s: %s",
                  target, strerror(errno));
        return -1;
    }

    if (is_nonempty_file(target)) {
        if (out_path && out_path_size) {
            n = snprintf(out_path, out_path_size, "%s", target);
            if (n < 0 || (size_t)n >= out_path_size) {
                set_error(error, error_size, "output path buffer is too small");
                return -1;
            }
        }
        return 0;
    }

    char part[PATH_MAX];
    n = snprintf(part, sizeof(part), "%s.part.%ld", target, (long)getpid());
    if (n < 0 || (size_t)n >= sizeof(part)) {
        set_error(error, error_size, "temporary Laya model path is too long");
        return -1;
    }

    FILE *f = fopen(part, "wb");
    if (!f) {
        set_error(error, error_size, "cannot open %s for download: %s", part, strerror(errno));
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(f);
        remove(part);
        set_error(error, error_size, "cannot initialize Hola HTTP transport");
        return -1;
    }

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "User-Agent: hola-coder/laya-model-cache");

    CURLcode rc = CURLE_OK;
#define SETOPT(opt, value) do { \
        if (rc == CURLE_OK) rc = curl_easy_setopt(curl, (opt), (value)); \
    } while (0)
    SETOPT(CURLOPT_URL, url);
    SETOPT(CURLOPT_HTTPHEADER, headers);
    SETOPT(CURLOPT_WRITEFUNCTION, write_file_cb);
    SETOPT(CURLOPT_WRITEDATA, f);
    SETOPT(CURLOPT_CONNECTTIMEOUT, 30L);
    SETOPT(CURLOPT_LOW_SPEED_TIME, 60L);
    SETOPT(CURLOPT_LOW_SPEED_LIMIT, 1024L);
#ifndef HOLA_HTTP_WINHTTP

    SETOPT(CURLOPT_FOLLOWLOCATION, 1L);
#endif
#undef SETOPT

    if (rc == CURLE_OK) rc = curl_easy_perform(curl);

    long status = 0;
    if (rc == CURLE_OK) rc = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    int flush_failed = fflush(f) != 0;
    int close_failed = fclose(f) != 0;
    f = NULL;

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        remove(part);
        set_error(error, error_size, "Laya model download failed: %s",
                  curl_easy_strerror(rc));
        return -1;
    }
    if (status < 200 || status >= 300) {
        remove(part);
        set_error(error, error_size, "Laya model download returned HTTP %ld", status);
        return -1;
    }
    if (flush_failed || close_failed || !is_nonempty_file(part)) {
        remove(part);
        set_error(error, error_size, "downloaded Laya model asset is empty or incomplete");
        return -1;
    }

    if (rename(part, target) != 0) {

        if (is_nonempty_file(target)) {
            remove(part);
        } else {
            int saved = errno;
            remove(part);
            set_error(error, error_size, "cannot move Laya model asset into cache: %s",
                      strerror(saved));
            return -1;
        }
    }

    if (out_path && out_path_size) {
        n = snprintf(out_path, out_path_size, "%s", target);
        if (n < 0 || (size_t)n >= out_path_size) {
            set_error(error, error_size, "output path buffer is too small");
            return -1;
        }
    }
    return 0;
}

int laya_model_prepare_mirrored(const laya_model_file_t *files,
                                size_t file_count,
                                const char *mirror_base,
                                char *error,
                                size_t error_size) {
    if (error && error_size) error[0] = '\0';
    if ((!files && file_count) || file_count == 0) {
        set_error(error, error_size, "Laya model manifest is empty");
        return -1;
    }

    int mirror_noted = 0;
    for (size_t i = 0; i < file_count; i++) {
        char root[PATH_MAX], target[PATH_MAX];
        if (laya_model_dir(root, sizeof(root)) != 0) {
            set_error(error, error_size, "cannot resolve Laya model directory");
            return -1;
        }
        const char *rel = files[i].relative_path ? files[i].relative_path : "";
        int n = snprintf(target, sizeof(target), "%s/%s", root, rel);
        int cached = n >= 0 && (size_t)n < sizeof(target) && is_nonempty_file(target);
        if (cached) continue;

        fprintf(stderr, "hola-coder: downloading Laya model asset %s\n",
                rel[0] ? rel : "(unknown)");

        if (mirror_base && *mirror_base && safe_relative_path(rel)) {
            char flat[PATH_MAX], url[PATH_MAX * 2];
            size_t k = 0;
            for (const char *p = rel; *p && k + 3 < sizeof(flat); p++) {
                if (*p == '/') { flat[k++] = '_'; flat[k++] = '_'; }
                else flat[k++] = *p;
            }
            flat[k] = '\0';
            snprintf(url, sizeof(url), "%s%s", mirror_base, flat);
            if (laya_model_ensure_file(url, rel, NULL, 0, error, error_size) == 0)
                continue;
            if (!mirror_noted) {
                fprintf(stderr, "hola-coder: model mirror unavailable, using Hugging Face\n");
                mirror_noted = 1;
            }
        }

        if (laya_model_ensure_file(files[i].url, rel, NULL, 0, error, error_size) != 0)
            return -1;
    }
    return 0;
}

int laya_model_prepare(const laya_model_file_t *files,
                       size_t file_count,
                       char *error,
                       size_t error_size) {
    return laya_model_prepare_mirrored(files, file_count, NULL, error, error_size);
}

int laya_model_cached_in(const char *root,
                         const laya_model_file_t *files,
                         size_t file_count) {
    if (!root || !*root || !files || file_count == 0) return 0;
    char target[PATH_MAX];
    for (size_t i = 0; i < file_count; i++) {
        int n = snprintf(target, sizeof(target), "%s/%s", root,
                         files[i].relative_path ? files[i].relative_path : "");
        if (n < 0 || (size_t)n >= sizeof(target) || !is_nonempty_file(target))
            return 0;
    }
    return 1;
}

int laya_model_cached(const laya_model_file_t *files, size_t file_count) {
    char root[PATH_MAX];
    if (laya_model_dir(root, sizeof(root)) != 0) return 0;
    return laya_model_cached_in(root, files, file_count);
}
