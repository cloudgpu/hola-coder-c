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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <libgen.h>

extern hola_provider_t *hola_bitnet_provider_create(const char *llama_server_path,
                                                    const char *model_path,
                                                    const char *host,
                                                    int port,
                                                    int n_threads,
                                                    int ctx_size,
                                                    int n_predict,
                                                    float temperature);

static int file_exists(const char *p) {
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int is_valid_gguf(const char *p) {
    if (!p) return 0;
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    char magic[4];
    size_t n = fread(magic, 1, 4, f);
    fclose(f);
    return n == 4 && memcmp(magic, "GGUF", 4) == 0;
}

static char *path_join(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    int need = (la > 0 && a[la-1] != '/');
    char *o = malloc(la + lb + need + 1);
    memcpy(o, a, la);
    if (need) o[la] = '/';
    memcpy(o + la + need, b, lb + 1);
    return o;
}

static char *find_server(void) {
    const char *env = getenv("BITNET_SERVER");
    if (env) return strdup(env);
    char self[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self)-1);
    if (n > 0) {
        self[n] = '\0';
        char *dir = strdup(self);
        char *d = dirname(dir);
        char *c = path_join(d, "../../BitNet/build/bin/llama-server");
        free(dir);
        if (file_exists(c)) return c;
        free(c);
    }
    if (file_exists("../../BitNet/build/bin/llama-server"))
        return strdup("../../BitNet/build/bin/llama-server");
    if (system("which llama-server >/dev/null 2>&1") == 0)
        return strdup("llama-server");
    return NULL;
}

static char *find_model(void) {
    const char *env = getenv("BITNET_MODEL");
    if (env) return strdup(env);
    const char *candidates[] = {
        "../../BitNet/models/BitNet-b1.58-2B-4T/ggml-model-i2_s.gguf",
        "../../BitNet/models/bitnet_b1_58-3B/ggml-model-i2_s.gguf",
        "../BitNet/models/BitNet-b1.58-2B-4T/ggml-model-i2_s.gguf",
    };
    for (size_t i = 0; i < sizeof(candidates)/sizeof(candidates[0]); i++) {
        if (is_valid_gguf(candidates[i])) return strdup(candidates[i]);
    }
    return NULL;
}

static hola_tool_result_t *tool_calculator(const char *name, const cJSON *args,
                                           const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, "a");
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(args, "b");
    const cJSON *op = cJSON_GetObjectItemCaseSensitive(args, "operation");
    if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b) || !cJSON_IsString(op))
        return hola_tool_result_new_error("Error: invalid arguments", 0);
    double r = 0;
    if (strcmp(op->valuestring, "add") == 0) r = a->valuedouble + b->valuedouble;
    else if (strcmp(op->valuestring, "subtract") == 0) r = a->valuedouble - b->valuedouble;
    else if (strcmp(op->valuestring, "multiply") == 0) r = a->valuedouble * b->valuedouble;
    else if (strcmp(op->valuestring, "divide") == 0) {
        if (b->valuedouble == 0) return hola_tool_result_new_error("Error: division by zero", 0);
        r = a->valuedouble / b->valuedouble;
    } else return hola_tool_result_new_error("Error: unknown operation", 0);
    char buf[256]; snprintf(buf, sizeof(buf), "%.6g", r); return hola_tool_result_new_success(buf);
}

static hola_tool_result_t *tool_datetime(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    time_t now = time(NULL);
    char *s = ctime(&now);
    if (s && s[strlen(s)-1] == '\n') s[strlen(s)-1] = '\0';
    return hola_tool_result_new_success(s ? s : "unknown");
}

static bool check_always(void) { return true; }

static void on_tool_start(const char *name, const char *args, void *ud) {
    (void)ud; fprintf(stderr, "-> %s(%s)\n", name, args);
}
static void on_tool_finish(const char *name, const hola_tool_result_t *result, void *ud) {
    (void)ud; fprintf(stderr, "<- %s: %s\n", name, result && result->content ? result->content : "");
}

int main(int argc, char **argv) {
    hola_tool_registry_init(&g_hola_registry);

    cJSON *cp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},\"operation\":{\"type\":\"string\",\"enum\":[\"add\",\"subtract\",\"multiply\",\"divide\"]}},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = {.name="calculator",.description="Basic arithmetic",.parameters=cp};
    int reg_rc = 0;
    reg_rc |= hola_tool_registry_register(&g_hola_registry,"calculator","math",&cs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_calculator,check_always,false,"🔢",0);
    cJSON_Delete(cp);

    cJSON *dp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ds = {.name="datetime",.description="Current date/time",.parameters=dp};
    reg_rc |= hola_tool_registry_register(&g_hola_registry,"datetime","utility",&ds,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_datetime,check_always,false,"🕒",0);
    cJSON_Delete(dp);

    if (reg_rc != 0) {
        fprintf(stderr, "Error: failed to register example tools\n");
        hola_tool_registry_destroy(&g_hola_registry);
        return 1;
    }

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_provider_t *provider = NULL;
    hola_provider_t *bitnet = NULL;
    const char *api_key = getenv("OPENAI_API_KEY");
    const char *base_url_env = getenv("OPENAI_BASE_URL");
    const char *ollama_base = getenv("OLLAMA_BASE_URL");

    bool use_openai_compat = (api_key != NULL) || (base_url_env != NULL) || (ollama_base != NULL);

    if (!use_openai_compat) {
        char *server = find_server();
        char *model = find_model();
        if (!server) {
            fprintf(stderr, "Error: llama-server not found. Set BITNET_SERVER or build BitNet.\n");
            hola_agent_config_free(cfg);
            hola_tool_registry_destroy(&g_hola_registry);
            return 1;
        }
        if (!model) {
            fprintf(stderr, "Error: No valid BitNet GGUF found. Set BITNET_MODEL.\n");
            free(server);
            hola_agent_config_free(cfg);
            hola_tool_registry_destroy(&g_hola_registry);
            return 1;
        }
        bitnet = hola_bitnet_provider_create(server, model, "127.0.0.1", 8081,
                                                getenv("BITNET_THREADS") ? atoi(getenv("BITNET_THREADS")) : 4,
                                                getenv("BITNET_CTX") ? atoi(getenv("BITNET_CTX")) : 2048,
                                                getenv("BITNET_N_PREDICT") ? atoi(getenv("BITNET_N_PREDICT")) : 2048,
                                                cfg->temperature);
        free(server); free(model);
        if (!bitnet) {
            fprintf(stderr, "Error: Failed to launch BitNet server.\n");
            hola_agent_config_free(cfg);
            hola_tool_registry_destroy(&g_hola_registry);
            return 1;
        }
        provider = bitnet;
        cfg->tools_enabled = false;
        free(cfg->model); cfg->model = strdup("local");
    } else {

        if (api_key) {
            free(cfg->api_key);
            cfg->api_key = strdup(api_key);
        } else {

            free(cfg->api_key);
            cfg->api_key = NULL;
        }

        const char *bu = base_url_env ? base_url_env : ollama_base;
        if (bu) {
            free(cfg->base_url);
            cfg->base_url = strdup(bu);
        }

        const char *m = getenv("HOLA_MODEL");
        if (!m) m = getenv("OPENAI_MODEL");
        if (!m) m = getenv("OLLAMA_MODEL");
        if (m) {
            free(cfg->model);
            cfg->model = strdup(m);
        }

        provider = hola_provider_create(cfg->provider_name, cfg->model,
                                          cfg->base_url, cfg->api_key, cfg->api_mode);
    }

    hola_session_db_t *db = hola_session_db_open("hola.db");
    hola_agent_t *agent = hola_agent_create(cfg, &g_hola_registry, provider, db);
    hola_agent_config_free(cfg);

    const char *prompt = argc > 1 ? argv[1] : "What is 123 + 456?";
    fprintf(stderr, "User: %s\n\n", prompt);

    hola_agent_callbacks_t cb = {
        .on_tool_start = on_tool_start,
        .on_tool_finish = on_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, prompt, &cb, NULL, &result);
    if (rc == 0) {
        printf("\nAssistant: %s\n", result ? result : "(no response)");
    } else {
        fprintf(stderr, "\nError: %s\n", result ? result : "Unknown error");
    }
    free(result);

    hola_agent_destroy(agent);
    if (bitnet) hola_provider_destroy(bitnet);
    else hola_provider_destroy(provider);
    hola_session_db_close(db);
    hola_tool_registry_destroy(&g_hola_registry);
    return rc;
}
