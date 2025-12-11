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
#include "host_session_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *str_member(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_IsObject(obj) ? cJSON_GetObjectItemCaseSensitive((cJSON *)obj, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static void iso_now(char out[32])
{
    struct timespec ts;
    struct tm tm;
    size_t n;

    clock_gettime(CLOCK_REALTIME, &ts);
    gmtime_r(&ts.tv_sec, &tm);
    n = strftime(out, 32, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(out + n, 32 - n, ".%03ldZ", ts.tv_nsec / 1000000);
}

static cJSON *tpl(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    return j ? j : cJSON_CreateObject();
}

static void add_str(cJSON *o, const char *key, const char *v)
{
    cJSON_AddStringToObject(o, key, v ? v : "");
}

static void h_checkout_pr_status(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = tpl("{\"status\":null,\"githubFeaturesEnabled\":false,\"authState\":\"no_remote\",\"error\":null}");
    add_str(f, "cwd", str_member(msg, "cwd"));
    hola_host_session_reply(s, "checkout_pr_status_response", rid, f);
}

static void h_workspace_setup_status(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = cJSON_CreateObject();

    add_str(f, "workspaceId", str_member(msg, "workspaceId"));
    cJSON_AddNullToObject(f, "snapshot");
    hola_host_session_reply(s, "workspace_setup_status_response", rid, f);
}

static void h_get_daemon_config(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    (void)msg;
    cJSON *f = cJSON_CreateObject();
    cJSON *cfg = tpl(
        "{\"relay\":{\"enabled\":true},\"mcp\":{\"enabled\":false,\"injectIntoAgents\":false},"
        "\"hostnames\":[],\"cors\":{\"allowedOrigins\":[]},\"trustedProxies\":[\"loopback\"],"
        "\"git\":{\"maxProcessesPerSecond\":64,\"maxProcessConcurrency\":8},"
        "\"app\":{\"baseUrl\":\"https://workspace.cloudgpu.io\"},\"browserTools\":{\"enabled\":false},"
        "\"providers\":{\"hola\":{\"extends\":\"codex\",\"label\":\"Hola Coder\"}},"
        "\"metadataGeneration\":{\"providers\":[]},\"autoArchiveAfterMerge\":false,"
        "\"enableTerminalAgentHooks\":false,\"appendSystemPrompt\":\"\",\"terminalProfiles\":[],"
        "\"skills\":{},\"pluginsEnabled\":false,\"plugins\":{}}");
    cJSON_AddItemToObject(f, "config", cfg);
    hola_host_session_reply(s, "get_daemon_config_response", rid, f);
}

static void h_daemon_status(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    (void)msg;
    cJSON *f = cJSON_CreateObject();
    cJSON *relay = cJSON_CreateObject();
    cJSON *providers = cJSON_CreateArray();
    cJSON *hola = cJSON_CreateObject();
    const char *ep = hola_host_session_relay_endpoint(s);
    int tls = hola_host_session_relay_use_tls(s) != 0;

    add_str(f, "serverId", hola_host_session_server_id(s));
    add_str(f, "version", hola_host_session_version(s));
    cJSON_AddNumberToObject(f, "pid", (double)getpid());
    add_str(f, "nodePath", "");
    cJSON_AddNullToObject(f, "startedAt");
    cJSON_AddNullToObject(f, "listen");
    cJSON_AddBoolToObject(relay, "enabled", ep[0] != 0);
    add_str(relay, "endpoint", ep);
    add_str(relay, "publicEndpoint", ep);
    cJSON_AddBoolToObject(relay, "useTls", tls);
    cJSON_AddBoolToObject(relay, "publicUseTls", tls);
    cJSON_AddItemToObject(f, "relay", relay);
    add_str(hola, "provider", "hola");
    cJSON_AddBoolToObject(hola, "available", 1);
    cJSON_AddItemToArray(providers, hola);
    cJSON_AddItemToObject(f, "providers", providers);
    hola_host_session_reply(s, "daemon.get_status.response", rid, f);
}

static void h_pairing_offer(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    (void)msg;
    cJSON *f = cJSON_CreateObject();

    add_str(f, "url", hola_host_session_pairing_url(s));
    cJSON_AddNullToObject(f, "qr");
    cJSON_AddBoolToObject(f, "relayEnabled", hola_host_session_relay_endpoint(s)[0] != 0);
    hola_host_session_reply(s, "daemon.get_pairing_offer.response", rid, f);
}

static void h_diagnostics(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    (void)msg;
    cJSON *f = cJSON_CreateObject();
    char buf[1024];

    snprintf(buf, sizeof buf,
             "Hola host\n  Host: %s\n  Server id: %s\n  Version: %s\n  Relay: %s (%s)\n  Agent: hola-coder (app server)",
             hola_host_session_hostname(s), hola_host_session_server_id(s), hola_host_session_version(s),
             hola_host_session_relay_endpoint(s)[0] ? hola_host_session_relay_endpoint(s) : "off",
             hola_host_session_relay_use_tls(s) ? "tls" : "plain");
    add_str(f, "diagnostic", buf);
    hola_host_session_reply(s, "diagnostics.response", rid, f);
}

static const char HOLA_PROVIDER_ENTRY[] =
    "{\"provider\":\"hola\",\"status\":\"ready\",\"enabled\":true,\"source\":\"custom\",\"label\":\"Hola Coder\","
    "\"description\":\"Hola, the CloudGPU coding agent\",\"defaultModeId\":\"auto\","
    "\"models\":[{\"id\":\"hola-default\",\"label\":\"Hola\",\"description\":\"Your default Hola profile\","
    "\"isDefault\":true,\"metadata\":{\"model\":\"hola-default\"}}],"
    "\"modes\":[{\"id\":\"auto\",\"label\":\"Hola permissions\","
    "\"description\":\"Approval rules come from your Hola configuration on this computer.\","
    "\"icon\":\"Shield\",\"colorTier\":\"moderate\"}]}";

static void h_get_providers_snapshot(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    char now[32];
    cJSON *f = cJSON_CreateObject(), *fetched, *compact, *entries;
    const char *cwd = str_member(msg, "cwd");

    iso_now(now);
    if (cwd) add_str(f, "cwd", cwd);
    add_str(f, "generatedAt", now);
    cJSON_AddArrayToObject(f, "entries");
    add_str(f, "snapshotHash", "hola-static-snapshot-v1-0000000000000000000");
    fetched = cJSON_AddObjectToObject(f, "fetchedAt");
    add_str(fetched, "hola", now);
    compact = cJSON_AddObjectToObject(f, "compactSnapshot");
    entries = cJSON_AddArrayToObject(compact, "entries");
    cJSON *entry = tpl(HOLA_PROVIDER_ENTRY);
    cJSON *models = hola_host_agents_models(hola_host_session_agents(s));
    if (models && cJSON_GetArraySize(models) > 0)
        cJSON_ReplaceItemInObjectCaseSensitive(entry, "models", models);
    else
        cJSON_Delete(models);
    cJSON_AddItemToArray(entries, entry);
    cJSON_AddArrayToObject(compact, "thinkingSets");
    hola_host_session_reply(s, "get_providers_snapshot_response", rid, f);
}

static cJSON *current_models(hola_host_session_t *s)
{
    cJSON *models = hola_host_agents_models(hola_host_session_agents(s));

    if (models && cJSON_GetArraySize(models) > 0)
        return models;
    cJSON_Delete(models);
    return cJSON_CreateArray();
}

static void h_list_provider_models(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    char now[32];
    cJSON *f = cJSON_CreateObject();

    iso_now(now);
    add_str(f, "provider", str_member(msg, "provider"));
    cJSON_AddItemToObject(f, "models", current_models(s));
    cJSON_AddNullToObject(f, "error");
    add_str(f, "fetchedAt", now);
    hola_host_session_reply(s, "list_provider_models_response", rid, f);
}

static void h_list_provider_modes(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    char now[32];
    cJSON *f = cJSON_CreateObject(), *entry = tpl(HOLA_PROVIDER_ENTRY);

    iso_now(now);
    add_str(f, "provider", str_member(msg, "provider"));
    cJSON_AddItemToObject(f, "modes", cJSON_DetachItemFromObjectCaseSensitive(entry, "modes"));
    cJSON_Delete(entry);
    cJSON_AddNullToObject(f, "error");
    add_str(f, "fetchedAt", now);
    hola_host_session_reply(s, "list_provider_modes_response", rid, f);
}

static void h_list_available_providers(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    char now[32];
    cJSON *f = cJSON_CreateObject(), *arr = cJSON_AddArrayToObject(f, "providers");
    cJSON *p = cJSON_CreateObject();

    (void)msg;
    iso_now(now);
    add_str(p, "provider", "hola");
    cJSON_AddTrueToObject(p, "available");
    cJSON_AddItemToArray(arr, p);
    cJSON_AddNullToObject(f, "error");
    add_str(f, "fetchedAt", now);
    hola_host_session_reply(s, "list_available_providers_response", rid, f);
}

static void h_file_upload(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = cJSON_CreateObject();

    (void)msg;
    cJSON_AddNullToObject(f, "file");
    add_str(f, "error", "Uploading files is not supported on this computer yet. Attach images instead, or put the file in the project folder.");
    hola_host_session_reply(s, "file.upload.response", rid, f);
}

static void h_refresh_providers_snapshot(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = cJSON_CreateObject();

    (void)msg;
    cJSON_AddTrueToObject(f, "acknowledged");
    hola_host_session_reply(s, "refresh_providers_snapshot_response", rid, f);
}

static void h_list_commands(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = cJSON_CreateObject();

    add_str(f, "agentId", str_member(msg, "agentId"));
    cJSON_AddArrayToObject(f, "commands");
    cJSON_AddNullToObject(f, "error");
    hola_host_session_reply(s, "list_commands_response", rid, f);
}

static void h_list_provider_features(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    char now[32];
    cJSON *f = cJSON_CreateObject();
    const cJSON *draft = cJSON_IsObject(msg) ? cJSON_GetObjectItemCaseSensitive((cJSON *)msg, "draftConfig") : NULL;

    iso_now(now);
    add_str(f, "provider", str_member(draft, "provider"));
    cJSON_AddArrayToObject(f, "features");
    cJSON_AddNullToObject(f, "error");
    add_str(f, "fetchedAt", now);
    hola_host_session_reply(s, "list_provider_features_response", rid, f);
}

static void h_subscription_release(hola_host_session_t *s, const cJSON *msg, const char *rid)
{
    cJSON *f = cJSON_CreateObject();

    hola_host_git_drop_subscription(s, str_member(msg, "subscriptionId"));

    add_str(f, "subscriptionId", str_member(msg, "subscriptionId"));
    hola_host_session_reply(s, "subscription.release.response", rid, f);
}

const hola_host_handler_t HOLA_HOST_UI_HANDLERS[] = {
    {"checkout_pr_status_request", h_checkout_pr_status},
    {"workspace_setup_status_request", h_workspace_setup_status},
    {"get_daemon_config_request", h_get_daemon_config},
    {"daemon.get_status.request", h_daemon_status},
    {"daemon.get_pairing_offer.request", h_pairing_offer},
    {"diagnostics.request", h_diagnostics},
    {"get_providers_snapshot_request", h_get_providers_snapshot},
    {"list_provider_features_request", h_list_provider_features},
    {"list_provider_models_request", h_list_provider_models},
    {"list_provider_modes_request", h_list_provider_modes},
    {"list_available_providers_request", h_list_available_providers},
    {"refresh_providers_snapshot_request", h_refresh_providers_snapshot},
    {"file.upload.request", h_file_upload},
    {"list_commands_request", h_list_commands},
    {"subscription.release.request", h_subscription_release},
    {NULL, NULL},
};
