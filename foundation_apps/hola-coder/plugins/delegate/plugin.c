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
#include "hola/subagent.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool check_always(void) { return true; }

#define META_DELEGATE \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_LOW, true, true, true)
#define META_DELEGATE_READ \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false)

static const char *json_str(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) && v->valuestring && *v->valuestring ? v->valuestring : NULL;
}

static unsigned json_uint(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) && v->valuedouble > 0 ? (unsigned)v->valuedouble : 0;
}

static void fill_request(const cJSON *args, hola_subagent_request_t *req,
                         const hola_agent_config_t *cfg) {
    memset(req, 0, sizeof(*req));
    req->task = json_str(args, "task");
    req->context = json_str(args, "context");
    req->profile = json_str(args, "worker");
    const char *mode = json_str(args, "mode");
    req->mode = hola_subagent_mode_parse(mode ? mode : (cfg ? cfg->delegate_default_mode : NULL));
    req->max_turns = json_uint(args, "max_turns");
    req->max_tokens = json_uint(args, "token_budget");
}

static hola_tool_result_t *tool_delegate(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const hola_subagent_parent_t *parent = hola_subagent_parent();
    if (!parent)
        return hola_tool_result_new_error("Error: delegation is not available in this session", 0);

    hola_subagent_request_t req;
    fill_request(args, &req, parent->cfg);
    if (!req.task)
        return hola_tool_result_new_error("Error: delegate requires a non-empty 'task'", 0);

    hola_subagent_result_t res;
    if (hola_subagent_run(parent, &req, &res) != 0) {
        char msg[512];
        snprintf(msg, sizeof(msg), "Error: delegate failed: %s", res.error ? res.error : "unknown");
        hola_subagent_result_free(&res);
        return hola_tool_result_new_error(msg, 0);
    }
    char *json = hola_subagent_result_to_json(&res);
    hola_tool_result_t *out = res.rc == 0
        ? hola_tool_result_new_success(json)
        : hola_tool_result_new_error(json, 0);
    free(json);
    hola_subagent_result_free(&res);
    return out;
}

typedef struct {
    hola_subagent_parent_t parent;
    hola_subagent_request_t req;
    hola_subagent_result_t res;
    int setup_rc;
} par_job_t;

static void *par_thread(void *arg) {
    par_job_t *j = (par_job_t *)arg;
    j->setup_rc = hola_subagent_run(&j->parent, &j->req, &j->res);
    return NULL;
}

static unsigned max_workers(void) {
    const char *s = getenv("HOLA_MAX_WORKERS");
    unsigned n = s ? (unsigned)atoi(s) : 0;
    return n ? n : 3;
}

static hola_tool_result_t *tool_delegate_parallel(const char *name, const cJSON *args,
                                                  const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const hola_subagent_parent_t *parent = hola_subagent_parent();
    if (!parent)
        return hola_tool_result_new_error("Error: delegation is not available in this session", 0);
    const cJSON *tasks = cJSON_GetObjectItemCaseSensitive(args, "tasks");
    if (!cJSON_IsArray(tasks) || cJSON_GetArraySize(tasks) == 0)
        return hola_tool_result_new_error("Error: delegate_parallel requires a non-empty 'tasks' array", 0);

    unsigned n = (unsigned)cJSON_GetArraySize(tasks), cap = max_workers();
    if (n > cap) {
        char msg[160];
        snprintf(msg, sizeof(msg), "Error: at most %u parallel workers (HOLA_MAX_WORKERS); got %u", cap, n);
        return hola_tool_result_new_error(msg, 0);
    }

    par_job_t *jobs = calloc(n, sizeof(*jobs));
    pthread_t *th = calloc(n, sizeof(*th));
    if (!jobs || !th) { free(jobs); free(th); return hola_tool_result_new_error("Error: out of memory", 0); }

    unsigned i = 0;
    const cJSON *t;
    cJSON_ArrayForEach(t, tasks) {
        jobs[i].parent = *parent;
        jobs[i].parent.callbacks = NULL;
        jobs[i].parent.userdata = NULL;
        fill_request(t, &jobs[i].req, parent->cfg);
        i++;
    }
    for (i = 0; i < n; i++) {
        if (!jobs[i].req.task) {
            jobs[i].setup_rc = -1;
            jobs[i].res.error = strdup("task is required");
            continue;
        }
        if (pthread_create(&th[i], NULL, par_thread, &jobs[i]) != 0) {
            jobs[i].setup_rc = -1;
            jobs[i].res.error = strdup("could not start worker thread");
            th[i] = 0;
        }
    }
    for (i = 0; i < n; i++) if (th[i]) pthread_join(th[i], NULL);

    cJSON *arr = cJSON_CreateArray();
    bool any_error = false;
    for (i = 0; i < n; i++) {
        char *js = hola_subagent_result_to_json(&jobs[i].res);
        cJSON *o = js ? cJSON_Parse(js) : NULL;
        free(js);
        if (!o) o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "index", i);
        if (jobs[i].req.task) cJSON_AddStringToObject(o, "task", jobs[i].req.task);
        if (jobs[i].setup_rc != 0 || jobs[i].res.rc != 0) any_error = true;
        cJSON_AddItemToArray(arr, o);
        hola_subagent_result_free(&jobs[i].res);
    }
    free(jobs);
    free(th);
    char *out = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    hola_tool_result_t *r = any_error ? hola_tool_result_new_error(out, 0)
                                      : hola_tool_result_new_success(out);
    free(out);
    return r;
}

static hola_tool_result_t *tool_delegate_review(const char *name, const cJSON *args,
                                                const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const hola_subagent_parent_t *parent = hola_subagent_parent();
    if (!parent || !parent->db)
        return hola_tool_result_new_error("Error: no session database available for review", 0);
    const char *sid = json_str(args, "session");
    if (!sid) return hola_tool_result_new_error("Error: delegate_review requires 'session'", 0);
    unsigned max_bytes = json_uint(args, "max_result_bytes");
    char *digest = hola_subagent_session_digest(parent->db, sid, max_bytes ? max_bytes : 1500);
    if (!digest) return hola_tool_result_new_error("Error: unknown worker session", 0);
    hola_tool_result_t *r = hola_tool_result_new_success(digest);
    free(digest);
    return r;
}

static void add_worker_enum(cJSON *props) {
    cJSON *w = cJSON_GetObjectItemCaseSensitive(props, "worker");
    const char *list = getenv("HOLA_WORKERS");
    if (!w || !list || !*list) return;
    cJSON *names = cJSON_CreateArray();
    char *copy = strdup(list), *save = NULL;
    for (char *tok = copy ? strtok_r(copy, ",", &save) : NULL; tok; tok = strtok_r(NULL, ",", &save))
        if (*tok) cJSON_AddItemToArray(names, cJSON_CreateString(tok));
    free(copy);
    cJSON_AddItemToObject(w, "enum", names);
}

static int reg(const char *name, const char *desc, const char *params_json,
               hola_tool_metadata_t meta, hola_tool_handler_fn handler,
               hola_tool_registry_t *registry) {
    cJSON *params = cJSON_Parse(params_json);
    if (!params) {
        fprintf(stderr, "Warning: bad schema for tool %s\n", name);
        return -1;
    }
    cJSON *props = cJSON_GetObjectItemCaseSensitive(params, "properties");
    add_worker_enum(props);
    cJSON *tasks = cJSON_GetObjectItemCaseSensitive(props, "tasks");
    cJSON *items = tasks ? cJSON_GetObjectItemCaseSensitive(tasks, "items") : NULL;
    if (items) add_worker_enum(cJSON_GetObjectItemCaseSensitive(items, "properties"));
    hola_tool_schema_t schema = { .name = (char *)name, .description = (char *)desc, .parameters = params };
    int rc = hola_tool_registry_register(registry, name, "delegate", &schema, &meta, handler,
                                         check_always, false, "\xe2\x87\xa2", 0);
    cJSON_Delete(params);
    return rc;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "delegate";
    out_desc->version = "0.1.0";
    out_desc->description = "Master/worker delegation: run sub-tasks on cheaper worker profiles";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    const char *workers = getenv("HOLA_WORKERS");
    const char *gate = getenv("HOLA_DELEGATE");
    if (!workers || !*workers || (gate && strcmp(gate, "0") == 0)) return 0;

    int rc = 0;
    rc |= reg("delegate",
        "Run a self-contained sub-task on a worker agent with the same tools and project but no "
        "access to this conversation. Returns status, report, files touched, session id and "
        "token usage. mode: edit (all tools), explore (read-only), test (read-only plus "
        "run_command).",
        "{\"type\":\"object\",\"properties\":{"
        "\"task\":{\"type\":\"string\",\"description\":\"The whole task: the user's requirements in their words, file paths and how to check the result\"},"
        "\"context\":{\"type\":\"string\",\"description\":\"What you already found: findings, constraints, snippets\"},"
        "\"worker\":{\"type\":\"string\",\"description\":\"Worker profile name; default is the first configured worker\"},"
        "\"mode\":{\"type\":\"string\",\"enum\":[\"edit\",\"explore\",\"test\"]}"
        "},\"required\":[\"task\"]}",
        META_DELEGATE, tool_delegate, registry);
    static char par_desc[256];
    snprintf(par_desc, sizeof(par_desc),
        "Run up to %u independent sub-tasks on workers at the same time; each item takes the "
        "fields of delegate. Returns the reports in order. The tasks must not touch the same "
        "files.", max_workers());
    rc |= reg("delegate_parallel", par_desc,
        "{\"type\":\"object\",\"properties\":{"
        "\"tasks\":{\"type\":\"array\",\"items\":{\"type\":\"object\",\"properties\":{"
        "\"task\":{\"type\":\"string\"},\"context\":{\"type\":\"string\"},\"worker\":{\"type\":\"string\"},"
        "\"mode\":{\"type\":\"string\",\"enum\":[\"edit\",\"explore\",\"test\"]}},\"required\":[\"task\"]}}"
        "},\"required\":[\"tasks\"]}",
        META_DELEGATE, tool_delegate_parallel, registry);
    rc |= reg("delegate_review",
        "Show a digest of a worker session (tool calls with arguments, truncated results, final "
        "report) to see what the worker actually did.",
        "{\"type\":\"object\",\"properties\":{"
        "\"session\":{\"type\":\"string\",\"description\":\"Worker session id from a delegate report\"},"
        "\"max_result_bytes\":{\"type\":\"integer\",\"description\":\"Truncate each tool result to this many bytes (default 1500)\"}"
        "},\"required\":[\"session\"]}",
        META_DELEGATE_READ, tool_delegate_review, registry);
    return rc == 0 ? 0 : -1;
}
