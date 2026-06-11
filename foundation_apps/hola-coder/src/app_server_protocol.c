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

#include "app_server_protocol.h"
#include "hola/base64.h"
#include "hola/message.h"
#include "hola/strbuf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static cJSON *dup_id(const cJSON *id) {
    return id ? cJSON_Duplicate(id, 1) : cJSON_CreateNull();
}

int hola_app_request_parse(const char *line, hola_app_request_t *out,
                           char *err, size_t err_len) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!line) {
        if (err && err_len) snprintf(err, err_len, "empty request");
        return -1;
    }
    cJSON *root = cJSON_Parse(line);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        if (err && err_len) snprintf(err, err_len, "invalid JSON request");
        return -1;
    }
    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    if (!cJSON_IsString(method) || !method->valuestring || !*method->valuestring) {
        cJSON_Delete(root);
        if (err && err_len) snprintf(err, err_len, "request method must be a string");
        return -1;
    }
    cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");
    if (params && !cJSON_IsObject(params) && !cJSON_IsNull(params)) {
        cJSON_Delete(root);
        if (err && err_len) snprintf(err, err_len, "params must be an object or null");
        return -1;
    }

    out->root = root;
    out->id = cJSON_GetObjectItemCaseSensitive(root, "id");
    out->method = method->valuestring;
    out->params = cJSON_IsNull(params) ? NULL : params;
    return 0;
}

void hola_app_request_clear(hola_app_request_t *req) {
    if (!req) return;
    cJSON_Delete(req->root);
    memset(req, 0, sizeof(*req));
}

cJSON *hola_app_rpc_result(const cJSON *id, cJSON *result) {
    cJSON *root = cJSON_CreateObject();
    if (!root) { cJSON_Delete(result); return NULL; }
    cJSON_AddItemToObject(root, "id", dup_id(id));
    cJSON_AddItemToObject(root, "result", result ? result : cJSON_CreateObject());
    return root;
}

cJSON *hola_app_rpc_error(const cJSON *id, int code, const char *message) {
    cJSON *root = cJSON_CreateObject();
    cJSON *error = cJSON_CreateObject();
    if (!root || !error) {
        cJSON_Delete(root);
        cJSON_Delete(error);
        return NULL;
    }
    cJSON_AddItemToObject(root, "id", dup_id(id));
    cJSON_AddNumberToObject(error, "code", code);
    cJSON_AddStringToObject(error, "message", message ? message : "error");
    cJSON_AddItemToObject(root, "error", error);
    return root;
}

cJSON *hola_app_notification(const char *method, cJSON *params) {
    cJSON *root = cJSON_CreateObject();
    if (!root) { cJSON_Delete(params); return NULL; }
    cJSON_AddStringToObject(root, "method", method ? method : "");
    cJSON_AddItemToObject(root, "params", params ? params : cJSON_CreateObject());
    return root;
}

cJSON *hola_app_token_usage_params(const char *thread_id, unsigned input,
                                   unsigned long cached_total, unsigned output,
                                   unsigned last_in, unsigned last_cached,
                                   unsigned last_out, unsigned context_window,
                                   unsigned calls) {
    cJSON *params = cJSON_CreateObject();
    cJSON *usage = cJSON_CreateObject();
    cJSON *total = cJSON_CreateObject();
    cJSON *last = cJSON_CreateObject();
    if (!params || !usage || !total || !last) {
        cJSON_Delete(params);
        cJSON_Delete(usage);
        cJSON_Delete(total);
        cJSON_Delete(last);
        return NULL;
    }
    cJSON_AddStringToObject(params, "threadId", thread_id ? thread_id : "");

    cJSON_AddNumberToObject(total, "inputTokens", input);
    cJSON_AddNumberToObject(total, "cachedInputTokens", (double)cached_total);
    cJSON_AddNumberToObject(total, "outputTokens", output);
    cJSON_AddNumberToObject(total, "totalTokens", input + output);
    cJSON_AddItemToObject(usage, "total", total);
    cJSON_AddNumberToObject(last, "inputTokens", last_in);
    cJSON_AddNumberToObject(last, "cachedInputTokens", last_cached);
    cJSON_AddNumberToObject(last, "outputTokens", last_out);
    cJSON_AddNumberToObject(last, "totalTokens", last_in + last_out);
    cJSON_AddItemToObject(usage, "last", last);
    cJSON_AddNumberToObject(usage, "modelContextWindow", context_window);
    cJSON_AddNumberToObject(usage, "providerCalls", calls);
    cJSON_AddItemToObject(params, "tokenUsage", usage);
    return params;
}

const char *hola_app_param_string(const cJSON *params, const char *name) {
    if (!params || !name) return NULL;
    cJSON *v = cJSON_GetObjectItemCaseSensitive(params, name);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

int hola_app_param_bool(const cJSON *params, const char *name, int fallback) {
    if (!params || !name) return fallback;
    cJSON *v = cJSON_GetObjectItemCaseSensitive(params, name);
    if (cJSON_IsTrue(v)) return 1;
    if (cJSON_IsFalse(v)) return 0;
    return fallback;
}

char *hola_app_extract_input_text(const cJSON *params) {
    if (!params) return NULL;
    cJSON *input = cJSON_GetObjectItemCaseSensitive(params, "input");
    if (!cJSON_IsArray(input)) return NULL;

    hola_sb_t out;
    hola_sb_init(&out);
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, input) {
        if (!cJSON_IsObject(item)) continue;
        const char *type = hola_app_param_string(item, "type");
        if (type && strcmp(type, "text") == 0) {
            const char *text = hola_app_param_string(item, "text");
            if (text && *text) {
                if (out.len && hola_sb_add(&out, "\n") != 0) goto oom;
                if (hola_sb_add(&out, text) != 0) goto oom;
            }
        } else if (type && strcmp(type, "skill") == 0) {
            const char *name = hola_app_param_string(item, "name");
            const char *path = hola_app_param_string(item, "path");
            if (out.len && hola_sb_add(&out, "\n") != 0) goto oom;
            if (hola_sb_add(&out, "[skill: ") != 0) goto oom;
            if (hola_sb_add(&out, name ? name : "unnamed") != 0) goto oom;
            if (path && *path) {
                if (hola_sb_add(&out, " (") != 0) goto oom;
                if (hola_sb_add(&out, path) != 0) goto oom;
                if (hola_sb_add(&out, ")") != 0) goto oom;
            }
            if (hola_sb_add(&out, "]") != 0) goto oom;
        } else if (type && (strcmp(type, "image") == 0 ||
                            strcmp(type, "localImage") == 0 ||
                            strcmp(type, "imageReference") == 0)) {

            const char *path = hola_app_param_string(item, "path");
            const char *url = hola_app_param_string(item, "url");
            const char *note = NULL;
            char *name = NULL;
            if (strcmp(type, "localImage") == 0 && path && *path) {
                const char *slash = strrchr(path, '/');
                name = strdup(slash && slash[1] ? slash + 1 : path);
                if (!name) goto oom;
            } else if (strcmp(type, "image") == 0 && url && strncmp(url, "data:", 5) == 0) {
                name = strdup("pasted image");
                if (!name) goto oom;
            } else if (url && (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0)) {
                note = "[image not loaded: remote URLs are not fetched]";
            } else {
                note = "[image not loaded: only data: URLs and local files are read]";
            }
            if (out.len && hola_sb_add(&out, "\n") != 0) { free(name); goto oom; }
            if (name) {
                int rc = hola_sb_add(&out, "[image attached: ") != 0 || hola_sb_add(&out, name) != 0 ||
                         hola_sb_add(&out, "]") != 0;
                free(name);
                if (rc) goto oom;
            } else if (hola_sb_add(&out, note) != 0) {
                goto oom;
            }
        }
    }

    return hola_sb_take(&out);
oom:
    hola_sb_free(&out);
    return NULL;
}

static void set_err(char *err, size_t err_len, const char *msg) {
    if (err && err_len) snprintf(err, err_len, "%s", msg);
}

static int attach_local_image(hola_message_t *msg, const char *path, char *err, size_t err_len) {
    if (path[0] != '/') {
        set_err(err, err_len, "localImage path must be absolute");
        return -1;
    }
    char *mime = NULL, *b64 = NULL;
    char load_err[256];
    if (hola_image_load_file(path, &mime, &b64, load_err, sizeof(load_err)) != 0) {
        set_err(err, err_len, load_err[0] ? load_err : "localImage cannot be read");
        free(mime);
        free(b64);
        return -1;
    }
    int rc = hola_message_add_image(msg, mime, b64);
    free(mime);
    free(b64);
    if (rc != 0) {
        set_err(err, err_len, "image refused: at most 8 images per message");
        return -1;
    }
    return 0;
}

int hola_app_extract_input_images(const cJSON *params, hola_message_t *msg,
                                  char *err, size_t err_len) {
    if (!params || !msg) return 0;
    cJSON *input = cJSON_GetObjectItemCaseSensitive(params, "input");
    if (!cJSON_IsArray(input)) return 0;

    cJSON *item = NULL;
    cJSON_ArrayForEach(item, input) {
        if (!cJSON_IsObject(item)) continue;
        const char *type = hola_app_param_string(item, "type");
        if (!type) continue;
        if (strcmp(type, "image") == 0) {
            const char *url = hola_app_param_string(item, "url");
            if (!url || strncmp(url, "data:", 5) != 0) continue;
            const char *semi = strstr(url + 5, ";base64,");
            if (!semi) {
                set_err(err, err_len, "image must be a base64 data: URL");
                return -1;
            }
            size_t mime_len = (size_t)(semi - (url + 5));
            char *mime = malloc(mime_len + 1);
            if (!mime) {
                set_err(err, err_len, "out of memory");
                return -1;
            }
            memcpy(mime, url + 5, mime_len);
            mime[mime_len] = '\0';
            int rc = hola_message_add_image(msg, mime, semi + 8);
            free(mime);
            if (rc != 0) {
                set_err(err, err_len, "image refused: allowed are png, jpeg, gif or webp, "
                                      "at most 8 per message, base64 up to 8 MiB");
                return -1;
            }
        } else if (strcmp(type, "localImage") == 0) {
            const char *path = hola_app_param_string(item, "path");
            if (!path || !*path) {
                set_err(err, err_len, "localImage needs a path");
                return -1;
            }
            if (attach_local_image(msg, path, err, err_len) != 0) return -1;
        }
    }
    return 0;
}
