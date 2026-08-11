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

#include "app_server_model.h"
#include "hola/message.h"
#include "hola/profile.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static hola_app_thread_t *find_locked(hola_app_model_t *model, const char *id) {
    for (hola_app_thread_t *t = model->threads; t; t = t->next)
        if (t->id && id && strcmp(t->id, id) == 0) return t;
    return NULL;
}

int hola_app_model_init(hola_app_model_t *model,
                        const hola_agent_config_t *config,
                        hola_tool_registry_t *registry,
                        hola_provider_t *provider,
                        hola_session_db_t *db) {
    if (!model || !config || !registry || !provider || !db) return -1;
    memset(model, 0, sizeof(*model));
    model->config = config;
    model->registry = registry;
    model->provider = provider;
    model->db = db;
    return pthread_mutex_init(&model->lock, NULL) == 0 ? 0 : -1;
}

static void thread_free(hola_app_thread_t *t) {
    hola_agent_destroy(t->agent);
    if (t->provider) hola_provider_destroy(t->provider);
    free(t->profile);
    free(t->active_turn_id);
    free(t->id);
    free(t);
}

void hola_app_model_destroy(hola_app_model_t *model) {
    if (!model) return;
    pthread_mutex_lock(&model->lock);
    hola_app_thread_t *t = model->threads;
    model->threads = NULL;
    pthread_mutex_unlock(&model->lock);
    while (t) {
        hola_app_thread_t *next = t->next;
        thread_free(t);
        t = next;
    }
    pthread_mutex_destroy(&model->lock);
    if (model->owned_config) hola_agent_config_free(model->owned_config);
    free(model->bound_root);
    free(model->active_profile);
}

void hola_app_model_set_active_profile(hola_app_model_t *model, const char *name) {
    if (!model) return;
    free(model->active_profile);
    model->active_profile = (name && *name) ? strdup(name) : NULL;
}

int hola_app_model_select_profile(hola_app_model_t *model, hola_app_thread_t *thread,
                                  const char *name, char *err, size_t err_size) {
    if (!model || !thread || !name || !*name) return 0;
    const char *current = thread->profile ? thread->profile : model->active_profile;
    if (current && strcmp(current, name) == 0) return 0;

    pthread_mutex_lock(&model->lock);
    bool busy = thread->turn_active;
    pthread_mutex_unlock(&model->lock);
    if (busy) {
        snprintf(err, err_size, "cannot change model while a turn is running");
        return -1;
    }

    hola_profile_t profile = {0};
    if (hola_profile_load(name, model->config->project_root, &profile) != 0) {
        hola_profile_free(&profile);
        snprintf(err, err_size, "unknown model '%s'", name);
        return -1;
    }

    hola_agent_config_t *cfg = hola_agent_config_dup(model->config);
    if (!cfg) {
        hola_profile_free(&profile);
        snprintf(err, err_size, "out of memory");
        return -1;
    }
    hola_profile_apply_to_config_ex(&profile, cfg, false);
    hola_agent_loop_apply(cfg);
    hola_profile_free(&profile);

    hola_provider_t *provider = hola_provider_create(cfg->provider_name, cfg->model,
                                                     cfg->base_url, cfg->api_key,
                                                     cfg->api_mode);
    if (!provider) {
        hola_agent_config_free(cfg);
        snprintf(err, err_size, "could not create provider for model '%s'", name);
        return -1;
    }
    const char *acct = getenv("HOLA_CODEX_ACCOUNT_ID");
    if (acct && *acct) hola_provider_set_account_id(provider, acct);

    hola_agent_t *agent = hola_agent_create(cfg, model->registry, provider, model->db);
    if (agent) hola_agent_set_allow_questions(agent, true);
    char *session_id = strdup(hola_agent_session_id(thread->agent));
    char *placeholder = agent ? strdup(hola_agent_session_id(agent)) : NULL;
    bool ok = agent && session_id && placeholder &&
              hola_agent_load_session(agent, session_id) == 0;
    if (placeholder && strcmp(placeholder, session_id ? session_id : "") != 0)
        hola_session_db_delete_session(model->db, placeholder);
    free(placeholder);
    free(session_id);
    hola_agent_config_free(cfg);
    char *label = ok ? strdup(name) : NULL;
    if (!ok || !label) {
        free(label);
        if (agent) hola_agent_destroy(agent);
        hola_provider_destroy(provider);
        snprintf(err, err_size, "could not switch to model '%s'", name);
        return -1;
    }

    hola_agent_t *old_agent = thread->agent;
    hola_provider_t *old_provider = thread->provider;
    char *old_label = thread->profile;
    thread->agent = agent;
    thread->provider = provider;
    thread->profile = label;
    hola_agent_destroy(old_agent);
    if (old_provider) hola_provider_destroy(old_provider);
    free(old_label);
    return 0;
}

int hola_app_model_bind_root(hola_app_model_t *model, const char *cwd,
                             char *err, size_t err_size) {
    if (!model || !cwd || !*cwd) return 0;
    char resolved[PATH_MAX];
    struct stat st;
    if (!realpath(cwd, resolved) || stat(resolved, &st) != 0 ||
        !S_ISDIR(st.st_mode)) {
        snprintf(err, err_size, "cwd does not exist or is not a directory: %s", cwd);
        return -1;
    }
    pthread_mutex_lock(&model->lock);
    int rc = 0;
    if (model->bound_root) {
        if (strcmp(model->bound_root, resolved) != 0) {
            snprintf(err, err_size,
                     "app-server is bound to %s; start a separate app-server for cwd %s",
                     model->bound_root, resolved);
            rc = -1;
        }
    } else if (model->threads) {

        snprintf(err, err_size,
                 "app-server already has threads rooted at %s; start a separate app-server for cwd %s",
                 model->config->project_root ? model->config->project_root : ".",
                 resolved);
        rc = -1;
    } else {
        hola_agent_config_t *copy = hola_agent_config_dup(model->config);
        char *root = strdup(resolved);
        if (!copy || !root || chdir(resolved) != 0) {
            snprintf(err, err_size, "failed to bind cwd %s", resolved);
            if (copy) hola_agent_config_free(copy);
            free(root);
            rc = -1;
        } else {
            free(copy->project_root);
            copy->project_root = strdup(resolved);
            setenv("HOLA_PROJECT_ROOT", resolved, 1);
            if (model->owned_config) hola_agent_config_free(model->owned_config);
            model->owned_config = copy;
            model->config = copy;
            model->bound_root = root;
        }
    }
    pthread_mutex_unlock(&model->lock);
    return rc;
}

hola_app_thread_t *hola_app_model_find_thread(hola_app_model_t *model,
                                              const char *thread_id) {
    if (!model || !thread_id) return NULL;
    pthread_mutex_lock(&model->lock);
    hola_app_thread_t *t = find_locked(model, thread_id);
    pthread_mutex_unlock(&model->lock);
    return t;
}

static hola_app_thread_t *attach_agent(hola_app_model_t *model, hola_agent_t *agent) {
    if (!agent) return NULL;

    hola_agent_set_allow_questions(agent, true);
    hola_app_thread_t *t = calloc(1, sizeof(*t));
    if (!t) {
        hola_agent_destroy(agent);
        return NULL;
    }
    t->agent = agent;
    t->id = strdup(hola_agent_session_id(agent));
    if (!t->id) {
        hola_agent_destroy(agent);
        free(t);
        return NULL;
    }
    pthread_mutex_lock(&model->lock);
    t->next = model->threads;
    model->threads = t;
    pthread_mutex_unlock(&model->lock);
    return t;
}

hola_app_thread_t *hola_app_model_start_thread(hola_app_model_t *model) {
    if (!model) return NULL;
    hola_agent_t *agent = hola_agent_create(model->config, model->registry,
                                            model->provider, model->db);
    return attach_agent(model, agent);
}

hola_app_thread_t *hola_app_model_resume_thread(hola_app_model_t *model,
                                                const char *thread_id) {
    if (!model || !thread_id || !*thread_id) return NULL;
    hola_app_thread_t *loaded = hola_app_model_find_thread(model, thread_id);
    if (loaded) return loaded;

    hola_agent_t *agent = hola_agent_create(model->config, model->registry,
                                            model->provider, model->db);
    if (!agent) return NULL;
    char *placeholder = strdup(hola_agent_session_id(agent));
    if (hola_agent_load_session(agent, thread_id) != 0) {
        if (placeholder) hola_session_db_delete_session(model->db, placeholder);
        free(placeholder);
        hola_agent_destroy(agent);
        return NULL;
    }
    if (placeholder && strcmp(placeholder, thread_id) != 0)
        hola_session_db_delete_session(model->db, placeholder);
    free(placeholder);
    return attach_agent(model, agent);
}

int hola_app_model_delete_thread(hola_app_model_t *model, const char *thread_id) {
    if (!model || !thread_id) return -1;
    pthread_mutex_lock(&model->lock);
    hola_app_thread_t **pp = &model->threads;
    hola_app_thread_t *victim = NULL;
    while (*pp) {
        if ((*pp)->id && strcmp((*pp)->id, thread_id) == 0) {
            if ((*pp)->turn_active) {
                pthread_mutex_unlock(&model->lock);
                return -2;
            }
            victim = *pp;
            *pp = victim->next;
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&model->lock);

    int rc = hola_session_db_delete_session(model->db, thread_id);
    if (victim) thread_free(victim);
    return rc;
}

int hola_app_model_set_name(hola_app_model_t *model, const char *thread_id,
                            const char *name) {
    return (!model || !thread_id) ? -1 :
        hola_session_db_set_title(model->db, thread_id, name ? name : "");
}

static cJSON *text_input(const char *text) {
    cJSON *input = cJSON_CreateObject();
    cJSON_AddStringToObject(input, "type", "text");
    cJSON_AddStringToObject(input, "text", text ? text : "");
    return input;
}

bool hola_app_is_file_edit_tool(const char *name) {
    return name && (!strcmp(name, "write_file") || !strcmp(name, "edit_file") ||
                    !strcmp(name, "search_replace") || !strcmp(name, "apply_patch"));
}

cJSON *hola_app_tool_call_item(const char *id, const char *tool, cJSON *args,
                               const char *status, const char *content,
                               const char *error_message) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "type", "mcpToolCall");
    cJSON_AddStringToObject(item, "id", id ? id : "");
    cJSON_AddStringToObject(item, "server", "hola");
    cJSON_AddStringToObject(item, "tool", tool ? tool : "tool");
    cJSON_AddStringToObject(item, "status", status ? status : "completed");
    cJSON_AddItemToObject(item, "arguments", args ? args : cJSON_CreateObject());
    cJSON_AddNullToObject(item, "appContext");
    cJSON_AddNullToObject(item, "mcpAppResourceUri");
    cJSON_AddNullToObject(item, "mcpAppUi");
    cJSON_AddNullToObject(item, "pluginId");
    cJSON_AddNullToObject(item, "readOnlyHint");
    if (content) {
        cJSON *r = cJSON_CreateObject();
        cJSON *arr = cJSON_CreateArray();
        cJSON *block = cJSON_CreateObject();
        cJSON_AddStringToObject(block, "type", "text");
        cJSON_AddStringToObject(block, "text", content);
        cJSON_AddItemToArray(arr, block);
        cJSON_AddItemToObject(r, "content", arr);
        cJSON_AddItemToObject(item, "result", r);
    } else {
        cJSON_AddNullToObject(item, "result");
    }
    if (error_message) {
        cJSON *error = cJSON_CreateObject();
        cJSON_AddStringToObject(error, "message", error_message);
        cJSON_AddItemToObject(item, "error", error);
    } else {
        cJSON_AddNullToObject(item, "error");
    }
    cJSON_AddNullToObject(item, "durationMs");
    return item;
}

static const hola_message_t *tool_result_for(const hola_message_t *head, const char *tool_call_id) {
    if (!tool_call_id) return NULL;
    for (const hola_message_t *m = head; m; m = m->next)
        if (m->role == HOLA_ROLE_TOOL && m->tool_call_id && !strcmp(m->tool_call_id, tool_call_id))
            return m;
    return NULL;
}

static bool replays_as_tool_call(const char *name) {
    return name && strcmp(name, "ask_user") != 0 && !hola_app_is_file_edit_tool(name);
}

static cJSON *item_from_message(const hola_message_t *m, int ordinal) {
    if (!m) return NULL;
    char id[64];
    snprintf(id, sizeof(id), "hola-item-%d", ordinal);
    if (m->role == HOLA_ROLE_USER) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", "userMessage");
        cJSON_AddStringToObject(o, "id", id);
        cJSON_AddNullToObject(o, "clientId");
        cJSON *content = cJSON_CreateArray();
        cJSON_AddItemToArray(content, text_input(m->content));
        cJSON_AddItemToObject(o, "content", content);
        return o;
    }
    if (m->role == HOLA_ROLE_ASSISTANT) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", "agentMessage");
        cJSON_AddStringToObject(o, "id", id);
        cJSON_AddStringToObject(o, "text", m->content ? m->content : "");
        cJSON_AddNullToObject(o, "phase");
        cJSON_AddNullToObject(o, "memoryCitation");
        cJSON_AddNullToObject(o, "delivery");
        cJSON_AddNullToObject(o, "questions");
        return o;
    }
    if (m->role == HOLA_ROLE_TOOL) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "type", "functionCallOutput");
        cJSON_AddStringToObject(o, "id", m->tool_call_id ? m->tool_call_id : id);
        cJSON_AddStringToObject(o, "name", m->name ? m->name : "tool");
        cJSON_AddNullToObject(o, "namespace");
        cJSON_AddStringToObject(o, "output", m->content ? m->content : "");
        return o;
    }
    return NULL;
}

static cJSON *turns_for_session(hola_app_model_t *model, const char *thread_id) {
    cJSON *turns = cJSON_CreateArray();
    hola_message_t *msgs = hola_session_db_load_thread_messages(model->db, thread_id, true);
    cJSON *turn = NULL, *items = NULL;
    int turn_no = 0, item_no = 0;

    size_t n_msgs = 0;
    for (const hola_message_t *m = msgs; m; m = m->next) n_msgs++;
    const hola_message_t **absorbed = calloc(n_msgs ? n_msgs : 1, sizeof(*absorbed));
    size_t n_absorbed = 0;
    for (hola_message_t *m = msgs; m; m = m->next) {
        if (m->role == HOLA_ROLE_SYSTEM) continue;
        if (m->role == HOLA_ROLE_TOOL && absorbed) {
            bool folded = false;
            for (size_t i = 0; i < n_absorbed && !folded; i++) folded = absorbed[i] == m;
            if (folded) continue;
        }
        if (m->role == HOLA_ROLE_USER || !turn) {
            if (turn) cJSON_AddItemToArray(turns, turn);
            char tid[96];
            snprintf(tid, sizeof(tid), "hola-turn-%d-%.*s", ++turn_no, 24, thread_id);
            turn = cJSON_CreateObject();
            items = cJSON_CreateArray();
            cJSON_AddStringToObject(turn, "id", tid);
            cJSON_AddItemToObject(turn, "items", items);
            cJSON_AddStringToObject(turn, "itemsView", "full");
            cJSON_AddStringToObject(turn, "status", "completed");
            cJSON_AddNullToObject(turn, "error");
            cJSON_AddNullToObject(turn, "startedAt");
            cJSON_AddNullToObject(turn, "completedAt");
            cJSON_AddNullToObject(turn, "durationMs");
        }
        if (m->reasoning && *m->reasoning) {
            cJSON *r = cJSON_CreateObject();
            char rid[64];
            snprintf(rid, sizeof(rid), "hola-reasoning-%d", ++item_no);
            cJSON_AddStringToObject(r, "type", "reasoning");
            cJSON_AddStringToObject(r, "id", rid);
            cJSON_AddItemToObject(r, "summary", cJSON_CreateArray());
            cJSON *body = cJSON_CreateArray();
            cJSON_AddItemToArray(body, cJSON_CreateString(m->reasoning));
            cJSON_AddItemToObject(r, "content", body);
            cJSON_AddItemToArray(items, r);
        }
        cJSON *item = item_from_message(m, ++item_no);
        if (item) cJSON_AddItemToArray(items, item);

        if (m->role == HOLA_ROLE_ASSISTANT && absorbed) {
            for (const hola_tool_call_t *tc = m->tool_calls; tc; tc = tc->next) {
                if (!replays_as_tool_call(tc->name)) continue;
                const hola_message_t *res = tool_result_for(msgs, tc->id);
                cJSON *args = (tc->arguments && cJSON_IsObject(tc->arguments))
                                  ? cJSON_Duplicate(tc->arguments, 1) : cJSON_CreateObject();
                char fallback[64];
                snprintf(fallback, sizeof(fallback), "hola-tool-%d", ++item_no);

                const char *text = res ? res->content : NULL;
                const char *status = "completed", *error = NULL;
                if (!res) {
                    status = "failed";
                    error = "no result recorded";
                } else if (hola_message_tool_failed(res)) {
                    status = "failed";
                    error = text ? text : "tool failed";
                }
                cJSON_AddItemToArray(items, hola_app_tool_call_item(
                    tc->id ? tc->id : fallback, tc->name, args, status, text, error));
                if (res && n_absorbed < n_msgs) absorbed[n_absorbed++] = res;
            }
        }
    }
    if (turn) cJSON_AddItemToArray(turns, turn);
    free(absorbed);
    hola_message_chain_free(msgs);
    return turns;
}

static const char *const THREAD_SOURCES[] = {"app-server", "coder", "repl", "chat"};
#define THREAD_SOURCE_COUNT (sizeof THREAD_SOURCES / sizeof THREAD_SOURCES[0])

static bool known_source(const char *s) {
    for (size_t i = 0; i < THREAD_SOURCE_COUNT; i++)
        if (s && strcmp(s, THREAD_SOURCES[i]) == 0) return true;
    return false;
}

static const cJSON *find_row(hola_app_model_t *model, const char *thread_id,
                             cJSON **owner) {
    for (size_t k = 0; k < THREAD_SOURCE_COUNT; k++) {
        char *raw = hola_session_db_list_recent_by_source(model->db, THREAD_SOURCES[k], 1000);
        cJSON *arr = raw ? cJSON_Parse(raw) : NULL;
        free(raw);
        if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); continue; }
        cJSON *row = NULL;
        cJSON_ArrayForEach(row, arr) {
            cJSON *id = cJSON_GetObjectItemCaseSensitive(row, "id");
            if (cJSON_IsString(id) && strcmp(id->valuestring, thread_id) == 0) {
                *owner = arr;
                return row;
            }
        }
        cJSON_Delete(arr);
    }
    return NULL;
}

static char *session_preview(hola_app_model_t *model, const char *thread_id) {
    hola_message_t *msgs = hola_session_db_load_messages(model->db, thread_id, true);
    char *out = NULL;
    for (hola_message_t *m = msgs; m; m = m->next) {
        if (m->role == HOLA_ROLE_USER && m->content && *m->content) {
            size_t n = strlen(m->content);
            if (n > 160) n = 160;
            out = malloc(n + 1);
            if (out) { memcpy(out, m->content, n); out[n] = '\0'; }
            break;
        }
    }
    hola_message_chain_free(msgs);
    return out ? out : strdup("");
}

static cJSON *thread_from_row(hola_app_model_t *model, const cJSON *row,
                              bool include_turns) {
    cJSON *idj = cJSON_GetObjectItemCaseSensitive(row, "id");
    if (!cJSON_IsString(idj)) return NULL;
    const char *id = idj->valuestring;
    cJSON *modelj = cJSON_GetObjectItemCaseSensitive(row, "model");
    cJSON *started = cJSON_GetObjectItemCaseSensitive(row, "started_at");
    cJSON *title = cJSON_GetObjectItemCaseSensitive(row, "title");
    cJSON *parent = cJSON_GetObjectItemCaseSensitive(row, "parent");
    long long ts = cJSON_IsNumber(started) ? (long long)started->valuedouble : (long long)time(NULL);
    char *preview = session_preview(model, id);

    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", id);
    cJSON_AddNullToObject(o, "environments");
    cJSON_AddNullToObject(o, "extra");
    cJSON_AddStringToObject(o, "sessionId", id);
    cJSON_AddNullToObject(o, "forkedFromId");
    if (cJSON_IsString(parent)) cJSON_AddStringToObject(o, "parentThreadId", parent->valuestring);
    else cJSON_AddNullToObject(o, "parentThreadId");
    cJSON_AddStringToObject(o, "preview", preview ? preview : "");
    cJSON_AddFalseToObject(o, "ephemeral");
    cJSON_AddNullToObject(o, "section");
    cJSON_AddNullToObject(o, "sectionEnteredAt");
    cJSON_AddNullToObject(o, "projectId");
    cJSON_AddStringToObject(o, "historyMode", "legacy");
    cJSON_AddStringToObject(o, "modelProvider",
                            model->config->provider_name ? model->config->provider_name : "hola");
    hola_app_thread_t *loaded = hola_app_model_find_thread(model, id);

    const char *model_id = loaded ? (loaded->profile ? loaded->profile : model->active_profile) : NULL;
    if (model_id)
        cJSON_AddStringToObject(o, "model", model_id);
    else if (cJSON_IsString(modelj) && *modelj->valuestring)
        cJSON_AddStringToObject(o, "model", modelj->valuestring);
    else if (model->config->model)
        cJSON_AddStringToObject(o, "model", model->config->model);
    else cJSON_AddNullToObject(o, "model");
    cJSON_AddNullToObject(o, "reasoningEffort");
    cJSON_AddNumberToObject(o, "createdAt", (double)ts);
    cJSON_AddNumberToObject(o, "updatedAt", (double)ts);
    cJSON_AddNumberToObject(o, "recencyAt", (double)ts);
    cJSON_AddStringToObject(o, "status", "idle");
    cJSON_AddNullToObject(o, "path");
    cJSON_AddStringToObject(o, "cwd",
                            model->config->project_root ? model->config->project_root : ".");
    cJSON_AddStringToObject(o, "cliVersion", "hola-coder");
    cJSON_AddStringToObject(o, "originator", "hola-coder");
    cJSON_AddStringToObject(o, "source", "appServer");
    cJSON_AddBoolToObject(o, "canAcceptDirectInput", 1);
    cJSON_AddStringToObject(o, "threadSource", "user");
    cJSON_AddNullToObject(o, "agentNickname");
    cJSON_AddNullToObject(o, "agentRole");
    cJSON_AddNullToObject(o, "gitInfo");
    if (cJSON_IsString(title) && *title->valuestring)
        cJSON_AddStringToObject(o, "name", title->valuestring);
    else cJSON_AddNullToObject(o, "name");
    cJSON_AddNullToObject(o, "daybreakEnabled");
    cJSON_AddItemToObject(o, "turns",
        include_turns ? turns_for_session(model, id) : cJSON_CreateArray());
    free(preview);
    return o;
}

cJSON *hola_app_model_thread_json(hola_app_model_t *model, const char *thread_id,
                                  bool include_turns) {
    if (!model || !thread_id) return NULL;
    cJSON *owner = NULL;
    const cJSON *row = find_row(model, thread_id, &owner);
    cJSON *out = row ? thread_from_row(model, row, include_turns) : NULL;
    cJSON_Delete(owner);
    return out;
}

static double row_started(const cJSON *row) {
    const cJSON *t = cJSON_GetObjectItemCaseSensitive((cJSON *)row, "started_at");
    return cJSON_IsNumber(t) ? t->valuedouble : 0;
}

cJSON *hola_app_model_list_threads_in(hola_app_model_t *model, int limit, const cJSON *sources) {
    if (!model) return NULL;
    if (limit <= 0) limit = 20;
    if (limit > 100) limit = 100;
    cJSON *rows = cJSON_CreateArray();
    bool any = false;
    const cJSON *src;
    cJSON_ArrayForEach(src, sources) {
        if (!cJSON_IsString(src) || !known_source(src->valuestring)) continue;
        any = true;
        char *raw = hola_session_db_list_recent_by_source(model->db, src->valuestring, limit);
        cJSON *part = raw ? cJSON_Parse(raw) : NULL;
        free(raw);
        while (cJSON_IsArray(part) && part->child) {
            cJSON *row = cJSON_DetachItemFromArray(part, 0);
            cJSON *at = rows->child;
            int idx = 0;
            while (at && row_started(at) >= row_started(row)) { at = at->next; idx++; }
            cJSON_InsertItemInArray(rows, idx, row);
        }
        cJSON_Delete(part);
    }
    if (!any) {
        cJSON_Delete(rows);
        char *raw = hola_session_db_list_recent_by_source(model->db, "app-server", limit);
        rows = raw ? cJSON_Parse(raw) : NULL;
        free(raw);
    }
    cJSON *data = cJSON_CreateArray();
    int n = 0;
    if (cJSON_IsArray(rows)) {
        cJSON *row = NULL;
        cJSON_ArrayForEach(row, rows) {
            if (n >= limit) break;
            cJSON *thread = thread_from_row(model, row, false);
            if (thread) { cJSON_AddItemToArray(data, thread); n++; }
        }
    }
    cJSON_Delete(rows);
    return data;
}

cJSON *hola_app_model_list_threads(hola_app_model_t *model, int limit) {
    return hola_app_model_list_threads_in(model, limit, NULL);
}
