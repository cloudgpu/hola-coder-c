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

#include "hola/host_cloud.h"

#include "cJSON.h"

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_BODY (1024 * 1024)

typedef struct { char *data; size_t len; } buf_t;

static size_t on_body(char *p, size_t sz, size_t n, void *u) {
    buf_t *b = u;
    size_t add = sz * n;
    if (b->len + add > MAX_BODY) return 0;
    char *nd = realloc(b->data, b->len + add + 1);
    if (!nd) return 0;
    b->data = nd;
    memcpy(b->data + b->len, p, add);
    b->len += add;
    b->data[b->len] = '\0';
    return add;
}

static void set_err(char *err, size_t cap, const char *fmt, const char *a) {
    if (err && cap) snprintf(err, cap, fmt, a ? a : "");
}

long hola_cloud_http_json(const char *method, const char *url, const char *bearer, const cJSON *body, cJSON **resp, char *err, size_t errcap) {
    CURL *c = curl_easy_init();
    buf_t out = {0};
    struct curl_slist *hdrs = NULL;
    char *payload = body ? cJSON_PrintUnformatted(body) : NULL;
    long status = 0;
    if (resp) *resp = NULL;
    if (!c) { set_err(err, errcap, "could not start the network client%s", ""); cJSON_free(payload); return 0; }
    hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    if (bearer && *bearer) {
        char h[400];
        snprintf(h, sizeof h, "Authorization: Bearer %s", bearer);
        hdrs = curl_slist_append(hdrs, h);
    }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    if (payload) curl_easy_setopt(c, CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "hola-host/1");
    CURLcode rc = curl_easy_perform(c);
    if (rc != CURLE_OK) {
        set_err(err, errcap, "cannot reach CloudGPU (%s)", curl_easy_strerror(rc));
    } else {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        if (resp && out.data) *resp = cJSON_Parse(out.data);
    }
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    cJSON_free(payload);
    free(out.data);
    return status;
}

static const char *jstr(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static void copy(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%s", src ? src : ""); }

static void join_url(char *out, size_t cap, const char *base, const char *path) {
    size_t n = strlen(base);
    while (n && base[n - 1] == '/') n--;
    snprintf(out, cap, "%.*s%s", (int)n, base, path);
}

static const hola_cloud_env_t ENVS[] = {
    {"prod", "https://work.cloudgpu.io", "https://workspace.cloudgpu.io", "relay.cloudgpu.io:443", 1},
    {"staging", "https://work-staging.cloudgpu.io", "https://workspace-staging.cloudgpu.io", "relay-staging.cloudgpu.io:443", 1},
};

const hola_cloud_env_t *hola_cloud_env_find(const char *name) {
    for (size_t i = 0; name && i < sizeof ENVS / sizeof ENVS[0]; i++)
        if (strcmp(ENVS[i].name, name) == 0) return &ENVS[i];
    return NULL;
}

const hola_cloud_env_t *hola_cloud_env_default(void) {
    const hola_cloud_env_t *e = hola_cloud_env_find(getenv("HOLA_CLOUD_ENV"));
    if (!e) e = hola_cloud_env_find(HOLA_CLOUD_DEFAULT_ENV);
    return e ? e : &ENVS[0];
}

int hola_cloud_request_code(const char *base_url, const char *client_name, hola_cloud_code_t *out, char *err, size_t errcap) {
    char url[400];
    join_url(url, sizeof url, base_url && *base_url ? base_url : HOLA_CLOUD_DEFAULT_URL, "/api/device/code");
    cJSON *body = cJSON_CreateObject(), *resp = NULL;
    cJSON_AddStringToObject(body, "client_name", client_name && *client_name ? client_name : "Hola");
    long st = hola_cloud_http_json("POST", url, NULL, body, &resp, err, errcap);
    cJSON_Delete(body);
    int rc = -1;
    if (st == 200 && jstr(resp, "device_code") && jstr(resp, "user_code")) {
        memset(out, 0, sizeof *out);
        copy(out->device_code, sizeof out->device_code, jstr(resp, "device_code"));
        copy(out->user_code, sizeof out->user_code, jstr(resp, "user_code"));
        copy(out->verification_uri, sizeof out->verification_uri, jstr(resp, "verification_uri"));
        copy(out->verification_uri_complete, sizeof out->verification_uri_complete, jstr(resp, "verification_uri_complete"));
        const cJSON *e = cJSON_GetObjectItemCaseSensitive(resp, "expires_in"), *i = cJSON_GetObjectItemCaseSensitive(resp, "interval");
        out->expires_in = cJSON_IsNumber(e) ? (int)e->valuedouble : 600;
        out->interval = cJSON_IsNumber(i) && i->valuedouble >= 1 ? (int)i->valuedouble : 3;
        rc = 0;
    } else if (st != 0) {
        char m[64];
        snprintf(m, sizeof m, "%ld", st);
        set_err(err, errcap, "CloudGPU refused the request (HTTP %s)", m);
    }
    cJSON_Delete(resp);
    return rc;
}

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

int hola_cloud_wait_for_token(const char *base_url, const hola_cloud_code_t *code, hola_cloud_creds_t *out,
                              int (*should_abort)(void *), void *user, char *err, size_t errcap) {
    char url[400];
    const char *base = base_url && *base_url ? base_url : HOLA_CLOUD_DEFAULT_URL;
    join_url(url, sizeof url, base, "/api/device/token");
    time_t deadline = time(NULL) + (code->expires_in > 0 ? code->expires_in : 600);
    int interval = code->interval > 0 ? code->interval : 3;
    while (time(NULL) < deadline) {
        for (int ms = 0; ms < interval * 1000; ms += 100) {
            if (should_abort && should_abort(user)) { set_err(err, errcap, "cancelled%s", ""); return -1; }
            sleep_ms(100);
        }
        cJSON *body = cJSON_CreateObject(), *resp = NULL;
        cJSON_AddStringToObject(body, "device_code", code->device_code);
        char e2[160] = "";
        long st = hola_cloud_http_json("POST", url, NULL, body, &resp, e2, sizeof e2);
        cJSON_Delete(body);
        if (st == 200 && jstr(resp, "access_token")) {
            memset(out, 0, sizeof *out);
            out->relay_tls = -1;
            copy(out->base_url, sizeof out->base_url, base);
            copy(out->token, sizeof out->token, jstr(resp, "access_token"));
            copy(out->email, sizeof out->email, jstr(resp, "email"));
            copy(out->api_base, sizeof out->api_base, jstr(resp, "api_base"));
            cJSON_Delete(resp);
            return 0;
        }
        const char *e = jstr(resp, "error");
        if (st == 400 && e && strcmp(e, "authorization_pending") == 0) { cJSON_Delete(resp); continue; }
        if (st == 429 || (e && strcmp(e, "slow_down") == 0)) { interval += 2; cJSON_Delete(resp); continue; }
        if (st == 0) { cJSON_Delete(resp); continue; }
        if (e && strcmp(e, "access_denied") == 0) set_err(err, errcap, "the sign-in was cancelled in the browser%s", "");
        else set_err(err, errcap, "the sign-in code expired; run the command again%s", "");
        cJSON_Delete(resp);
        return -1;
    }
    set_err(err, errcap, "the sign-in code expired; run the command again%s", "");
    return -1;
}

int hola_cloud_register_host(const hola_cloud_creds_t *creds, const char *server_id, const char *public_key_b64,
                             const char *name, const char *relay_endpoint, int relay_tls, char *err, size_t errcap) {
    char url[400];
    join_url(url, sizeof url, creds->base_url[0] ? creds->base_url : HOLA_CLOUD_DEFAULT_URL, "/api/hosts");
    cJSON *body = cJSON_CreateObject(), *relay = cJSON_AddObjectToObject(body, "relay"), *resp = NULL;
    cJSON_AddStringToObject(body, "server_id", server_id);
    cJSON_AddStringToObject(body, "public_key", public_key_b64);
    cJSON_AddStringToObject(body, "name", name ? name : "");
    cJSON_AddStringToObject(relay, "endpoint", relay_endpoint);
    cJSON_AddBoolToObject(relay, "useTls", relay_tls);
    long st = hola_cloud_http_json("POST", url, creds->token, body, &resp, err, errcap);
    cJSON_Delete(body);
    cJSON_Delete(resp);
    if (st == 201 || st == 200) return 0;
    if (st == 401) set_err(err, errcap, "the CloudGPU sign-in is no longer valid; sign in again%s", "");
    else if (st != 0) { char m[32]; snprintf(m, sizeof m, "%ld", st); set_err(err, errcap, "CloudGPU refused the host (HTTP %s)", m); }
    return -1;
}

static void creds_path(const char *dir, char *out, size_t cap) { snprintf(out, cap, "%s/cloudgpu.json", dir); }

int hola_cloud_creds_load(const char *dir, hola_cloud_creds_t *out) {
    char path[1200];
    creds_path(dir, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    cJSON *j = cJSON_Parse(buf);
    int rc = -1;
    if (j && jstr(j, "token") && jstr(j, "base_url")) {
        memset(out, 0, sizeof *out);
        copy(out->base_url, sizeof out->base_url, jstr(j, "base_url"));
        copy(out->token, sizeof out->token, jstr(j, "token"));
        copy(out->email, sizeof out->email, jstr(j, "email"));
        copy(out->api_base, sizeof out->api_base, jstr(j, "api_base"));
        copy(out->env, sizeof out->env, jstr(j, "env"));
        copy(out->app_url, sizeof out->app_url, jstr(j, "app_url"));
        copy(out->relay, sizeof out->relay, jstr(j, "relay"));
        const cJSON *tls = cJSON_GetObjectItemCaseSensitive(j, "relay_tls");
        out->relay_tls = cJSON_IsNumber(tls) ? (int)tls->valuedouble : -1;
        rc = 0;
    }
    cJSON_Delete(j);
    return rc;
}

int hola_cloud_creds_save(const char *dir, const hola_cloud_creds_t *c) {
    char path[1200], tmp[1210];
    creds_path(dir, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "base_url", c->base_url);
    cJSON_AddStringToObject(j, "token", c->token);
    cJSON_AddStringToObject(j, "email", c->email);
    cJSON_AddStringToObject(j, "api_base", c->api_base);
    cJSON_AddStringToObject(j, "env", c->env);
    cJSON_AddStringToObject(j, "app_url", c->app_url);
    cJSON_AddStringToObject(j, "relay", c->relay);
    cJSON_AddNumberToObject(j, "relay_tls", c->relay_tls);
    char *text = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!text) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text);
    if (fd >= 0 && close(fd) != 0) ok = 0;
    cJSON_free(text);
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    chmod(path, 0600);
    return 0;
}

int hola_cloud_creds_clear(const char *dir) {
    char path[1200];
    creds_path(dir, path, sizeof path);
    return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
}
