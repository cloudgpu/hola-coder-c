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
#include "laya_bridge.h"
#include "laya_default_model.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <pthread.h>
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef hola_laya_runtime_t *(*laya_create_fn)(const char *, char *, size_t);
typedef int (*laya_predict_fn)(hola_laya_runtime_t *, const char *, char **,
                               char *, size_t);
typedef void (*laya_free_result_fn)(char *);
typedef void (*laya_destroy_fn)(hola_laya_runtime_t *);

static void *g_bridge = NULL;
static hola_laya_runtime_t *g_runtime = NULL;
static laya_create_fn g_create = NULL;
static laya_predict_fn g_predict = NULL;
static laya_free_result_fn g_free_result = NULL;
static laya_destroy_fn g_destroy = NULL;

static bool check_always(void) { return true; }

#ifdef _WIN32
#define LAYA_LOCK()   ((void)0)
#define LAYA_UNLOCK() ((void)0)
#else
static pthread_mutex_t g_laya_lock = PTHREAD_MUTEX_INITIALIZER;
#define LAYA_LOCK()   pthread_mutex_lock(&g_laya_lock)
#define LAYA_UNLOCK() pthread_mutex_unlock(&g_laya_lock)
#endif

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc);

static void set_error(char *error, size_t error_size, const char *message) {
    if (!error || error_size == 0) return;
    const char *source = message ? message : "unknown Laya error";
    size_t length = strlen(source);
    if (length >= error_size) length = error_size - 1;
    memcpy(error, source, length);
    error[length] = '\0';
}

#ifdef _WIN32
static void *bridge_open(const char *path) {
    return (void *)LoadLibraryA(path);
}

static void *bridge_symbol(void *handle, const char *name) {
    return handle ? (void *)GetProcAddress((HMODULE)handle, name) : NULL;
}

static int default_bridge_path(char *out, size_t out_size) {
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
    if (n == 0 || n >= sizeof(exe)) return -1;
    exe[n] = '\0';
    char *slash = strrchr(exe, '\\');
    if (!slash) slash = strrchr(exe, '/');
    if (!slash) return -1;
    slash[1] = '\0';
    return snprintf(out, out_size, "%shola-laya.dll", exe) >= (int)out_size ? -1 : 0;
}
#else
static void *bridge_open(const char *path) {
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
}

static void *bridge_symbol(void *handle, const char *name) {
    return handle ? dlsym(handle, name) : NULL;
}

static int default_bridge_path(char *out, size_t out_size) {
    Dl_info info;

    const char *fname;
    if (dladdr((void *)&hola_plugin_register, &info) == 0 ||
        !(fname = info.dli_fname) || !*fname)
        return -1;
    char plugin_path[PATH_MAX];
    int n = snprintf(plugin_path, sizeof(plugin_path), "%s", fname);
    if (n < 0 || (size_t)n >= sizeof(plugin_path)) return -1;
    char *slash = strrchr(plugin_path, '/');
    if (!slash) return -1;
    *slash = '\0';
#ifdef __APPLE__
    n = snprintf(out, out_size, "%s/../bin/libhola-laya.dylib", plugin_path);
#else
    n = snprintf(out, out_size, "%s/../bin/libhola-laya.so", plugin_path);
#endif
    return n < 0 || (size_t)n >= out_size ? -1 : 0;
}
#endif

static int load_bridge(char *error, size_t error_size) {
    if (g_bridge) return 0;

    const char *override = getenv("HOLA_LAYA_LIBRARY");
    char path[PATH_MAX];
    path[0] = '\0';
    if (override && *override) {
        if (snprintf(path, sizeof(path), "%s", override) >= (int)sizeof(path)) {
            set_error(error, error_size, "HOLA_LAYA_LIBRARY path is too long");
            return -1;
        }
    } else if (default_bridge_path(path, sizeof(path)) != 0) {
#ifdef _WIN32
        snprintf(path, sizeof(path), "hola-laya.dll");
#elif defined(__APPLE__)
        snprintf(path, sizeof(path), "libhola-laya.dylib");
#else
        snprintf(path, sizeof(path), "libhola-laya.so");
#endif
    }

    g_bridge = bridge_open(path);
#ifdef _WIN32
    if (!g_bridge && (!override || !*override))
        g_bridge = bridge_open("libhola-laya.dll");
#else
    if (!g_bridge && (!override || !*override)) {
#ifdef __APPLE__
        g_bridge = bridge_open("libhola-laya.dylib");
#else
        g_bridge = bridge_open("libhola-laya.so");
#endif
    }
#endif
    if (!g_bridge) {
        char msg[PATH_MAX + 128];
        snprintf(msg, sizeof(msg), "cannot load Laya inference bridge: %s", path);
        set_error(error, error_size, msg);
        return -1;
    }

    g_create = (laya_create_fn)bridge_symbol(g_bridge, "hola_laya_create");
    g_predict = (laya_predict_fn)bridge_symbol(g_bridge, "hola_laya_predict");
    g_free_result = (laya_free_result_fn)bridge_symbol(g_bridge, "hola_laya_free_result");
    g_destroy = (laya_destroy_fn)bridge_symbol(g_bridge, "hola_laya_destroy");
    if (!g_create || !g_predict || !g_free_result || !g_destroy) {
        set_error(error, error_size, "Laya inference bridge has an incompatible C ABI");
        return -1;
    }
    return 0;
}

static int ensure_runtime(char *error, size_t error_size) {
    if (g_runtime) return 0;

    char model_dir[PATH_MAX];
    if (laya_default_model_prepare(model_dir, sizeof(model_dir), error, error_size) != 0)
        return -1;
    if (load_bridge(error, error_size) != 0)
        return -1;

    g_runtime = g_create(model_dir, error, error_size);
    return g_runtime ? 0 : -1;
}

static hola_tool_result_t *tool_laya_decide(const char *name,
                                             const cJSON *args,
                                             const char *task_id,
                                             void *userdata) {
    (void)name;
    (void)task_id;
    (void)userdata;

    const cJSON *request = args ? cJSON_GetObjectItemCaseSensitive(args, "request") : NULL;
    if (!request || (!cJSON_IsObject(request) && !cJSON_IsArray(request)))
        return hola_tool_result_new_error("request must be a Laya JSON object or array", 0);

    char *request_json = cJSON_PrintUnformatted(request);
    if (!request_json)
        return hola_tool_result_new_error("failed to encode Laya request", 0);

    char error[1024] = {0};
    LAYA_LOCK();
    if (ensure_runtime(error, sizeof(error)) != 0) {
        LAYA_UNLOCK();
        free(request_json);
        return hola_tool_result_new_error(error[0] ? error : "failed to initialize Laya runtime", 0);
    }

    char *result_json = NULL;
    int rc = g_predict(g_runtime, request_json, &result_json, error, sizeof(error));
    free(request_json);
    if (rc != 0 || !result_json) {
        LAYA_UNLOCK();
        return hola_tool_result_new_error(error[0] ? error : "Laya inference failed", 0);
    }

    hola_tool_result_t *result = hola_tool_result_new_success(result_json);
    g_free_result(result_json);
    LAYA_UNLOCK();
    return result;
}

static int g_prefetch_started = 0;

#ifdef _WIN32
static DWORD WINAPI prefetch_thread(LPVOID arg) {
    (void)arg;
    char dir[PATH_MAX], error[512] = {0};
    laya_default_model_prepare(dir, sizeof(dir), error, sizeof(error));
    return 0;
}

static void start_prefetch(void) {
    HANDLE h = CreateThread(NULL, 0, prefetch_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}
#else
static void *prefetch_thread(void *arg) {
    (void)arg;
    char dir[PATH_MAX], error[512] = {0};
    laya_default_model_prepare(dir, sizeof(dir), error, sizeof(error));
    return NULL;
}

static void start_prefetch(void) {
    pthread_t th;
    if (pthread_create(&th, NULL, prefetch_thread, NULL) == 0)
        pthread_detach(th);
}
#endif

static const char *laya_status(void) {
    if (laya_default_model_cached()) return "ready";
    if (g_prefetch_started) return "downloading model";
    return "model downloads on first use";
}

static int laya_decider(const char *request_json, char **result_json, void *userdata) {
    (void)userdata;
    if (!laya_default_model_cached()) {
        LAYA_LOCK();
        int start = !g_prefetch_started++;
        LAYA_UNLOCK();
        if (start) {
            fprintf(stderr,
                    "hola: downloading the small local decision model (~800 MB) in the "
                    "background\n");
            start_prefetch();
        }
        return -1;
    }

    char error[512] = {0};
    LAYA_LOCK();
    if (ensure_runtime(error, sizeof(error)) != 0) {
        LAYA_UNLOCK();
        return -1;
    }
    char *raw = NULL;
    int rc = g_predict(g_runtime, request_json, &raw, error, sizeof(error));
    if (rc != 0 || !raw) {
        LAYA_UNLOCK();
        return -1;
    }
    *result_json = strdup(raw);
    g_free_result(raw);
    LAYA_UNLOCK();
    return *result_json ? 0 : -1;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;

#ifdef _WIN32
    {
        char exe[MAX_PATH];
        DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
        if (n > 0 && n < sizeof(exe)) laya_default_model_set_anchor(exe);
    }
#else
    {
        Dl_info anchor;
        const char *anchor_name = NULL;
        if (dladdr((void *)&hola_plugin_register, &anchor) != 0)
            anchor_name = anchor.dli_fname;
        if (anchor_name && *anchor_name)
            laya_default_model_set_anchor(anchor_name);
    }
#endif

    out_desc->name = "laya";
    out_desc->version = "0.1.0";
    out_desc->description =
        "Local Laya typed-decision inference; model downloads lazily with Hola networking";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    const char *params_json =
        "{\"type\":\"object\",\"properties\":{"
        "\"request\":{"
        "\"description\":\"Native Laya request object, or an array of Laya requests, with state and typed questions\"}"
        "},\"required\":[\"request\"]}";
    cJSON *params = cJSON_Parse(params_json);
    if (!params) return -1;

    hola_tool_schema_t schema = {
        .name = "laya_decide",
        .description =
            "Run the small local Laya typed-decisions model for deterministic question/option scoring. "
            "The pinned model downloads to ~/.hola/laya/laya/models only on first use.",
        .parameters = params,
    };
    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false);

    int rc = hola_tool_registry_register(registry,
                                         "laya_decide",
                                         "laya",
                                         &schema,
                                         &meta,
                                         tool_laya_decide,
                                         check_always,
                                         false,
                                         "L",
                                         20000);
    cJSON_Delete(params);

    if (rc == 0) {
        hola_decision_set_provider(laya_decider, NULL);
        hola_decision_set_status(laya_status);
    }

    if (rc == 0 && getenv("HOLA_VERBOSE"))
        fprintf(stderr, "laya: registered local typed-decision inference tool\n");
    return rc;
}
