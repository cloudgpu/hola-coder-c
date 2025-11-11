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

#include "host_agents.h"
#include "host_policy.h"
#include "host_session_internal.h"
#include "host_store.h"

#include <string.h>
#include <strings.h>

static const char *str_member(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static cJSON *make_sync(const char *generation, long long seq)
{
    cJSON *o = cJSON_CreateObject();

    if (!o)
        return NULL;
    cJSON_AddStringToObject(o, "generation", generation ? generation : "");
    cJSON_AddNumberToObject(o, "headSeq", (double)seq);
    cJSON_AddStringToObject(o, "mode", "snapshot");
    cJSON_AddStringToObject(o, "reason", "no_cursor");
    cJSON_AddArrayToObject(o, "removals");
    return o;
}

static cJSON *make_page(void)
{
    cJSON *p = cJSON_CreateObject();

    if (!p)
        return NULL;
    cJSON_AddNullToObject(p, "nextCursor");
    cJSON_AddNullToObject(p, "prevCursor");
    cJSON_AddFalseToObject(p, "hasMore");
    return p;
}

static void h_open_project(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    hola_host_store_t *store = hola_host_session_store(s);
    const char *cwd = str_member(msg, "cwd");
    cJSON *f = cJSON_CreateObject();
    cJSON *ws = NULL;
    int created = 0;

    if (store && cwd && *cwd && !hola_host_session_path_allowed(s, cwd)) {
        cJSON_AddNullToObject(f, "workspace");
        cJSON_AddStringToObject(f, "error", HOLA_HOST_OUTSIDE_SHARED_MSG);
        hola_host_session_reply(s, "open_project_response", rid, f);
        return;
    }
    if (store && cwd && *cwd)
        ws = hola_host_store_open_project(store, cwd, &created);
    if (ws && created)
        hola_host_agents_persist(hola_host_session_agents(s));
    if (ws)
        cJSON_AddItemToObject(f, "workspace", ws);
    else
        cJSON_AddNullToObject(f, "workspace");
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "open_project_response", rid, f);
}

static void h_fetch_agents(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    hola_host_store_t *store = hola_host_session_store(s);
    hola_host_agents_t *agents = hola_host_session_agents(s);
    const char *gen = store ? hola_host_store_generation(store)
                            : hola_host_session_generation(s);
    char sub[37];
    cJSON *f = cJSON_CreateObject();

    if (agents && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "subscribe")))
        hola_host_agents_subscribe(agents, hola_host_session_client(s), 0, sub);
    else
        hola_host_uuid(sub);
    cJSON_AddStringToObject(f, "subscriptionId", sub);
    cJSON_AddItemToObject(f, "entries", agents ? hola_host_agents_entries(agents) : cJSON_CreateArray());
    cJSON_AddItemToObject(f, "pageInfo", make_page());
    cJSON_AddItemToObject(f, "sync", make_sync(gen, agents ? hola_host_agents_head_seq(agents) : 0));
    hola_host_session_reply(s, "fetch_agents_response", rid, f);
}

static void h_project_list(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    hola_host_store_t *store = hola_host_session_store(s);
    const char *gen = store ? hola_host_store_generation(store)
                            : hola_host_session_generation(s);
    cJSON *f = cJSON_CreateObject();

    (void)msg;
    cJSON_AddItemToObject(f, "projects", store ? hola_host_store_projects(store) : cJSON_CreateArray());
    cJSON_AddItemToObject(f, "sync", make_sync(gen,
                                               store ? hola_host_store_head_seq(store) : 0));
    hola_host_session_reply(s, "project.list.response", rid, f);
}

static void h_fetch_workspaces(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    hola_host_store_t *store = hola_host_session_store(s);
    const char *gen = store ? hola_host_store_generation(store)
                            : hola_host_session_generation(s);
    hola_host_agents_t *agents = hola_host_session_agents(s);
    char sub[37];
    cJSON *f = cJSON_CreateObject();

    if (agents && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "subscribe")))
        hola_host_agents_subscribe(agents, hola_host_session_client(s), 1, sub);
    else
        hola_host_uuid(sub);
    cJSON_AddStringToObject(f, "subscriptionId", sub);
    cJSON_AddItemToObject(f, "entries", store ? hola_host_store_workspaces(store) : cJSON_CreateArray());
    cJSON_AddArrayToObject(f, "emptyProjects");
    cJSON_AddItemToObject(f, "pageInfo", make_page());
    cJSON_AddItemToObject(f, "sync", make_sync(gen,
                                               store ? hola_host_store_head_seq(store) : 0));
    hola_host_session_reply(s, "fetch_workspaces_response", rid, f);
}

static void h_fetch_history(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    hola_host_agents_t *agents = hola_host_session_agents(s);
    const char *search = str_member(msg, "search");
    cJSON *all = agents ? hola_host_agents_entries(agents) : cJSON_CreateArray();
    cJSON *keep = cJSON_CreateArray(), *e;
    cJSON *f = cJSON_CreateObject();

    cJSON_ArrayForEach(e, all) {
        if (search && *search) {
            const cJSON *ag = cJSON_GetObjectItemCaseSensitive(e, "agent");
            const cJSON *pr = cJSON_GetObjectItemCaseSensitive(e, "project");
            const char *title = str_member(ag, "title");
            const char *proj = str_member(pr, "projectName");
            if (!(title && strcasestr(title, search)) && !(proj && strcasestr(proj, search)))
                continue;
        }
        cJSON_AddItemToArray(keep, cJSON_Duplicate(e, 1));
    }
    cJSON_Delete(all);
    cJSON_AddItemToObject(f, "entries", keep);
    cJSON_AddItemToObject(f, "pageInfo", make_page());
    hola_host_session_reply(s, "fetch_agent_history_response", rid, f);
}

const hola_host_handler_t HOLA_HOST_DATA_HANDLERS[] = {
    {"open_project_request", h_open_project},
    {"fetch_agents_request", h_fetch_agents},
    {"project.list.request", h_project_list},
    {"fetch_workspaces_request", h_fetch_workspaces},
    {"fetch_agent_history_request", h_fetch_history},
    {NULL, NULL},
};
