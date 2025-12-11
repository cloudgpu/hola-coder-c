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

#include "host_session.h"
#include "host_session_internal.h"
#include "host_agents.h"
#include "host_crypto.h"

#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const FEATURES[] = {
    "usageSources",
    "ownedSubscriptions",
    "agentRequestReceipts",
    "workspaceRequestReceipts",
    "creationLifecycle",
    "directorySync",
    "providersSnapshot",
    "providersSnapshotCwd",
    "workspaceMultiplicity",
    "projectAdd",
    "projectRemove",
    "stableProjectIdentity",
    "projectList",
    "checkoutRefresh",
    "commitsList",
    "checkoutDiscardChanges",
    "commitBaseClassification",
    "agentHistorySearch",
    "projectCreateDirectory",
    "projectGithubClone",
    "daemonDiagnostics",
    "daemonStatusRpc",
    "workspaceFileEditing", "fsEntryOps", "fsEntryDuplicate",
    "workspacePinning",
    "workspaceMarkUnread",
    "workspaceLabels", "importSession", "importSessionSearch",
    "workspaceTerminals", "terminal-restore-modes",
    "schedules",
    "attachments",
};

static const char *const PERMISSIONS[] = {
    "daemon.read",
    "daemon.manage",
    "tunnel.manage",
    "access.manage",
    "workspace.read",
    "workspace.write",
    "workspace.manage",
    "automation.manage",
    "hub.execute",
};

struct hola_host_session {
    char *server_id;
    char *hostname;
    char *version;
    char *relay_endpoint;
    char *pairing_url;
    int relay_use_tls;
    char generation[37];
    int ready;
    hola_host_store_t *store;
    hola_host_agents_t *agents;
    hola_host_client_t *client;
    hola_host_send_fn send;
    void *ctx;
    hola_host_send_binary_fn send_binary;
    int (*can_binary)(void *ctx);
    void *binary_ctx;
};

static void make_uuid(char out[37])
{
    static const char *hex = "0123456789abcdef";
    unsigned char b[16];
    int i, p = 0;

    if (hola_host_random(b, sizeof b) != 0)
        memset(b, 0, sizeof b);
    b[6] = (unsigned char)((b[6] & 0x0f) | 0x40);
    b[8] = (unsigned char)((b[8] & 0x3f) | 0x80);
    for (i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            out[p++] = '-';
        out[p++] = hex[b[i] >> 4];
        out[p++] = hex[b[i] & 15];
    }
    out[36] = '\0';
}

void hola_host_uuid(char out[37]) { make_uuid(out); }

void hola_host_session_attach_store(hola_host_session_t *s, hola_host_store_t *store) { if (s) s->store = store; }
hola_host_store_t *hola_host_session_store(const hola_host_session_t *s) { return s ? s->store : NULL; }

static int session_emit(void *ctx, const char *text, size_t len)
{
    hola_host_session_t *s = ctx;

    return s && s->send ? s->send(s->ctx, text, len) : -1;
}

void hola_host_session_attach_agents(hola_host_session_t *s, hola_host_agents_t *agents)
{
    if (!s || s->agents)
        return;
    s->agents = agents;
    if (agents)
        s->client = hola_host_agents_client_add(agents, session_emit, s);
    if (!s->client)
        s->agents = NULL;
}

hola_host_agents_t *hola_host_session_agents(const hola_host_session_t *s) { return s ? s->agents : NULL; }
hola_host_client_t *hola_host_session_client(const hola_host_session_t *s) { return s ? s->client : NULL; }
const char *hola_host_session_generation(const hola_host_session_t *s) { return s ? s->generation : ""; }

static char *dup_str(const char *v)
{
    size_t n;
    char *c;

    if (!v)
        v = "";
    n = strlen(v) + 1;
    c = malloc(n);
    if (c)
        memcpy(c, v, n);
    return c;
}

hola_host_session_t *hola_host_session_new(const hola_host_info_t *info,
                                           hola_host_send_fn send, void *ctx)
{
    hola_host_session_t *s = calloc(1, sizeof *s);

    if (!s)
        return NULL;
    s->server_id = dup_str(info ? info->server_id : NULL);
    s->hostname = dup_str(info ? info->hostname : NULL);
    s->version = dup_str(info ? info->version : NULL);
    s->relay_endpoint = dup_str(info ? info->relay_endpoint : NULL);
    s->pairing_url = dup_str(info ? info->pairing_url : NULL);
    s->relay_use_tls = info ? info->relay_use_tls : 0;
    if (!s->server_id || !s->hostname || !s->version || !s->relay_endpoint || !s->pairing_url) {
        hola_host_session_free(s);
        return NULL;
    }
    make_uuid(s->generation);
    s->send = send;
    s->ctx = ctx;
    return s;
}

void hola_host_session_set_binary_sink(hola_host_session_t *s, hola_host_send_binary_fn send, int (*can)(void *ctx), void *ctx)
{
    if (!s) return;
    s->send_binary = send;
    s->can_binary = can;
    s->binary_ctx = ctx;
}

int hola_host_session_can_binary(const hola_host_session_t *s)
{
    return s && s->send_binary && s->can_binary && s->can_binary(s->binary_ctx) ? 1 : 0;
}

int hola_host_session_send_binary(hola_host_session_t *s, const uint8_t *data, size_t len)
{
    return hola_host_session_can_binary(s) ? s->send_binary(s->binary_ctx, data, len) : -1;
}

void hola_host_session_free(hola_host_session_t *s)
{
    if (!s)
        return;
    hola_host_terminal_session_closed(s);
    if (s->agents && s->client)
        hola_host_agents_client_remove(s->agents, s->client);
    free(s->server_id);
    free(s->hostname);
    free(s->version);
    free(s->relay_endpoint);
    free(s->pairing_url);
    free(s);
}

static void send_obj(hola_host_session_t *s, cJSON *obj)
{
    char *text;

    if (!obj)
        return;
    text = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (!text)
        return;
    if (s->send)
        s->send(s->ctx, text, strlen(text));
    cJSON_free(text);
}

void hola_host_session_reply(hola_host_session_t *s, const char *reply_type, const char *request_id, cJSON *fields)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *msg, *pay;

    if (!s || !o || !reply_type || !request_id) {
        cJSON_Delete(o);
        cJSON_Delete(fields);
        return;
    }
    cJSON_AddStringToObject(o, "type", "session");
    msg = cJSON_AddObjectToObject(o, "message");
    cJSON_AddStringToObject(msg, "type", reply_type);
    pay = cJSON_AddObjectToObject(msg, "payload");
    if (!msg || !pay) {
        cJSON_Delete(o);
        cJSON_Delete(fields);
        return;
    }
    cJSON_AddStringToObject(pay, "requestId", request_id);
    if (cJSON_IsObject(fields)) {
        cJSON *it = fields->child;
        while (it) {
            cJSON *next = it->next;
            cJSON_DetachItemViaPointer(fields, it);
            cJSON_AddItemToObject(pay, it->string ? it->string : "", it);
            it = next;
        }
    }
    cJSON_Delete(fields);
    send_obj(s, o);
}

void hola_host_session_emit(hola_host_session_t *s, const char *type, cJSON *payload)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *msg;

    if (!s || !o || !type) {
        cJSON_Delete(o);
        cJSON_Delete(payload);
        return;
    }
    cJSON_AddStringToObject(o, "type", "session");
    msg = cJSON_AddObjectToObject(o, "message");
    cJSON_AddStringToObject(msg, "type", type);
    cJSON_AddItemToObject(msg, "payload", payload ? payload : cJSON_CreateObject());
    send_obj(s, o);
}

static cJSON *str_item(const char *v)
{
    return cJSON_CreateString(v ? v : "");
}

static cJSON *make_sync(const char *generation, int labels)
{
    cJSON *o = cJSON_CreateObject();

    if (!o)
        return NULL;
    if (labels) {
        cJSON_AddStringToObject(o, "mode", "snapshot");
        cJSON_AddStringToObject(o, "generation", generation);
    } else {
        cJSON_AddStringToObject(o, "generation", generation);
    }
    cJSON_AddNumberToObject(o, "headSeq", 0);
    if (!labels) {
        cJSON_AddStringToObject(o, "mode", "snapshot");
        cJSON_AddStringToObject(o, "reason", "no_cursor");
    }
    cJSON_AddArrayToObject(o, "removals");
    return o;
}

static void send_server_info(hola_host_session_t *s)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *msg, *pay, *caps, *voice, *node, *feats, *perms;
    size_t i;

    if (!o)
        return;
    cJSON_AddStringToObject(o, "type", "session");
    msg = cJSON_AddObjectToObject(o, "message");
    cJSON_AddStringToObject(msg, "type", "status");
    pay = cJSON_AddObjectToObject(msg, "payload");
    if (!msg || !pay) {
        cJSON_Delete(o);
        return;
    }
    cJSON_AddStringToObject(pay, "status", "server_info");
    cJSON_AddNumberToObject(pay, "protocolVersion", 1);
    cJSON_AddItemToObject(pay, "serverId", str_item(s->server_id));
    cJSON_AddItemToObject(pay, "hostname", str_item(s->hostname));
    cJSON_AddItemToObject(pay, "version", str_item(s->version));
    perms = cJSON_AddArrayToObject(pay, "permissions");
    for (i = 0; i < sizeof PERMISSIONS / sizeof PERMISSIONS[0]; i++)
        cJSON_AddItemToArray(perms, str_item(PERMISSIONS[i]));
    cJSON_AddFalseToObject(pay, "desktopManaged");
    caps = cJSON_AddObjectToObject(pay, "capabilities");
    voice = cJSON_AddObjectToObject(caps, "voice");
    node = cJSON_AddObjectToObject(voice, "dictation");
    cJSON_AddFalseToObject(node, "enabled");
    cJSON_AddStringToObject(node, "reason",
                            "Dictation is disabled in daemon config.");
    node = cJSON_AddObjectToObject(voice, "voice");
    cJSON_AddFalseToObject(node, "enabled");
    cJSON_AddStringToObject(node, "reason",
                            "Realtime voice is disabled in daemon config.");
    feats = cJSON_AddObjectToObject(pay, "features");
    for (i = 0; i < sizeof FEATURES / sizeof FEATURES[0]; i++)
        cJSON_AddTrueToObject(feats, FEATURES[i]);
    send_obj(s, o);
}

static const hola_host_handler_t *const HANDLER_TABLES[] = {
    HOLA_HOST_UI_HANDLERS,
    HOLA_HOST_DATA_HANDLERS,
    HOLA_HOST_AGENT_HANDLERS,
    HOLA_HOST_FILES_HANDLERS,
    HOLA_HOST_GIT_HANDLERS,
    HOLA_HOST_TERMINAL_HANDLERS,
    HOLA_HOST_SCHEDULE_HANDLERS,
};

typedef enum {
    R_SUBSCRIPTION,
    R_LABELS,
    R_USAGE,
    R_CATALOG
} reply_kind_t;

static const struct {
    const char *request;
    const char *reply;
    reply_kind_t kind;
} DISPATCH[] = {
    { "session.events.set_subscription.request",
      "session.events.set_subscription.response", R_SUBSCRIPTION },
    { "workspace.label.list.request",
      "workspace.label.list.response", R_LABELS },
    { "usage.list_reports.request",
      "usage.list_reports.response", R_USAGE },
    { "plugin.catalog.get.request",
      "plugin.catalog.get.response", R_CATALOG },
};

static const char *msg_string(const cJSON *msg, const char *key)
{
    cJSON *v;

    if (!cJSON_IsObject(msg))
        return NULL;
    v = cJSON_GetObjectItemCaseSensitive(msg, key);
    if (!cJSON_IsString(v) || !v->valuestring)
        return NULL;
    return v->valuestring;
}

static void send_request_reply(hola_host_session_t *s, const char *reply_type,
                               const char *request_id, reply_kind_t kind)
{
    cJSON *o = cJSON_CreateObject();
    cJSON *msg, *pay;
    char sub[37];

    if (!o)
        return;
    cJSON_AddStringToObject(o, "type", "session");
    msg = cJSON_AddObjectToObject(o, "message");
    cJSON_AddStringToObject(msg, "type", reply_type);
    pay = cJSON_AddObjectToObject(msg, "payload");
    if (!msg || !pay) {
        cJSON_Delete(o);
        return;
    }
    cJSON_AddStringToObject(pay, "requestId", request_id);
    switch (kind) {
    case R_SUBSCRIPTION:
        make_uuid(sub);
        cJSON_AddStringToObject(pay, "subscriptionId", sub);
        break;
    case R_LABELS:
        make_uuid(sub);
        cJSON_AddStringToObject(pay, "subscriptionId", sub);
        cJSON_AddItemToObject(pay, "labels", s->store ? hola_host_store_labels(s->store) : cJSON_CreateArray());
        cJSON_AddItemToObject(pay, "sync", make_sync(s->generation, 1));
        break;
    case R_USAGE:
        cJSON_AddNullToObject(pay, "error");
        break;
    case R_CATALOG:
        cJSON_AddArrayToObject(pay, "plugins");
        break;
    }
    send_obj(s, o);
}

int hola_host_session_handle(hola_host_session_t *s, const char *text,
                             size_t len)
{
    char *copy;
    cJSON *root;
    const char *type;
    size_t i;

    if (!s || !text)
        return 0;
    copy = malloc(len + 1);
    if (!copy)
        return 0;
    memcpy(copy, text, len);
    copy[len] = '\0';
    root = cJSON_Parse(copy);
    free(copy);
    if (!root)
        return 0;

    type = msg_string(root, "type");
    if (!type) {
        cJSON_Delete(root);
        return 0;
    }

    if (strcmp(type, "hello") == 0) {
        cJSON *pv = cJSON_GetObjectItemCaseSensitive(root, "protocolVersion");
        cJSON *rej, *acc;

        if (!cJSON_IsNumber(pv) || pv->valuedouble != 1) {
            cJSON_Delete(root);
            rej = cJSON_CreateObject();
            if (!rej)
                return -1;
            cJSON_AddStringToObject(rej, "type", "hello.rejected");
            cJSON_AddStringToObject(rej, "reason", "incompatible_protocol");
            acc = cJSON_AddArrayToObject(rej, "accepts");
            cJSON_AddItemToArray(acc, cJSON_CreateString("password"));
            send_obj(s, rej);
            return -1;
        }
        s->ready = 1;
        cJSON_Delete(root);
        send_server_info(s);
        return 0;
    }

    if (!s->ready) {
        cJSON_Delete(root);
        return 0;
    }

    if (strcmp(type, "ping") == 0) {
        cJSON *pong = cJSON_CreateObject();

        cJSON_Delete(root);
        if (!pong)
            return 0;
        cJSON_AddStringToObject(pong, "type", "pong");
        send_obj(s, pong);
        return 0;
    }

    if (strcmp(type, "session") == 0) {
        cJSON *msg = cJSON_GetObjectItemCaseSensitive(root, "message");
        const char *mtype = msg_string(msg, "type");
        const char *rid;

        if (!mtype) {
            cJSON_Delete(root);
            return 0;
        }
        if (strcmp(mtype, "client_heartbeat") == 0) {
            cJSON_Delete(root);
            return 0;
        }
        rid = msg_string(msg, "requestId");
        if (!rid) {
            hola_host_terminal_nowait(s, msg, mtype);
            cJSON_Delete(root);
            return 0;
        }
        for (i = 0; i < sizeof DISPATCH / sizeof DISPATCH[0]; i++) {
            if (strcmp(mtype, DISPATCH[i].request) == 0) {
                send_request_reply(s, DISPATCH[i].reply, rid,
                                   DISPATCH[i].kind);
                cJSON_Delete(root);
                return 0;
            }
        }
        for (size_t t = 0; t < sizeof HANDLER_TABLES / sizeof HANDLER_TABLES[0]; t++) {
            for (const hola_host_handler_t *h = HANDLER_TABLES[t]; h->request; h++) {
                if (strcmp(mtype, h->request) == 0) {
                    h->fn(s, msg, rid);
                    cJSON_Delete(root);
                    return 0;
                }
            }
        }
        if (getenv("HOLA_HOST_LOG_UNHANDLED"))
            fprintf(stderr, "[hola-host] unhandled request: %s\n", mtype);
        cJSON_Delete(root);
        return 0;
    }

    cJSON_Delete(root);
    return 0;
}

int hola_host_session_handle_binary(hola_host_session_t *s, const uint8_t *data, size_t len)
{
    if (!s || !data || !s->ready)
        return 0;
    hola_host_terminal_binary(s, data, len);
    return 0;
}

const char *hola_host_session_server_id(const hola_host_session_t *s) { return s->server_id; }
const char *hola_host_session_hostname(const hola_host_session_t *s) { return s->hostname; }
const char *hola_host_session_version(const hola_host_session_t *s) { return s->version; }
const char *hola_host_session_relay_endpoint(const hola_host_session_t *s) { return s->relay_endpoint; }
int hola_host_session_relay_use_tls(const hola_host_session_t *s) { return s->relay_use_tls; }
const char *hola_host_session_pairing_url(const hola_host_session_t *s) { return s->pairing_url; }
