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

#include "app_server.h"
#include "app_server_model.h"
#include "app_server_protocol.h"

#include "hola/message.h"
#include "hola/user_input.h"
#include "hola/decision.h"
#include "hola/profile.h"
#include "hola/task_planner.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef HOLA_CODER_VERSION
#define HOLA_CODER_VERSION "dev"
#endif

enum {
    JSONRPC_PARSE_ERROR = -32700,
    JSONRPC_INVALID_REQUEST = -32600,
    JSONRPC_METHOD_NOT_FOUND = -32601,
    JSONRPC_INVALID_PARAMS = -32602,
    JSONRPC_INTERNAL_ERROR = -32603
};

typedef struct pending_approval {
    uint64_t id;
    bool done;
    bool allow;
    pthread_cond_t cond;
    struct pending_approval *next;
} pending_approval_t;

typedef struct pending_user_input {
    uint64_t id;
    bool done;
    bool cancelled;
    char *answers_json;
    hola_app_thread_t *thread;
    pthread_cond_t cond;
    struct pending_user_input *next;
} pending_user_input_t;

typedef struct hola_app_server {
    hola_app_model_t model;
    const hola_skills_t *skills;
    pthread_mutex_t write_lock;
    pthread_mutex_t state_lock;
    pthread_cond_t workers_done;
    pending_approval_t *approvals;
    pending_user_input_t *user_inputs;
    uint64_t sequence;
    FILE *out;
    unsigned active_workers;
    bool shutting_down;
} hola_app_server_t;

typedef struct turn_worker {
    hola_app_server_t *server;
    hola_app_thread_t *thread;
    char *turn_id;
    char *input;
    hola_message_t *images;
    char *assistant_item_id;
    char *reasoning_item_id;
    char *tool_item_id;
    char *tool_name;
    char *tool_args;
    char *assistant_text;
    char *reasoning_text;
    bool assistant_started;
    bool reasoning_started;
    bool tool_started;
    pthread_mutex_t start_lock;
    pthread_cond_t start_cond;
    bool start_allowed;
} turn_worker_t;

static __thread turn_worker_t *g_turn_worker;

static uint64_t next_sequence(hola_app_server_t *server) {
    pthread_mutex_lock(&server->state_lock);
    uint64_t value = ++server->sequence;
    pthread_mutex_unlock(&server->state_lock);
    return value;
}

static char *new_id(hola_app_server_t *server, const char *prefix) {
    char buf[128];
    uint64_t n = next_sequence(server);
    unsigned long long now = (unsigned long long)time(NULL);
    snprintf(buf, sizeof(buf), "%s-%llx-%llx",
             prefix ? prefix : "hola",
             now, (unsigned long long)n);
    return strdup(buf);
}

static void append_text(char **dst, const char *text) {
    if (!dst || !text || !*text) return;
    size_t old = *dst ? strlen(*dst) : 0;
    size_t add = strlen(text);
    char *p = realloc(*dst, old + add + 1);
    if (!p) return;
    memcpy(p + old, text, add + 1);
    *dst = p;
}

static void write_json(hola_app_server_t *server, cJSON *json) {
    if (!server || !json) {
        cJSON_Delete(json);
        return;
    }
    char *line = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!line) return;
    pthread_mutex_lock(&server->write_lock);
    fputs(line, server->out);
    fputc('\n', server->out);
    fflush(server->out);
    pthread_mutex_unlock(&server->write_lock);
    free(line);
}

static void reply_result(hola_app_server_t *server, const cJSON *id, cJSON *result) {
    if (!id) {
        cJSON_Delete(result);
        return;
    }
    write_json(server, hola_app_rpc_result(id, result));
}

static void reply_error(hola_app_server_t *server, const cJSON *id,
                        int code, const char *message) {
    if (!id) return;
    write_json(server, hola_app_rpc_error(id, code, message));
}

static void notify(hola_app_server_t *server, const char *method, cJSON *params) {
    write_json(server, hola_app_notification(method, params));
}

static cJSON *turn_json(const char *turn_id, const char *status,
                        const char *error_message) {
    cJSON *turn = cJSON_CreateObject();
    cJSON_AddStringToObject(turn, "id", turn_id ? turn_id : "");
    cJSON_AddItemToObject(turn, "items", cJSON_CreateArray());
    cJSON_AddStringToObject(turn, "itemsView", "notLoaded");
    cJSON_AddStringToObject(turn, "status", status ? status : "inProgress");
    if (error_message) {
        cJSON *error = cJSON_CreateObject();
        cJSON_AddStringToObject(error, "message", error_message);
        cJSON_AddNullToObject(error, "codexErrorInfo");
        cJSON_AddNullToObject(error, "additionalDetails");
        cJSON_AddNullToObject(error, "misalignment");
        cJSON_AddItemToObject(turn, "error", error);
    } else {
        cJSON_AddNullToObject(turn, "error");
    }
    cJSON_AddNullToObject(turn, "startedAt");
    cJSON_AddNullToObject(turn, "completedAt");
    cJSON_AddNullToObject(turn, "durationMs");
    return turn;
}

static cJSON *sandbox_json(const hola_agent_config_t *config) {
    cJSON *sandbox = cJSON_CreateObject();
    if (config && config->confine_to_project_root) {
        cJSON_AddStringToObject(sandbox, "type", "workspaceWrite");
        cJSON *roots = cJSON_CreateArray();
        if (config->project_root)
            cJSON_AddItemToArray(roots, cJSON_CreateString(config->project_root));
        cJSON_AddItemToObject(sandbox, "writableRoots", roots);
        cJSON_AddBoolToObject(sandbox, "networkAccess",
                              config->allow_network ? 1 : 0);
    } else {
        cJSON_AddStringToObject(sandbox, "type", "dangerFullAccess");
    }
    return sandbox;
}

static const char *approval_policy(const hola_agent_config_t *config) {
    if (!config) return "on-request";
    return (config->require_approval_for_writes ||
            config->require_approval_for_medium_risk ||
            config->require_approval_for_high_risk)
               ? "on-request"
               : "never";
}

static cJSON *thread_start_response(hola_app_server_t *server,
                                    hola_app_thread_t *thread,
                                    bool include_turns) {
    cJSON *result = cJSON_CreateObject();
    cJSON *thread_json = hola_app_model_thread_json(
        &server->model, thread->id, include_turns);
    cJSON_AddItemToObject(result, "thread",
                          thread_json ? thread_json : cJSON_CreateObject());
    cJSON_AddStringToObject(result, "model",
                            thread->profile ? thread->profile :
                            server->model.active_profile ? server->model.active_profile :
                            server->model.config->model ?
                                server->model.config->model : "");
    cJSON_AddStringToObject(result, "modelProvider",
                            server->model.config->provider_name ?
                                server->model.config->provider_name : "hola");
    cJSON_AddNullToObject(result, "serviceTier");
    cJSON_AddItemToObject(result, "disabledPluginIds", cJSON_CreateArray());
    cJSON_AddStringToObject(result, "cwd",
                            server->model.config->project_root ?
                                server->model.config->project_root : ".");
    cJSON_AddItemToObject(result, "runtimeWorkspaceRoots", cJSON_CreateArray());
    cJSON_AddItemToObject(result, "instructionSources", cJSON_CreateArray());
    cJSON_AddStringToObject(result, "approvalPolicy",
                            approval_policy(server->model.config));
    cJSON_AddStringToObject(result, "approvalsReviewer", "user");
    cJSON_AddItemToObject(result, "sandbox",
                          sandbox_json(server->model.config));
    cJSON_AddNullToObject(result, "activePermissionProfile");
    cJSON_AddNullToObject(result, "reasoningEffort");
    cJSON_AddNullToObject(result, "multiAgentMode");
    return result;
}

static void emit_thread_started(hola_app_server_t *server,
                                hola_app_thread_t *thread) {
    cJSON *params = cJSON_CreateObject();
    cJSON *thread_json = hola_app_model_thread_json(&server->model, thread->id, false);
    cJSON_AddItemToObject(params, "thread",
                          thread_json ? thread_json : cJSON_CreateObject());
    notify(server, "thread/started", params);
}

static void add_profile_models(hola_app_server_t *server, cJSON *data) {
    const char *def = NULL;
    const char *root = server->model.config->project_root;
    char **names = hola_profile_list(root, &def);
    if (!names) return;
    const char *active = server->model.active_profile ?
        server->model.active_profile : def;
    char *decision = hola_profile_decision_name(root);
    for (char **n = names; *n; n++) {
        if (strcmp(*n, decision) == 0) continue;
        hola_profile_t p = {0};
        if (hola_profile_load(*n, root, &p) != 0) {
            hola_profile_free(&p);
            continue;
        }
        char desc[512];
        snprintf(desc, sizeof(desc), "%s via %s", p.model ? p.model : "(unset)",
                 p.provider_name ? p.provider_name : (p.base_url ? p.base_url : "default endpoint"));
        cJSON *model = cJSON_CreateObject();
        cJSON_AddStringToObject(model, "id", *n);
        cJSON_AddStringToObject(model, "displayName", *n);
        cJSON_AddStringToObject(model, "description", desc);
        cJSON_AddBoolToObject(model, "isDefault", active && strcmp(active, *n) == 0);
        cJSON_AddStringToObject(model, "model", *n);
        cJSON_AddItemToArray(data, model);
        hola_profile_free(&p);
    }
    hola_profile_list_free(names);
    free(decision);
}

static cJSON *model_list(hola_app_server_t *server) {
    cJSON *result = cJSON_CreateObject();
    cJSON *data = cJSON_CreateArray();
    add_profile_models(server, data);
    if (cJSON_GetArraySize(data) == 0) {
        cJSON *model = cJSON_CreateObject();
        const char *id = server->model.config->model ?
            server->model.config->model : "hola-default";
        cJSON_AddStringToObject(model, "id", id);
        cJSON_AddStringToObject(model, "displayName", id);
        cJSON_AddStringToObject(model, "description",
                                "Model configured for hola-coder");
        cJSON_AddBoolToObject(model, "isDefault", 1);
        cJSON_AddStringToObject(model, "model", id);
        cJSON_AddItemToArray(data, model);
    }
    cJSON_AddItemToObject(result, "data", data);
    cJSON_AddNullToObject(result, "nextCursor");
    return result;
}

static cJSON *skills_list(hola_app_server_t *server, const cJSON *params) {
    cJSON *result = cJSON_CreateObject();
    cJSON *data = cJSON_CreateArray();
    cJSON *cwds = params ? cJSON_GetObjectItemCaseSensitive(params, "cwds") : NULL;

    int cwd_count = cJSON_IsArray(cwds) ? cJSON_GetArraySize(cwds) : 1;
    if (cwd_count < 1) cwd_count = 1;
    for (int i = 0; i < cwd_count; i++) {
        const char *cwd = server->model.config->project_root ?
            server->model.config->project_root : ".";
        if (cJSON_IsArray(cwds)) {
            cJSON *v = cJSON_GetArrayItem(cwds, i);
            if (cJSON_IsString(v)) cwd = v->valuestring;
        }
        cJSON *entry = cJSON_CreateObject();
        cJSON_AddStringToObject(entry, "cwd", cwd);
        cJSON *skills = cJSON_CreateArray();
        if (server->skills) {
            size_t count = hola_skills_count(server->skills);
            for (size_t j = 0; j < count; j++) {
                const hola_skill_t *skill = hola_skills_get(server->skills, j);
                if (!skill) continue;
                const char *name = hola_skill_name(skill);
                cJSON *s = cJSON_CreateObject();
                cJSON_AddStringToObject(s, "name", name ? name : "");
                cJSON_AddStringToObject(
                    s, "description",
                    hola_skill_description(skill) ? hola_skill_description(skill) : "");
                char path[512];
                snprintf(path, sizeof(path), "hola://skills/%s", name ? name : "skill");
                cJSON_AddStringToObject(s, "path", path);
                cJSON_AddBoolToObject(s, "enabled",
                                      hola_skill_is_active(server->skills, name) ? 1 : 0);
                cJSON_AddItemToArray(skills, s);
            }
        }
        cJSON_AddItemToObject(entry, "skills", skills);
        cJSON_AddItemToObject(entry, "errors", cJSON_CreateArray());
        cJSON_AddItemToArray(data, entry);
    }
    cJSON_AddItemToObject(result, "data", data);
    return result;
}

static cJSON *loaded_threads(hola_app_server_t *server) {
    cJSON *result = cJSON_CreateObject();
    cJSON *data = cJSON_CreateArray();
    pthread_mutex_lock(&server->model.lock);
    for (hola_app_thread_t *t = server->model.threads; t; t = t->next)
        cJSON_AddItemToArray(data, cJSON_CreateString(t->id));
    pthread_mutex_unlock(&server->model.lock);
    cJSON_AddItemToObject(result, "data", data);
    cJSON_AddNullToObject(result, "nextCursor");
    return result;
}

static cJSON *config_read(hola_app_server_t *server) {
    cJSON *result = cJSON_CreateObject();
    cJSON *config = cJSON_CreateObject();
    if (server->model.config->model)
        cJSON_AddStringToObject(config, "model", server->model.config->model);
    cJSON *workspace = cJSON_CreateObject();
    cJSON_AddBoolToObject(workspace, "network_access",
                          server->model.config->allow_network ? 1 : 0);
    cJSON_AddItemToObject(config, "sandbox_workspace_write", workspace);
    cJSON_AddItemToObject(result, "config", config);
    return result;
}

static cJSON *skill_collaboration_modes(void) {
    cJSON *result = cJSON_CreateObject();
    cJSON_AddItemToObject(result, "data", cJSON_CreateArray());
    cJSON_AddNullToObject(result, "nextCursor");
    return result;
}

static cJSON *agent_message_item(turn_worker_t *w, const char *text,
                                 const char *item_id) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "agentMessage");
    cJSON_AddStringToObject(item, "id", item_id ? item_id : "");
    cJSON_AddStringToObject(item, "text", text ? text : "");
    cJSON_AddNullToObject(item, "phase");
    cJSON_AddNullToObject(item, "memoryCitation");
    cJSON_AddNullToObject(item, "delivery");
    cJSON_AddNullToObject(item, "questions");
    (void)w;
    return item;
}

static void emit_item_lifecycle(turn_worker_t *w, const char *method,
                                cJSON *item) {
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    cJSON_AddItemToObject(params, "item", item);
    notify(w->server, method, params);
}

static void ensure_assistant_started(turn_worker_t *w) {
    if (w->assistant_started) return;
    w->assistant_started = true;
    if (!w->assistant_item_id) w->assistant_item_id = new_id(w->server, "hola-msg");
    emit_item_lifecycle(w, "item/started",
                        agent_message_item(w, "", w->assistant_item_id));
}

static void on_stream_delta(const char *text, void *userdata) {
    turn_worker_t *w = userdata;
    if (!w || !text) return;
    ensure_assistant_started(w);
    append_text(&w->assistant_text, text);
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    cJSON_AddStringToObject(params, "itemId", w->assistant_item_id);
    cJSON_AddStringToObject(params, "delta", text);
    notify(w->server, "item/agentMessage/delta", params);
}

static void ensure_reasoning_started(turn_worker_t *w) {
    if (w->reasoning_started) return;
    w->reasoning_started = true;
    if (!w->reasoning_item_id)
        w->reasoning_item_id = new_id(w->server, "hola-reasoning");
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "reasoning");
    cJSON_AddStringToObject(item, "id", w->reasoning_item_id);
    cJSON_AddItemToObject(item, "summary", cJSON_CreateArray());
    cJSON_AddItemToObject(item, "content", cJSON_CreateArray());
    emit_item_lifecycle(w, "item/started", item);
}

static void on_reasoning_delta(const char *text, void *userdata) {
    turn_worker_t *w = userdata;
    if (!w || !text) return;
    ensure_reasoning_started(w);
    append_text(&w->reasoning_text, text);
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    cJSON_AddStringToObject(params, "itemId", w->reasoning_item_id);
    cJSON_AddStringToObject(params, "delta", text);
    notify(w->server, "item/reasoning/summaryTextDelta", params);
}

static void on_tool_gen(const char *tool_name, void *userdata) {
    (void)tool_name;
    (void)userdata;
}

static void emit_usage(turn_worker_t *w);

static const char *edit_result_diff(const char *content) {
    if (!content) return NULL;
    const char *d = strstr(content, "\nDiff:\n");
    return d ? d + 7 : NULL;
}

static cJSON *file_change_item(const char *id, const char *status, const char *path,
                               const char *kind, const char *diff) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "fileChange");
    cJSON_AddStringToObject(item, "id", id ? id : "");
    cJSON_AddStringToObject(item, "status", status);
    cJSON *changes = cJSON_AddArrayToObject(item, "changes");
    cJSON *c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "path", path);
    cJSON_AddStringToObject(c, "kind", kind);
    if (diff && *diff) cJSON_AddStringToObject(c, "diff", diff);
    cJSON_AddItemToArray(changes, c);
    return item;
}

static bool is_plan_tool(const char *name) {
    return name && (!strcmp(name, "create_plan") || !strcmp(name, "next_task") ||
                    !strcmp(name, "mark_task_done"));
}

static const char *plan_step_status(hola_task_status_t status) {
    switch (status) {
    case HOLA_TASK_DONE: return "completed";
    case HOLA_TASK_ACTIVE: return "inProgress";
    default: return "pending";
    }
}

static void emit_plan_update(turn_worker_t *w) {
    const hola_agent_config_t *cfg = hola_agent_config(w->thread->agent);
    if (!cfg || !cfg->project_root) return;
    hola_task_plan_t *plan = hola_task_plan_load_current(cfg->project_root,
                                                        hola_agent_chat_id(w->thread->agent));
    if (!plan) return;
    cJSON *steps = cJSON_CreateArray();
    for (size_t i = 0; i < plan->task_count; i++) {
        const hola_task_t *task = &plan->tasks[i];
        if (!task->title || !*task->title) continue;
        cJSON *step = cJSON_CreateObject();
        cJSON_AddStringToObject(step, "step", task->title);
        cJSON_AddStringToObject(step, "status", plan_step_status(task->status));
        cJSON_AddItemToArray(steps, step);
    }
    hola_task_plan_free(plan);
    if (cJSON_GetArraySize(steps) == 0) {
        cJSON_Delete(steps);
        return;
    }
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id ? w->turn_id : "");
    cJSON_AddItemToObject(params, "plan", steps);
    notify(w->server, "turn/plan/updated", params);
}

static void on_tool_start(const char *tool_name, const char *args_json,
                          void *userdata) {
    turn_worker_t *w = userdata;
    if (!w) return;

    if (tool_name && strcmp(tool_name, "ask_user") == 0) {
        w->tool_started = false;
        return;
    }
    free(w->tool_item_id);
    free(w->tool_name);
    free(w->tool_args);
    w->tool_item_id = new_id(w->server, "hola-tool");
    w->tool_name = strdup(tool_name ? tool_name : "tool");
    w->tool_args = strdup(args_json ? args_json : "{}");
    w->tool_started = true;

    cJSON *args = cJSON_Parse(w->tool_args);
    if (!args) args = cJSON_CreateObject();
    if (hola_app_is_file_edit_tool(w->tool_name)) {
        const cJSON *pj = cJSON_GetObjectItemCaseSensitive(args, "path");
        if (cJSON_IsString(pj) && pj->valuestring && *pj->valuestring) {
            emit_item_lifecycle(w, "item/started",
                                file_change_item(w->tool_item_id, "inProgress", pj->valuestring, "modify", NULL));
            cJSON_Delete(args);
            return;
        }
    }
    cJSON *item = hola_app_tool_call_item(w->tool_item_id, w->tool_name, args,
                                          "inProgress", NULL, NULL);
    emit_item_lifecycle(w, "item/started", item);
}

static void on_tool_finish(const char *tool_name,
                           const hola_tool_result_t *result,
                           void *userdata) {
    turn_worker_t *w = userdata;
    if (!w || !w->tool_started) return;
    const char *status = "completed";
    if (!result || result->status == HOLA_TOOL_STATUS_ERROR) status = "failed";
    else if (result->status == HOLA_TOOL_STATUS_REJECTED) status = "declined";
    else if (result->status == HOLA_TOOL_STATUS_CANCELLED) status = "cancelled";

    cJSON *args = cJSON_Parse(w->tool_args ? w->tool_args : "{}");
    if (!args) args = cJSON_CreateObject();
    if (hola_app_is_file_edit_tool(tool_name ? tool_name : w->tool_name)) {
        const cJSON *pj = cJSON_GetObjectItemCaseSensitive(args, "path");
        if (cJSON_IsString(pj) && pj->valuestring && *pj->valuestring) {
            const char *diff = (result && result->status == HOLA_TOOL_STATUS_SUCCESS)
                                   ? edit_result_diff(result->content) : NULL;

            const char *kind = (diff && strstr(diff, "@@ -0,0 ")) ? "add" : "modify";
            cJSON *fc = file_change_item(w->tool_item_id, status, pj->valuestring, kind, diff);
            if (result && result->status == HOLA_TOOL_STATUS_ERROR) {
                cJSON *error = cJSON_CreateObject();
                cJSON_AddStringToObject(error, "message", result->content ? result->content : "edit failed");
                cJSON_AddItemToObject(fc, "error", error);
            }
            emit_item_lifecycle(w, "item/completed", fc);
            cJSON_Delete(args);
            w->tool_started = false;
            emit_usage(w);
            return;
        }
    }
    const char *content = result ? result->content : NULL;
    const char *error = (result && result->status == HOLA_TOOL_STATUS_ERROR)
                            ? (content ? content : "tool failed") : NULL;
    cJSON *item = hola_app_tool_call_item(w->tool_item_id ? w->tool_item_id : "",
                                          tool_name ? tool_name : (w->tool_name ? w->tool_name : "tool"),
                                          args, status, content, error);
    emit_item_lifecycle(w, "item/completed", item);
    w->tool_started = false;
    if (is_plan_tool(tool_name ? tool_name : w->tool_name)) emit_plan_update(w);
    emit_usage(w);
}

static bool on_approval_required(const char *command,
                                 hola_command_risk_t risk,
                                 const char *risk_name,
                                 void *userdata) {
    turn_worker_t *w = userdata;
    if (!w) return false;
    hola_app_server_t *server = w->server;
    pending_approval_t pending;
    memset(&pending, 0, sizeof(pending));
    pthread_cond_init(&pending.cond, NULL);

    pthread_mutex_lock(&server->state_lock);
    pending.id = ++server->sequence;
    pending.next = server->approvals;
    server->approvals = &pending;
    pthread_mutex_unlock(&server->state_lock);

    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    cJSON_AddStringToObject(params, "itemId",
                            w->tool_item_id ? w->tool_item_id : w->turn_id);
    cJSON_AddStringToObject(params, "command", command ? command : "");
    cJSON_AddStringToObject(params, "reason",
                            risk_name ? risk_name : "Command requires approval");
    cJSON_AddNumberToObject(params, "risk", (double)risk);
    cJSON *request = cJSON_CreateObject();
    cJSON_AddNumberToObject(request, "id", (double)pending.id);
    cJSON_AddStringToObject(request, "method",
                            "item/commandExecution/requestApproval");
    cJSON_AddItemToObject(request, "params", params);
    write_json(server, request);

    pthread_mutex_lock(&server->state_lock);
    while (!pending.done && !server->shutting_down)
        pthread_cond_wait(&pending.cond, &server->state_lock);

    pending_approval_t **pp = &server->approvals;
    while (*pp && *pp != &pending) pp = &(*pp)->next;
    if (*pp == &pending) *pp = pending.next;
    bool allow = pending.done && pending.allow && !server->shutting_down;
    pthread_mutex_unlock(&server->state_lock);
    pthread_cond_destroy(&pending.cond);
    return allow;
}

static int on_user_input(const char *questions_json, char **answers_json,
                         void *userdata) {
    hola_app_server_t *server = userdata;
    turn_worker_t *w = g_turn_worker;
    if (!server || !w || !questions_json || !answers_json) return -1;
    cJSON *questions = cJSON_Parse(questions_json);
    if (!cJSON_IsArray(questions)) {
        cJSON_Delete(questions);
        return -1;
    }
    char *item_id = new_id(server, "hola-ask");

    pending_user_input_t pending;
    memset(&pending, 0, sizeof(pending));
    pthread_cond_init(&pending.cond, NULL);
    pthread_mutex_lock(&server->state_lock);
    pending.id = ++server->sequence;
    pending.thread = w->thread;
    pending.next = server->user_inputs;
    server->user_inputs = &pending;
    pthread_mutex_unlock(&server->state_lock);

    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    cJSON_AddStringToObject(params, "itemId", item_id ? item_id : "");
    cJSON_AddItemToObject(params, "questions", questions);
    cJSON *request = cJSON_CreateObject();
    cJSON_AddNumberToObject(request, "id", (double)pending.id);
    cJSON_AddStringToObject(request, "method", "item/tool/requestUserInput");
    cJSON_AddItemToObject(request, "params", params);
    free(item_id);
    write_json(server, request);

    pthread_mutex_lock(&server->state_lock);
    while (!pending.done && !server->shutting_down)
        pthread_cond_wait(&pending.cond, &server->state_lock);

    pending_user_input_t **pp = &server->user_inputs;
    while (*pp && *pp != &pending) pp = &(*pp)->next;
    if (*pp == &pending) *pp = pending.next;
    char *answers = pending.answers_json;
    pending.answers_json = NULL;
    bool ok = pending.done && !pending.cancelled && answers && !server->shutting_down;
    pthread_mutex_unlock(&server->state_lock);
    pthread_cond_destroy(&pending.cond);
    if (!ok) {
        free(answers);
        return -1;
    }
    *answers_json = answers;
    return 0;
}

static void on_command_risk(const char *command, hola_command_risk_t risk,
                            const char *risk_name, void *userdata) {
    (void)command;
    (void)risk;
    (void)risk_name;
    (void)userdata;
}

static void on_turn_start(unsigned turn_number, void *userdata) {
    (void)turn_number;
    (void)userdata;
}

static void on_api_call(void *userdata) {
    (void)userdata;
}

static void on_compression(const char *summary, void *userdata) {
    turn_worker_t *w = userdata;
    if (!w) return;
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "turnId", w->turn_id);
    if (summary) cJSON_AddStringToObject(params, "summary", summary);
    notify(w->server, "thread/compacted", params);
}

static void on_fallback(const char *provider, const char *model, void *userdata) {
    turn_worker_t *w = userdata;
    if (!w) return;
    cJSON *params = cJSON_CreateObject();
    cJSON_AddStringToObject(params, "threadId", w->thread->id);
    cJSON_AddStringToObject(params, "provider", provider ? provider : "");
    cJSON_AddStringToObject(params, "model", model ? model : "");
    notify(w->server, "hola/providerFallback", params);
}

static void on_empty_response(void *userdata) {
    (void)userdata;
}

static const hola_agent_callbacks_t APP_CALLBACKS = {
    .on_stream_delta = on_stream_delta,
    .on_reasoning_delta = on_reasoning_delta,
    .on_tool_gen = on_tool_gen,
    .on_tool_start = on_tool_start,
    .on_tool_finish = on_tool_finish,
    .on_command_risk_detected = on_command_risk,
    .on_approval_required = on_approval_required,
    .on_turn_start = on_turn_start,
    .on_api_call = on_api_call,
    .on_compression = on_compression,
    .on_fallback = on_fallback,
    .on_empty_response = on_empty_response,
};

static void emit_user_item(turn_worker_t *w) {
    cJSON *item = cJSON_CreateObject();
    char *id = new_id(w->server, "hola-user");
    cJSON_AddStringToObject(item, "type", "userMessage");
    cJSON_AddStringToObject(item, "id", id ? id : "");
    cJSON_AddNullToObject(item, "clientId");
    cJSON *content = cJSON_CreateArray();
    cJSON *text = cJSON_CreateObject();
    cJSON_AddStringToObject(text, "type", "text");
    cJSON_AddStringToObject(text, "text", w->input ? w->input : "");
    cJSON_AddItemToArray(content, text);
    cJSON_AddItemToObject(item, "content", content);
    emit_item_lifecycle(w, "item/completed", item);
    free(id);
}

static void emit_reasoning_completed(turn_worker_t *w) {
    if (!w->reasoning_started) return;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "reasoning");
    cJSON_AddStringToObject(item, "id", w->reasoning_item_id);
    cJSON *summary = cJSON_CreateArray();
    if (w->reasoning_text && *w->reasoning_text)
        cJSON_AddItemToArray(summary, cJSON_CreateString(w->reasoning_text));
    cJSON_AddItemToObject(item, "summary", summary);
    cJSON_AddItemToObject(item, "content", cJSON_CreateArray());
    emit_item_lifecycle(w, "item/completed", item);
}

static void emit_usage(turn_worker_t *w) {
    unsigned input = 0, output = 0, calls = 0;
    unsigned last_in = 0, last_out = 0, last_cached = 0;
    hola_agent_run_usage(w->thread->agent, &input, &output, &calls);
    hola_agent_last_call_usage(w->thread->agent, &last_in, &last_out, &last_cached);
    cJSON *params = hola_app_token_usage_params(
        w->thread->id, input, hola_agent_run_cached_tokens(w->thread->agent),
        output, last_in, last_cached, last_out,
        w->server->model.config->context_length, calls);
    if (!params) return;
    notify(w->server, "thread/tokenUsage/updated", params);
}

static void worker_cleanup(turn_worker_t *w) {
    pthread_cond_destroy(&w->start_cond);
    pthread_mutex_destroy(&w->start_lock);
    free(w->turn_id);
    free(w->input);
    hola_message_free(w->images);
    free(w->assistant_item_id);
    free(w->reasoning_item_id);
    free(w->tool_item_id);
    free(w->tool_name);
    free(w->tool_args);
    free(w->assistant_text);
    free(w->reasoning_text);
    free(w);
}

static void *turn_worker_main(void *userdata) {
    turn_worker_t *w = userdata;
    hola_app_server_t *server = w->server;

    pthread_mutex_lock(&w->start_lock);
    while (!w->start_allowed)
        pthread_cond_wait(&w->start_cond, &w->start_lock);
    pthread_mutex_unlock(&w->start_lock);
    g_turn_worker = w;

    cJSON *started = cJSON_CreateObject();
    cJSON_AddStringToObject(started, "threadId", w->thread->id);
    cJSON_AddItemToObject(started, "turn",
                          turn_json(w->turn_id, "inProgress", NULL));
    notify(server, "turn/started", started);
    emit_user_item(w);

    char *result = NULL;
    const hola_message_t *images = w->images;
    int rc = hola_agent_run_with_images(w->thread->agent, w->input,
                                        images ? images->images : NULL,
                                        images ? images->image_count : 0,
                                        &APP_CALLBACKS, w, &result);
    bool interrupted = hola_agent_was_interrupted(w->thread->agent);

    bool refused = hola_agent_images_refused(w->thread->agent);

    if (w->reasoning_started) emit_reasoning_completed(w);
    if (result && *result && !refused) {

        const char *final_text = (w->assistant_started && w->assistant_text && *w->assistant_text)
                                     ? w->assistant_text
                                     : result;
        if (!w->assistant_started) {
            w->assistant_item_id = new_id(server, "hola-msg");
            w->assistant_started = true;
        }
        emit_item_lifecycle(w, "item/completed",
                            agent_message_item(w, final_text, w->assistant_item_id));
    } else if (w->assistant_started) {
        emit_item_lifecycle(w, "item/completed",
                            agent_message_item(w,
                                w->assistant_text ? w->assistant_text : "",
                                w->assistant_item_id));
    }

    char fail_text[320] = "";
    if (rc != 0 && result && *result) {
        size_t n = strcspn(result, "\r\n");
        if (n >= sizeof(fail_text)) n = sizeof(fail_text) - 1;
        memcpy(fail_text, result, n);
        fail_text[n] = '\0';
    }
    free(result);

    emit_usage(w);

    const char *status = interrupted ? "interrupted" :
                         (rc == 0 ? "completed" : "failed");
    cJSON *completed = cJSON_CreateObject();
    cJSON_AddStringToObject(completed, "threadId", w->thread->id);
    cJSON_AddItemToObject(completed, "turn",
                          turn_json(w->turn_id, status,
                                    rc == 0 ? NULL : refused ? HOLA_AGENT_IMAGES_REFUSED_TEXT
                                                             : fail_text[0] ? fail_text
                                                                            : "Hola agent turn failed"));
    notify(server, "turn/completed", completed);

    pthread_mutex_lock(&server->model.lock);
    w->thread->turn_active = false;
    free(w->thread->active_turn_id);
    w->thread->active_turn_id = NULL;
    pthread_mutex_unlock(&server->model.lock);

    pthread_mutex_lock(&server->state_lock);
    if (server->active_workers > 0) server->active_workers--;
    pthread_cond_broadcast(&server->workers_done);
    pthread_mutex_unlock(&server->state_lock);

    g_turn_worker = NULL;
    worker_cleanup(w);
    return NULL;
}

static bool response_request_id(const cJSON *id, uint64_t *out) {
    uint64_t request_id = 0;
    if (cJSON_IsNumber(id)) request_id = (uint64_t)id->valuedouble;
    else if (cJSON_IsString(id)) request_id = strtoull(id->valuestring, NULL, 10);
    *out = request_id;
    return request_id != 0;
}

static void cancel_user_inputs(hola_app_server_t *server,
                               const hola_app_thread_t *thread) {
    pthread_mutex_lock(&server->state_lock);
    for (pending_user_input_t *p = server->user_inputs; p; p = p->next) {
        if (thread && p->thread != thread) continue;
        p->cancelled = true;
        p->done = true;
        pthread_cond_signal(&p->cond);
    }
    pthread_mutex_unlock(&server->state_lock);
}

static bool resolve_user_input_response(hola_app_server_t *server,
                                        const char *line) {
    cJSON *root = cJSON_Parse(line);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    cJSON *result = cJSON_GetObjectItemCaseSensitive(root, "result");
    cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
    uint64_t request_id = 0;
    if (cJSON_IsString(method) || !id || (!result && !error) ||
        !response_request_id(id, &request_id)) {
        cJSON_Delete(root);
        return false;
    }

    pthread_mutex_lock(&server->state_lock);
    pending_user_input_t *pending = server->user_inputs;
    while (pending && pending->id != request_id) pending = pending->next;
    bool matched = pending != NULL;
    if (pending) {
        if (!error && cJSON_IsObject(result))
            pending->answers_json = cJSON_PrintUnformatted(result);
        pending->cancelled = error != NULL || !pending->answers_json;
        pending->done = true;
        pthread_cond_signal(&pending->cond);
    }
    pthread_mutex_unlock(&server->state_lock);
    cJSON_Delete(root);
    return matched;
}

static bool resolve_approval_response(hola_app_server_t *server,
                                      const char *line) {
    cJSON *root = cJSON_Parse(line);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
    cJSON *result = cJSON_GetObjectItemCaseSensitive(root, "result");
    cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(method) || !id || (!result && !error)) {
        cJSON_Delete(root);
        return false;
    }

    uint64_t request_id = 0;
    if (!response_request_id(id, &request_id)) {
        cJSON_Delete(root);
        return false;
    }

    pthread_mutex_lock(&server->state_lock);
    pending_approval_t *pending = server->approvals;
    while (pending && pending->id != request_id) pending = pending->next;
    bool matched = pending != NULL;
    if (pending) {
        bool allow = false;
        if (!error && cJSON_IsObject(result)) {
            cJSON *decision = cJSON_GetObjectItemCaseSensitive(result, "decision");
            if (cJSON_IsString(decision)) {
                allow = strcmp(decision->valuestring, "accept") == 0 ||
                        strcmp(decision->valuestring, "acceptForSession") == 0 ||
                        strcmp(decision->valuestring,
                               "acceptWithExecpolicyAmendment") == 0;
            }
        }
        pending->allow = allow;
        pending->done = true;
        pthread_cond_signal(&pending->cond);
    }
    pthread_mutex_unlock(&server->state_lock);
    cJSON_Delete(root);
    return matched;
}

static void handle_initialize(hola_app_server_t *server,
                              const hola_app_request_t *req) {
    cJSON *result = cJSON_CreateObject();
    char agent[256];
    snprintf(agent, sizeof(agent), "hola-coder/%s", HOLA_CODER_VERSION);
    cJSON_AddStringToObject(result, "userAgent", agent);
    const char *home = getenv("HOME");
    char hola_home[1024];
    snprintf(hola_home, sizeof(hola_home), "%s/.hola", home ? home : ".");
    cJSON_AddStringToObject(result, "codexHome", hola_home);
#if defined(_WIN32)
    cJSON_AddStringToObject(result, "platformFamily", "windows");
    cJSON_AddStringToObject(result, "platformOs", "windows");
#elif defined(__APPLE__)
    cJSON_AddStringToObject(result, "platformFamily", "unix");
    cJSON_AddStringToObject(result, "platformOs", "macos");
#else
    cJSON_AddStringToObject(result, "platformFamily", "unix");
    cJSON_AddStringToObject(result, "platformOs", "linux");
#endif
    reply_result(server, req->id, result);
}

static bool bind_cwd_param(hola_app_server_t *server,
                           const hola_app_request_t *req) {
    const char *cwd = hola_app_param_string(req->params, "cwd");
    if (!cwd) return true;
    char err[PATH_MAX + 160];
    if (hola_app_model_bind_root(&server->model, cwd, err, sizeof(err)) == 0)
        return true;
    reply_error(server, req->id, JSONRPC_INVALID_PARAMS, err);
    return false;
}

static bool select_model_param(hola_app_server_t *server,
                               const hola_app_request_t *req,
                               hola_app_thread_t *thread) {
    const char *name = hola_app_param_string(req->params, "model");
    if (!name || !*name) return true;
    char err[256];
    if (hola_app_model_select_profile(&server->model, thread, name,
                                      err, sizeof(err)) == 0)
        return true;
    reply_error(server, req->id, JSONRPC_INVALID_PARAMS, err);
    return false;
}

static void handle_thread_start(hola_app_server_t *server,
                                const hola_app_request_t *req) {
    if (!bind_cwd_param(server, req)) return;
    hola_app_thread_t *thread = hola_app_model_start_thread(&server->model);
    if (!thread) {
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to create Hola thread");
        return;
    }
    if (!select_model_param(server, req, thread)) {
        hola_app_model_delete_thread(&server->model, thread->id);
        return;
    }
    reply_result(server, req->id,
                 thread_start_response(server, thread, false));
    emit_thread_started(server, thread);
}

static const char *thread_id_param(const cJSON *params) {
    return hola_app_param_string(params, "threadId");
}

static void handle_thread_resume(hola_app_server_t *server,
                                 const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    if (!id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    if (!bind_cwd_param(server, req)) return;
    hola_app_thread_t *thread = hola_app_model_resume_thread(&server->model, id);
    if (!thread) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "thread not found");
        return;
    }
    if (!select_model_param(server, req, thread)) return;
    reply_result(server, req->id,
                 thread_start_response(server, thread, true));
}

static void handle_thread_read(hola_app_server_t *server,
                               const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    if (!id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    bool include_turns = hola_app_param_bool(req->params, "includeTurns", false);
    cJSON *thread = hola_app_model_thread_json(&server->model, id, include_turns);
    if (!thread) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "thread not found");
        return;
    }
    cJSON *result = cJSON_CreateObject();
    cJSON_AddItemToObject(result, "thread", thread);
    reply_result(server, req->id, result);
}

static void handle_thread_list(hola_app_server_t *server,
                               const hola_app_request_t *req) {
    int limit = 20;
    const cJSON *sources = NULL;
    if (req->params) {
        cJSON *v = cJSON_GetObjectItemCaseSensitive(req->params, "limit");
        if (cJSON_IsNumber(v)) limit = v->valueint;
        sources = cJSON_GetObjectItemCaseSensitive(req->params, "sources");
    }
    cJSON *result = cJSON_CreateObject();
    cJSON *data = hola_app_model_list_threads_in(&server->model, limit, sources);
    cJSON_AddItemToObject(result, "data", data ? data : cJSON_CreateArray());
    cJSON_AddNullToObject(result, "nextCursor");
    cJSON_AddNullToObject(result, "backwardsCursor");
    reply_result(server, req->id, result);
}

static void handle_thread_name_set(hola_app_server_t *server,
                                   const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    const char *name = hola_app_param_string(req->params, "name");
    if (!id || !name) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId and name are required");
        return;
    }
    if (hola_app_model_set_name(&server->model, id, name) != 0) {
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to set thread name");
        return;
    }
    reply_result(server, req->id, cJSON_CreateObject());
}

static void handle_thread_delete(hola_app_server_t *server,
                                 const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    if (!id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    int rc = hola_app_model_delete_thread(&server->model, id);
    if (rc == -2) {
        reply_error(server, req->id, JSONRPC_INVALID_REQUEST,
                    "cannot delete a thread with an active turn");
        return;
    }
    if (rc != 0) {
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to delete thread");
        return;
    }
    reply_result(server, req->id, cJSON_CreateObject());
}

static void handle_thread_archive(hola_app_server_t *server,
                                  const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    if (!id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    if (hola_session_db_end_session(server->model.db, id, "archived") != 0) {
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to archive thread");
        return;
    }
    reply_result(server, req->id, cJSON_CreateObject());
}

static void handle_thread_unarchive(hola_app_server_t *server,
                                    const hola_app_request_t *req) {
    const char *id = thread_id_param(req->params);
    if (!id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    hola_app_thread_t *thread = hola_app_model_resume_thread(&server->model, id);
    if (!thread) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "thread not found");
        return;
    }
    cJSON *result = cJSON_CreateObject();
    cJSON_AddItemToObject(result, "thread",
                          hola_app_model_thread_json(&server->model, id, true));
    reply_result(server, req->id, result);
}

static void handle_thread_fork(hola_app_server_t *server,
                               const hola_app_request_t *req) {
    const char *source_id = thread_id_param(req->params);
    if (!source_id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    hola_message_t *messages = hola_session_db_load_messages(
        server->model.db, source_id, true);
    if (!messages) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "thread not found or has no history");
        return;
    }
    hola_app_thread_t *forked = hola_app_model_start_thread(&server->model);
    if (!forked) {
        hola_message_chain_free(messages);
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to create fork");
        return;
    }

    int rc = hola_session_db_replace_messages(server->model.db, forked->id, messages);
    hola_message_chain_free(messages);
    if (rc == 0)
        rc = hola_agent_load_session(forked->agent, forked->id);
    if (rc != 0) {
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to populate fork");
        return;
    }
    reply_result(server, req->id,
                 thread_start_response(server, forked, true));
    emit_thread_started(server, forked);
}

static void handle_turn_start(hola_app_server_t *server,
                              const hola_app_request_t *req) {
    const char *thread_id = thread_id_param(req->params);
    if (!thread_id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    char *input = hola_app_extract_input_text(req->params);
    if (!input || !*input) {
        free(input);
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "turn input must contain text");
        return;
    }

    hola_message_t *images = hola_message_new(HOLA_ROLE_USER, NULL);
    char image_err[160] = "out of memory";
    if (!images || hola_app_extract_input_images(req->params, images,
                                                 image_err, sizeof(image_err)) != 0) {
        free(input);
        hola_message_free(images);
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS, image_err);
        return;
    }
    hola_app_thread_t *thread = hola_app_model_resume_thread(&server->model, thread_id);
    if (!thread) {
        free(input);
        hola_message_free(images);
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "thread not found");
        return;
    }
    if (!select_model_param(server, req, thread)) {
        free(input);
        hola_message_free(images);
        return;
    }

    turn_worker_t *worker = calloc(1, sizeof(*worker));
    char *turn_id = new_id(server, "hola-turn");
    if (!worker || !turn_id) {
        free(worker);
        free(turn_id);
        free(input);
        hola_message_free(images);
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "out of memory");
        return;
    }

    pthread_mutex_lock(&server->model.lock);
    if (thread->turn_active) {
        pthread_mutex_unlock(&server->model.lock);
        free(worker);
        free(turn_id);
        free(input);
        hola_message_free(images);
        reply_error(server, req->id, JSONRPC_INVALID_REQUEST,
                    "thread already has an active turn");
        return;
    }
    thread->turn_active = true;
    free(thread->active_turn_id);
    thread->active_turn_id = strdup(turn_id);
    pthread_mutex_unlock(&server->model.lock);

    worker->server = server;
    worker->thread = thread;
    worker->turn_id = turn_id;
    worker->input = input;
    worker->images = images;
    if (pthread_mutex_init(&worker->start_lock, NULL) != 0) {
        pthread_mutex_lock(&server->model.lock);
        thread->turn_active = false;
        free(thread->active_turn_id);
        thread->active_turn_id = NULL;
        pthread_mutex_unlock(&server->model.lock);
        free(worker->turn_id);
        free(worker->input);
        hola_message_free(worker->images);
        free(worker);
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to initialize turn worker");
        return;
    }
    if (pthread_cond_init(&worker->start_cond, NULL) != 0) {
        pthread_mutex_destroy(&worker->start_lock);
        pthread_mutex_lock(&server->model.lock);
        thread->turn_active = false;
        free(thread->active_turn_id);
        thread->active_turn_id = NULL;
        pthread_mutex_unlock(&server->model.lock);
        free(worker->turn_id);
        free(worker->input);
        hola_message_free(worker->images);
        free(worker);
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to initialize turn worker");
        return;
    }

    pthread_mutex_lock(&server->state_lock);
    server->active_workers++;
    pthread_mutex_unlock(&server->state_lock);

    cJSON *turn_result = cJSON_CreateObject();
    cJSON_AddItemToObject(turn_result, "turn",
                          turn_json(turn_id, "inProgress", NULL));

    pthread_t tid;
    if (pthread_create(&tid, NULL, turn_worker_main, worker) != 0) {
        pthread_mutex_lock(&server->model.lock);
        thread->turn_active = false;
        free(thread->active_turn_id);
        thread->active_turn_id = NULL;
        pthread_mutex_unlock(&server->model.lock);
        pthread_mutex_lock(&server->state_lock);
        server->active_workers--;
        pthread_mutex_unlock(&server->state_lock);
        worker_cleanup(worker);
        cJSON_Delete(turn_result);
        reply_error(server, req->id, JSONRPC_INTERNAL_ERROR,
                    "failed to start turn worker");
        return;
    }
    pthread_detach(tid);
    reply_result(server, req->id, turn_result);

    pthread_mutex_lock(&worker->start_lock);
    worker->start_allowed = true;
    pthread_cond_signal(&worker->start_cond);
    pthread_mutex_unlock(&worker->start_lock);
}

static void handle_turn_interrupt(hola_app_server_t *server,
                                  const hola_app_request_t *req) {
    const char *thread_id = thread_id_param(req->params);
    const char *turn_id = hola_app_param_string(req->params, "turnId");
    if (!thread_id) {
        reply_error(server, req->id, JSONRPC_INVALID_PARAMS,
                    "threadId is required");
        return;
    }
    hola_app_thread_t *thread = hola_app_model_find_thread(&server->model, thread_id);
    if (!thread) {
        reply_error(server, req->id, JSONRPC_INVALID_REQUEST,
                    "no active turn to interrupt");
        return;
    }

    pthread_mutex_lock(&server->model.lock);
    bool active = thread->turn_active;
    bool matches = !turn_id || !thread->active_turn_id ||
                   strcmp(turn_id, thread->active_turn_id) == 0;
    pthread_mutex_unlock(&server->model.lock);
    if (!active || !matches) {
        reply_error(server, req->id, JSONRPC_INVALID_REQUEST,
                    "no active turn to interrupt");
        return;
    }
    hola_agent_interrupt(thread->agent);
    cancel_user_inputs(server, thread);
    reply_result(server, req->id, cJSON_CreateObject());
}

static cJSON *config_requirements(void) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "supportsIndependentSpeedModes", false);
    cJSON_AddNullToObject(o, "requirements");
    return o;
}

void hola_app_server_print_startup_config(FILE *out) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "appServerVersion", HOLA_CODER_VERSION);
    cJSON_AddItemToObject(o, "configRequirements", config_requirements());
    char *line = cJSON_PrintUnformatted(o);
    if (line) {
        fprintf(out, "%s\n", line);
        fflush(out);
    }
    free(line);
    cJSON_Delete(o);
}

static void dispatch_request(hola_app_server_t *server,
                             const hola_app_request_t *req) {
    const char *m = req->method;
    if (strcmp(m, "initialize") == 0) {
        handle_initialize(server, req);
    } else if (strcmp(m, "initialized") == 0) {

    } else if (strcmp(m, "model/list") == 0) {
        reply_result(server, req->id, model_list(server));
    } else if (strcmp(m, "skills/list") == 0) {
        reply_result(server, req->id, skills_list(server, req->params));
    } else if (strcmp(m, "collaborationMode/list") == 0) {
        reply_result(server, req->id, skill_collaboration_modes());
    } else if (strcmp(m, "config/read") == 0 ||
               strcmp(m, "getUserSavedConfig") == 0) {
        reply_result(server, req->id, config_read(server));
    } else if (strcmp(m, "configRequirements/read") == 0) {
        reply_result(server, req->id, config_requirements());
    } else if (strcmp(m, "getAuthStatus") == 0) {

        cJSON *r = cJSON_CreateObject();
        cJSON_AddNullToObject(r, "authMethod");
        cJSON_AddNullToObject(r, "authToken");
        cJSON_AddBoolToObject(r, "requiresOpenaiAuth", false);
        reply_result(server, req->id, r);
    } else if (strcmp(m, "account/read") == 0) {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddNullToObject(r, "account");
        cJSON_AddBoolToObject(r, "requiresOpenaiAuth", false);
        reply_result(server, req->id, r);
    } else if (strcmp(m, "project/list") == 0) {
        cJSON *r = cJSON_CreateObject();
        cJSON_AddItemToObject(r, "data", cJSON_CreateArray());
        cJSON_AddNullToObject(r, "nextCursor");
        reply_result(server, req->id, r);
    } else if (strcmp(m, "thread/start") == 0) {
        handle_thread_start(server, req);
    } else if (strcmp(m, "thread/resume") == 0) {
        handle_thread_resume(server, req);
    } else if (strcmp(m, "thread/read") == 0) {
        handle_thread_read(server, req);
    } else if (strcmp(m, "thread/list") == 0) {
        handle_thread_list(server, req);
    } else if (strcmp(m, "thread/loaded/list") == 0) {
        reply_result(server, req->id, loaded_threads(server));
    } else if (strcmp(m, "thread/name/set") == 0) {
        handle_thread_name_set(server, req);
    } else if (strcmp(m, "thread/delete") == 0) {
        handle_thread_delete(server, req);
    } else if (strcmp(m, "thread/archive") == 0) {
        handle_thread_archive(server, req);
    } else if (strcmp(m, "thread/unarchive") == 0) {
        handle_thread_unarchive(server, req);
    } else if (strcmp(m, "thread/fork") == 0) {
        handle_thread_fork(server, req);
    } else if (strcmp(m, "turn/start") == 0) {
        handle_turn_start(server, req);
    } else if (strcmp(m, "turn/interrupt") == 0) {
        handle_turn_interrupt(server, req);
    } else {
        reply_error(server, req->id, JSONRPC_METHOD_NOT_FOUND,
                    "method not supported by hola-coder app-server");
    }
}

static void shutdown_server(hola_app_server_t *server) {
    pthread_mutex_lock(&server->state_lock);
    server->shutting_down = true;
    for (pending_approval_t *p = server->approvals; p; p = p->next) {
        p->allow = false;
        p->done = true;
        pthread_cond_signal(&p->cond);
    }
    pthread_mutex_unlock(&server->state_lock);
    cancel_user_inputs(server, NULL);

    pthread_mutex_lock(&server->model.lock);
    for (hola_app_thread_t *t = server->model.threads; t; t = t->next) {
        if (t->turn_active) hola_agent_interrupt(t->agent);
    }
    pthread_mutex_unlock(&server->model.lock);

    pthread_mutex_lock(&server->state_lock);
    while (server->active_workers > 0)
        pthread_cond_wait(&server->workers_done, &server->state_lock);
    pthread_mutex_unlock(&server->state_lock);
}

int hola_app_server_run_io(const hola_agent_config_t *config,
                           hola_tool_registry_t *registry,
                           hola_provider_t *provider,
                           hola_session_db_t *db,
                           const hola_skills_t *skills,
                           const char *active_profile,
                           FILE *in, FILE *out) {
    if (!config || !registry || !provider || !db || !in || !out) return 2;

    hola_app_server_t server;
    memset(&server, 0, sizeof(server));
    server.skills = skills;
    server.out = out;
    if (pthread_mutex_init(&server.write_lock, NULL) != 0 ||
        pthread_mutex_init(&server.state_lock, NULL) != 0 ||
        pthread_cond_init(&server.workers_done, NULL) != 0 ||
        hola_app_model_init(&server.model, config, registry, provider, db) != 0) {
        fprintf(stderr, "hola-coder: failed to initialize app-server\n");
        return 2;
    }
    hola_app_model_set_active_profile(&server.model, active_profile);

    const char *ask_user = getenv("HOLA_ASK_USER");
    if (!ask_user || strcmp(ask_user, "0") != 0)
        hola_user_input_set_handler(on_user_input, &server);

    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, in) >= 0) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (!len) continue;

        if (resolve_approval_response(&server, line)) continue;
        if (resolve_user_input_response(&server, line)) continue;

        hola_app_request_t req;
        char error[160];
        if (hola_app_request_parse(line, &req, error, sizeof(error)) != 0) {
            cJSON *root = cJSON_Parse(line);
            cJSON *id = cJSON_IsObject(root)
                ? cJSON_GetObjectItemCaseSensitive(root, "id") : NULL;
            int code = root ? JSONRPC_INVALID_REQUEST : JSONRPC_PARSE_ERROR;
            write_json(&server, hola_app_rpc_error(id, code, error));
            cJSON_Delete(root);
            continue;
        }
        dispatch_request(&server, &req);
        hola_app_request_clear(&req);
    }
    free(line);

    shutdown_server(&server);
    hola_user_input_set_handler(NULL, NULL);
    hola_app_model_destroy(&server.model);
    pthread_cond_destroy(&server.workers_done);
    pthread_mutex_destroy(&server.state_lock);
    pthread_mutex_destroy(&server.write_lock);
    return ferror(in) ? 1 : 0;
}

int hola_app_server_run(const hola_agent_config_t *config,
                        hola_tool_registry_t *registry,
                        hola_provider_t *provider,
                        hola_session_db_t *db,
                        const hola_skills_t *skills,
                        const char *active_profile) {
    return hola_app_server_run_io(config, registry, provider, db, skills, active_profile, stdin, stdout);
}
