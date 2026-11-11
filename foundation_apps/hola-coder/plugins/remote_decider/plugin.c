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

#include "hola/hola.h"
#include "hola/http_transport.h"
#include "hola/profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>

#define DECISION_TIMEOUT_MS 10000L

#define DECISION_MAX_REQUEST (256 * 1024)

static bool check_always(void) { return true; }

typedef struct {
    char *url;
    char *model;
    char *api_key;
} decision_config_t;

static void config_free(decision_config_t *c) {
    free(c->url);
    free(c->model);
    free(c->api_key);
    memset(c, 0, sizeof(*c));
}

static char *endpoint_url(const char *base_url) {
    size_t len = strlen(base_url);
    while (len > 0 && base_url[len - 1] == '/') len--;
    const char *suffix = "/systemone";
    size_t slen = strlen(suffix);
    int have = len >= slen && strncmp(base_url + len - slen, suffix, slen) == 0;
    char *url = malloc(len + (have ? 0 : slen) + 1);
    if (!url) return NULL;
    memcpy(url, base_url, len);
    if (!have) memcpy(url + len, suffix, slen);
    url[len + (have ? 0 : slen)] = '\0';
    return url;
}

static int config_load(decision_config_t *out) {
    memset(out, 0, sizeof(*out));

    char *root = NULL;
    const char *env_root = getenv("HOLA_PROJECT_ROOT");
    if (env_root && *env_root) {
        root = strdup(env_root);
    } else {
        char detected[4096];
        if (hola_path_find_project_root(NULL, detected, sizeof(detected)) == 0)
            root = strdup(detected);
    }

    char *name = hola_profile_decision_name(root);
    hola_profile_t p;
    int load_rc = name ? hola_profile_load(name, root, &p) : -1;
    free(root);
    if (load_rc != 0) {
        fprintf(stderr, "remote-decider: profile \"%s\" not found in profiles.json\n", name ? name : "");
        free(name);
        return -1;
    }
    int rc = -1;
    if (p.base_url && p.model) {
        out->url = endpoint_url(p.base_url);
        out->model = strdup(p.model);
        out->api_key = p.api_key ? strdup(p.api_key) : NULL;
        if (out->url && out->model) rc = 0;
    } else {
        fprintf(stderr, "remote-decider: profile \"%s\" needs base_url and model\n", name);
    }
    free(name);
    hola_profile_free(&p);
    if (rc != 0) config_free(out);
    return rc;
}

typedef struct {
    char *data;
    size_t len;
} response_buf_t;

static size_t write_cb(void *contents, size_t size, size_t nmemb, void *userdata) {
    response_buf_t *buf = userdata;
    size_t add = size * nmemb;
    char *grown = realloc(buf->data, buf->len + add + 1);
    if (!grown) return 0;
    buf->data = grown;
    memcpy(buf->data + buf->len, contents, add);
    buf->len += add;
    buf->data[buf->len] = '\0';
    return add;
}

static CURL *g_curl;

static pthread_mutex_t g_post_lock = PTHREAD_MUTEX_INITIALIZER;
#define POST_LOCK()   pthread_mutex_lock(&g_post_lock)
#define POST_UNLOCK() pthread_mutex_unlock(&g_post_lock)

static char *decision_post(const decision_config_t *cfg, const char *request_json,
                           char *error, size_t error_size) {
    if (strlen(request_json) > DECISION_MAX_REQUEST) {
        snprintf(error, error_size, "decision request too large");
        return NULL;
    }

    cJSON *req = cJSON_Parse(request_json);
    if (!req) {
        snprintf(error, error_size, "decision request is not valid JSON");
        return NULL;
    }
    cJSON_AddStringToObject(req, "model", cfg->model);
    char *body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    if (!body) {
        snprintf(error, error_size, "failed to encode decision request");
        return NULL;
    }

    POST_LOCK();
    if (!g_curl) g_curl = curl_easy_init();
    CURL *curl = g_curl;
    if (!curl) {
        POST_UNLOCK();
        free(body);
        snprintf(error, error_size, "curl init failed");
        return NULL;
    }
    curl_easy_reset(curl);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (cfg->api_key && *cfg->api_key) {
        size_t n = strlen(cfg->api_key) + 32;
        char *auth = malloc(n);
        if (auth) {
            snprintf(auth, n, "Authorization: Bearer %s", cfg->api_key);
            headers = curl_slist_append(headers, auth);
            free(auth);
        }
    }

    response_buf_t buf = {0};
    curl_easy_setopt(curl, CURLOPT_URL, cfg->url);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, DECISION_TIMEOUT_MS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    POST_UNLOCK();
    free(body);

    if (res != CURLE_OK) {
        snprintf(error, error_size, "decision request failed: %s", curl_easy_strerror(res));
        free(buf.data);
        return NULL;
    }
    if (status < 200 || status >= 300) {
        snprintf(error, error_size, "decision endpoint returned HTTP %ld: %.200s",
                 status, buf.data ? buf.data : "");
        free(buf.data);
        return NULL;
    }
    if (!buf.data) {
        snprintf(error, error_size, "decision endpoint returned an empty body");
        return NULL;
    }
    return buf.data;
}

static decision_config_t g_cfg;
static int g_cfg_loaded;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define DEC_LOCK()   pthread_mutex_lock(&g_lock)
#define DEC_UNLOCK() pthread_mutex_unlock(&g_lock)

static int ensure_config(void) {
    DEC_LOCK();
    if (!g_cfg_loaded) g_cfg_loaded = config_load(&g_cfg) == 0 ? 1 : -1;
    int ok = g_cfg_loaded == 1;
    DEC_UNLOCK();
    return ok;
}

static int remote_decider(const char *request_json, char **result_json, void *userdata) {
    (void)userdata;
    if (!ensure_config()) return -1;
    char error[512] = {0};
    char *reply = decision_post(&g_cfg, request_json, error, sizeof(error));
    if (!reply) {
        if (getenv("HOLA_VERBOSE"))
            fprintf(stderr, "remote-decider: %s\n", error);
        return -1;
    }

    cJSON *root = cJSON_Parse(reply);
    const cJSON *item = cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root;
    int ok = cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(item, "answers"));
    cJSON_Delete(root);
    if (!ok) {
        if (getenv("HOLA_VERBOSE"))
            fprintf(stderr, "remote-decider: reply has no answers: %.200s\n", reply);
        free(reply);
        return -1;
    }
    *result_json = reply;
    return 0;
}

static char g_status_text[160];

static const char *remote_status(void) {
    return g_status_text;
}

static hola_tool_result_t *tool_remote_decide(const char *name, const cJSON *args,
                                              const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const cJSON *request = args ? cJSON_GetObjectItemCaseSensitive(args, "request") : NULL;
    if (!request || (!cJSON_IsObject(request) && !cJSON_IsArray(request)))
        return hola_tool_result_new_error("request must be a typed-decision JSON object or array", 0);
    if (!ensure_config())
        return hola_tool_result_new_error("decision profile not configured in profiles.json", 0);

    char *request_json = cJSON_PrintUnformatted(request);
    if (!request_json)
        return hola_tool_result_new_error("failed to encode decision request", 0);
    char error[512] = {0};
    char *reply = decision_post(&g_cfg, request_json, error, sizeof(error));
    free(request_json);
    if (!reply)
        return hola_tool_result_new_error(error[0] ? error : "decision request failed", 0);
    hola_tool_result_t *result = hola_tool_result_new_success(reply);
    free(reply);
    return result;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;

    out_desc->name = "remote-decider";
    out_desc->version = "0.1.0";
    out_desc->description =
        "Remote typed-decision provider (QwenCloud decision-model-preview), configured from profiles.json";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    const char *choice = getenv("HOLA_DECIDER");
    if (choice && (strcmp(choice, "laya") == 0 || strcmp(choice, "local") == 0 ||
                   strcmp(choice, "off") == 0))
        return 0;
    int required = choice && strcmp(choice, "remote") == 0;
    if (!ensure_config()) {
        if (required || getenv("HOLA_VERBOSE"))
            fprintf(stderr, "remote-decider: no usable decision profile; leaving the local decider in place\n");
        return 0;
    }

    const char *params_json =
        "{\"type\":\"object\",\"properties\":{"
        "\"request\":{"
        "\"description\":\"Typed-decision request object, or an array of them, with state and questions\"}"
        "},\"required\":[\"request\"]}";
    cJSON *params = cJSON_Parse(params_json);
    if (!params) return -1;

    hola_tool_schema_t schema = {
        .name = "remote_decide",
        .description =
            "Run the remote decision model (QwenCloud decision-model-preview) for question/option scoring. "
            "Endpoint and key come from the HOLA_DECISION_PROFILE profile in profiles.json (default qwen-decision).",
        .parameters = params,
    };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false);

    int rc = hola_tool_registry_register(registry, "remote_decide", "remote-decider",
                                         &schema, &meta, tool_remote_decide,
                                         check_always, false, "R", 20000);
    cJSON_Delete(params);
    if (rc != 0) return rc;

    snprintf(g_status_text, sizeof(g_status_text), "remote:%s", g_cfg.model);
    hola_decision_claim(remote_decider, NULL, remote_status);
    if (getenv("HOLA_VERBOSE"))
        fprintf(stderr, "remote-decider: registered remote typed-decision provider\n");
    return 0;
}
