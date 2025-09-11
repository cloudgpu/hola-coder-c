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

#include "host_timeline_map.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROVIDER "hola"

#define STREAMED_IDS 16

struct hola_host_map {
    cJSON *last_usage;
    char streamed[STREAMED_IDS][96];
    int streamed_n, streamed_next;
};

hola_host_map_t *hola_host_map_new(void) { return calloc(1, sizeof(hola_host_map_t)); }

void hola_host_map_free(hola_host_map_t *m) {
    if (!m) return;
    cJSON_Delete(m->last_usage);
    free(m);
}

static const cJSON *member(const cJSON *o, const char *key) {
    return cJSON_IsObject(o) ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
}

static const char *str(const cJSON *o, const char *key) {
    const cJSON *v = member(o, key);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : NULL;
}

static double num(const cJSON *o, const char *key, double dflt) {
    const cJSON *v = member(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : dflt;
}

static cJSON *dup(const cJSON *v) { return v ? cJSON_Duplicate((cJSON *)v, 1) : cJSON_CreateNull(); }

static int emit_timeline(cJSON *out, cJSON *item) {
    cJSON *ev = cJSON_CreateObject();
    if (!ev || !item) { cJSON_Delete(ev); cJSON_Delete(item); return 0; }
    cJSON_AddStringToObject(ev, "type", "timeline");
    cJSON_AddStringToObject(ev, "provider", PROVIDER);
    cJSON_AddItemToObject(ev, "item", item);
    cJSON_AddItemToArray(out, ev);
    return 1;
}

static int emit_simple(cJSON *out, const char *type, const char *extra_key, const char *extra_val) {
    cJSON *ev = cJSON_CreateObject();
    if (!ev) return 0;
    cJSON_AddStringToObject(ev, "type", type);
    cJSON_AddStringToObject(ev, "provider", PROVIDER);
    if (extra_key) cJSON_AddStringToObject(ev, extra_key, extra_val ? extra_val : "");
    cJSON_AddItemToArray(out, ev);
    return 1;
}

static cJSON *text_item(const char *type, const char *text, const char *message_id) {
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "type", type);
    cJSON_AddStringToObject(it, "text", text);
    if (message_id) cJSON_AddStringToObject(it, "messageId", message_id);
    return it;
}

static cJSON *tool_call(const char *call_id, const char *name, cJSON *detail, const char *status, const cJSON *error) {
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "type", "tool_call");
    cJSON_AddStringToObject(it, "callId", call_id ? call_id : "");
    cJSON_AddStringToObject(it, "name", name);
    cJSON_AddItemToObject(it, "detail", detail);
    cJSON_AddStringToObject(it, "status", status);
    cJSON_AddItemToObject(it, "error", error ? dup(error) : cJSON_CreateNull());
    return it;
}

static cJSON *unknown_detail(const cJSON *input, const cJSON *output) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "type", "unknown");
    cJSON_AddItemToObject(d, "input", input ? dup(input) : cJSON_CreateNull());
    cJSON_AddItemToObject(d, "output", output ? dup(output) : cJSON_CreateNull());
    return d;
}

static const char *tool_status(const char *s) {
    if (!s) return "running";
    if (strcmp(s, "completed") == 0) return "completed";
    if (strcmp(s, "failed") == 0 || strcmp(s, "declined") == 0) return "failed";
    return "running";
}

static int map_file_change(const cJSON *item, int completed, cJSON *out) {
    const char *id = str(item, "id");
    const cJSON *changes = member(item, "changes");
    const cJSON *first = cJSON_GetArrayItem((cJSON *)changes, 0);
    const char *status = completed ? tool_status(str(item, "status")) : "running";
    cJSON *detail;

    const char *diff = str(first, "diff");
    const char *path = str(first, "path");
    if (completed && path && diff) {
        detail = cJSON_CreateObject();
        cJSON_AddStringToObject(detail, "type", "edit");
        cJSON_AddStringToObject(detail, "filePath", path);
        cJSON_AddStringToObject(detail, "unifiedDiff", diff);
    } else {

        cJSON *files = cJSON_CreateArray();
        const cJSON *c;
        cJSON_ArrayForEach(c, changes) {
            cJSON *f = cJSON_CreateObject();
            cJSON_AddStringToObject(f, "path", str(c, "path") ? str(c, "path") : "");
            cJSON_AddStringToObject(f, "kind", str(c, "kind") ? str(c, "kind") : "modify");
            cJSON_AddItemToArray(files, f);
        }
        cJSON *io = cJSON_CreateObject();
        cJSON_AddItemToObject(io, "files", files);
        detail = unknown_detail(io, io);
        cJSON_Delete(io);
    }
    return emit_timeline(out, tool_call(id, "apply_patch", detail, status, NULL));
}

static int map_mcp_tool(const cJSON *item, int completed, cJSON *out) {
    const char *server = str(item, "server"), *tool = str(item, "tool");
    char name[160];
    snprintf(name, sizeof name, "%s.%s", server ? server : "tool", tool ? tool : "call");
    const cJSON *err = member(item, "error");
    cJSON *detail = unknown_detail(member(item, "arguments"), completed ? member(item, "result") : NULL);
    return emit_timeline(out, tool_call(str(item, "id"), name, detail,
                                        completed ? tool_status(str(item, "status")) : "running",
                                        cJSON_IsNull(err) ? NULL : err));
}

static int was_streamed(const hola_host_map_t *m, const char *id) {
    for (int i = 0; i < m->streamed_n; i++) if (strcmp(m->streamed[i], id) == 0) return 1;
    return 0;
}

static void remember_streamed(hola_host_map_t *m, const char *id) {
    if (!id || was_streamed(m, id)) return;
    snprintf(m->streamed[m->streamed_next], sizeof m->streamed[0], "%s", id);
    m->streamed_next = (m->streamed_next + 1) % STREAMED_IDS;
    if (m->streamed_n < STREAMED_IDS) m->streamed_n++;
}

static const char *readable_text(const char *text, char *buf, size_t cap) {
    if (!text || text[0] != '{') return text;
    cJSON *j = cJSON_Parse(text);
    const cJSON *e = j ? cJSON_GetObjectItemCaseSensitive(j, "error") : NULL;
    const char *msg = cJSON_IsObject(e) ? str(e, "message") : cJSON_IsString(e) ? e->valuestring : NULL;
    if (msg && *msg) {
        snprintf(buf, cap, "%s", msg);
        cJSON_Delete(j);
        return buf;
    }
    cJSON_Delete(j);
    return text;
}

static int map_item(hola_host_map_t *m, const cJSON *params, int completed, cJSON *out) {
    const cJSON *item = member(params, "item");
    const char *type = str(item, "type");
    if (!type) return 0;
    if (strcmp(type, "fileChange") == 0) return map_file_change(item, completed, out);
    if (strcmp(type, "mcpToolCall") == 0) return map_mcp_tool(item, completed, out);
    if (completed && strcmp(type, "agentMessage") == 0) {
        const char *id = str(item, "id"), *text = str(item, "text");
        char buf[1024];
        if (!text || !*text || (id && was_streamed(m, id))) return 0;
        return emit_timeline(out, text_item("assistant_message", readable_text(text, buf, sizeof buf), id));
    }
    return 0;
}

static cJSON *usage_from(const cJSON *token_usage) {
    const cJSON *last = member(token_usage, "last");
    if (!last) return NULL;
    cJSON *u = cJSON_CreateObject();
    cJSON_AddNumberToObject(u, "inputTokens", num(last, "inputTokens", 0));
    cJSON_AddNumberToObject(u, "cachedInputTokens", num(last, "cachedInputTokens", 0));
    cJSON_AddNumberToObject(u, "outputTokens", num(last, "outputTokens", 0));
    double window = num(token_usage, "modelContextWindow", 0);
    double used = num(last, "totalTokens", 0);
    if (window > 0) cJSON_AddNumberToObject(u, "contextWindowMaxTokens", window);
    if (used > 0) cJSON_AddNumberToObject(u, "contextWindowUsedTokens", used);
    return u;
}

int hola_host_map_notification(hola_host_map_t *m, const cJSON *n, cJSON *out) {
    if (!m || !n || !cJSON_IsArray(out)) return 0;
    const char *method = str(n, "method");
    const cJSON *params = member(n, "params");
    if (!method) return 0;

    if (strcmp(method, "item/reasoning/summaryTextDelta") == 0 || strcmp(method, "item/agentMessage/delta") == 0) {
        const char *delta = str(params, "delta");
        if (!delta || !*delta) return 0;
        if (method[5] == 'r') return emit_timeline(out, text_item("reasoning", delta, NULL));
        remember_streamed(m, str(params, "itemId"));
        return emit_timeline(out, text_item("assistant_message", delta, str(params, "itemId")));
    }
    if (strcmp(method, "item/started") == 0) return map_item(m, params, 0, out);
    if (strcmp(method, "item/completed") == 0) return map_item(m, params, 1, out);

    if (strcmp(method, "thread/tokenUsage/updated") == 0) {
        cJSON_Delete(m->last_usage);
        m->last_usage = dup(member(params, "tokenUsage"));
        return 0;
    }
    if (strcmp(method, "turn/started") == 0) return emit_simple(out, "turn_started", NULL, NULL);
    if (strcmp(method, "turn/completed") == 0) {
        const cJSON *turn = member(params, "turn");
        const char *status = str(turn, "status");
        if (status && strcmp(status, "failed") == 0) {
            const cJSON *e = member(turn, "error");
            const char *msg = str(e, "message");
            if (!msg && cJSON_IsString(e)) msg = e->valuestring;
            return emit_simple(out, "turn_failed", "error", msg ? msg : "Hola turn failed");
        }
        if (status && strcmp(status, "interrupted") == 0) return emit_simple(out, "turn_canceled", "reason", "interrupted");
        cJSON *ev = cJSON_CreateObject();
        cJSON_AddStringToObject(ev, "type", "turn_completed");
        cJSON_AddStringToObject(ev, "provider", PROVIDER);
        cJSON *u = m->last_usage ? usage_from(m->last_usage) : NULL;
        if (u) cJSON_AddItemToObject(ev, "usage", u);
        cJSON_AddItemToArray(out, ev);
        cJSON_Delete(m->last_usage);
        m->last_usage = NULL;
        return 1;
    }
    return 0;
}
