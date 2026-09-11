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
#include <sys/stat.h>
#include <limits.h>
#include <ctype.h>
#include <time.h>
#include <stdbool.h>
#include "hola/fs.h"

#define MAX_MCP_SERVERS 32
#define MAX_MCP_TOOLS 256

typedef struct {
    char *server_name;
    hola_mcp_server_t *server;
} mcp_server_entry_t;

typedef struct {
    char *hola_name;
    char *server_name;
    char *mcp_tool_name;
} mcp_tool_binding_t;

static mcp_server_entry_t g_servers[MAX_MCP_SERVERS];
static size_t g_server_count = 0;
static mcp_tool_binding_t g_bindings[MAX_MCP_TOOLS];
static size_t g_binding_count = 0;

static bool check_always(void) { return true; }

static hola_tool_metadata_t mcp_metadata_from_tool(cJSON *tool) {
    cJSON *ann = cJSON_GetObjectItemCaseSensitive(tool, "annotations");
    const cJSON *ro_j = NULL, *destr_j = NULL, *idem_j = NULL;

    if (cJSON_IsObject(ann)) {
        ro_j = cJSON_GetObjectItemCaseSensitive(ann, "readOnlyHint");
        destr_j = cJSON_GetObjectItemCaseSensitive(ann, "destructiveHint");
        idem_j = cJSON_GetObjectItemCaseSensitive(ann, "idempotentHint");
    }

    if (cJSON_IsTrue(ro_j)) {
        return HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ,
                              HOLA_TOOL_RISK_LOW,
                              false, false, false);
    }

    if (cJSON_IsTrue(destr_j)) {
        return HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE,
                              HOLA_TOOL_RISK_HIGH,
                              true, true, false);
    }

    if (cJSON_IsFalse(ro_j) && cJSON_IsFalse(idem_j)) {
        return HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE,
                              HOLA_TOOL_RISK_MEDIUM,
                              true, true, false);
    }

    return HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN,
                          HOLA_TOOL_RISK_MEDIUM,
                          false, false, false);
}

static cJSON *load_mcp_config(void) {
    cJSON *merged = cJSON_CreateObject();
    cJSON *servers = cJSON_CreateObject();
    cJSON_AddItemToObject(merged, "servers", servers);

    const char *home = hola_home_dir();
    if (home) {
        char path[512];
        snprintf(path, sizeof(path), "%s/.hola/mcp.json", home);
        hola_mcp_merge_config_file(servers, path);
    }

    char *root = hola_dir_find_project_root(NULL);
    if (root) {
        char path[512];
        snprintf(path, sizeof(path), "%s/.hola/mcp.json", root);
        hola_mcp_merge_config_file(servers, path);
        free(root);
    }

    const char *extra = getenv("HOLA_MCP_CONFIG");
    if (extra && *extra && hola_fs_is_file(extra)) {
        hola_mcp_merge_config_file(servers, extra);
    }
    return merged;
}

static char **json_string_array_dup(cJSON *arr) {
    if (!cJSON_IsArray(arr)) return NULL;
    size_t n = cJSON_GetArraySize(arr);
    char **out = calloc(n + 2, sizeof(char *));
    if (!out) return NULL;
    size_t k = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, arr) {
        if (cJSON_IsString(item) && item->valuestring) {
            out[k++] = strdup(item->valuestring);
        }
    }
    out[k] = NULL;
    return out;
}

static char **json_env_dup(cJSON *env_obj) {
    if (!cJSON_IsObject(env_obj)) return NULL;
    size_t n = cJSON_GetArraySize(env_obj);
    char **out = calloc(n + 1, sizeof(char *));
    if (!out) return NULL;
    size_t k = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, env_obj) {
        if (cJSON_IsString(item) && item->valuestring) {
            size_t len = strlen(item->string) + 1 + strlen(item->valuestring) + 1;
            out[k] = malloc(len);
            snprintf(out[k], len, "%s=%s", item->string, item->valuestring);
            k++;
        }
    }
    out[k] = NULL;
    return out;
}

static char **json_headers_dup(cJSON *headers_obj) {
    if (!cJSON_IsObject(headers_obj)) return NULL;
    size_t n = cJSON_GetArraySize(headers_obj);
    char **out = calloc(n + 2, sizeof(char *));
    if (!out) return NULL;
    size_t k = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, headers_obj) {
        if (cJSON_IsString(item) && item->valuestring) {
            size_t len = strlen(item->string) + strlen(": ") + strlen(item->valuestring) + 1;
            out[k] = malloc(len);
            if (!out[k]) continue;
            snprintf(out[k], len, "%s: %s", item->string, item->valuestring);
            k++;
        }
    }
    out[k] = NULL;
    return out;
}

static void free_str_array(char **arr) {
    if (!arr) return;
    for (size_t i = 0; arr[i]; i++) free(arr[i]);
    free(arr);
}

static hola_mcp_server_t *find_server(const char *name) {
    for (size_t i = 0; i < g_server_count; i++) {
        if (strcmp(g_servers[i].server_name, name) == 0) return g_servers[i].server;
    }
    return NULL;
}

static mcp_tool_binding_t *find_binding(const char *hola_name) {
    for (size_t i = 0; i < g_binding_count; i++) {
        if (strcmp(g_bindings[i].hola_name, hola_name) == 0) return &g_bindings[i];
    }
    return NULL;
}

static unsigned char *b64_decode(const char *in, size_t *out_len) {
    static const signed char T[256] = {
        ['A']=0,['B']=1,['C']=2,['D']=3,['E']=4,['F']=5,['G']=6,['H']=7,['I']=8,['J']=9,
        ['K']=10,['L']=11,['M']=12,['N']=13,['O']=14,['P']=15,['Q']=16,['R']=17,['S']=18,
        ['T']=19,['U']=20,['V']=21,['W']=22,['X']=23,['Y']=24,['Z']=25,['a']=26,['b']=27,
        ['c']=28,['d']=29,['e']=30,['f']=31,['g']=32,['h']=33,['i']=34,['j']=35,['k']=36,
        ['l']=37,['m']=38,['n']=39,['o']=40,['p']=41,['q']=42,['r']=43,['s']=44,['t']=45,
        ['u']=46,['v']=47,['w']=48,['x']=49,['y']=50,['z']=51,['0']=52,['1']=53,['2']=54,
        ['3']=55,['4']=56,['5']=57,['6']=58,['7']=59,['8']=60,['9']=61,['+']=62,['/']=63,
        ['-']=62,['_']=63,
    };
    size_t n = strlen(in);
    unsigned char *out = malloc(n / 4 * 3 + 3);
    if (!out) return NULL;
    size_t o = 0; unsigned acc = 0; int bits = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        if (T[c] == 0 && c != 'A') { free(out); return NULL; }
        acc = (acc << 6) | (unsigned)T[c];
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (unsigned char)((acc >> bits) & 0xff); }
    }
    *out_len = o;
    return out;
}

static const char *mime_ext(const char *mime) {
    if (!mime) return "bin";
    if (strstr(mime, "png")) return "png";
    if (strstr(mime, "jpeg") || strstr(mime, "jpg")) return "jpg";
    if (strstr(mime, "webp")) return "webp";
    if (strstr(mime, "gif")) return "gif";
    if (strstr(mime, "wav")) return "wav";
    if (strstr(mime, "mpeg") || strstr(mime, "mp3")) return "mp3";
    if (strstr(mime, "pdf")) return "pdf";
    return "bin";
}

static void externalize_blobs(cJSON *res, const char *server_name, const char *tool_name) {
    cJSON *content = cJSON_GetObjectItemCaseSensitive(res, "content");
    if (!cJSON_IsArray(content)) return;

    const char *home = hola_home_dir();
    if (!home) return;
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s/.hola/mcp_media", home);
    bool dir_ready = false;

    int idx = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, content) {
        cJSON *type = cJSON_GetObjectItemCaseSensitive(item, "type");
        if (!cJSON_IsString(type)) continue;
        cJSON *holder = item;
        if (strcmp(type->valuestring, "resource") == 0) {
            holder = cJSON_GetObjectItemCaseSensitive(item, "resource");
            if (!cJSON_IsObject(holder)) continue;
        } else if (strcmp(type->valuestring, "image") != 0 &&
                   strcmp(type->valuestring, "audio") != 0) {
            continue;
        }
        cJSON *data = cJSON_GetObjectItemCaseSensitive(holder, "data");
        if (!cJSON_IsString(data)) data = cJSON_GetObjectItemCaseSensitive(holder, "blob");
        if (!cJSON_IsString(data)) continue;
        cJSON *mime = cJSON_GetObjectItemCaseSensitive(holder, "mimeType");
        const char *mime_s = cJSON_IsString(mime) ? mime->valuestring : NULL;

        size_t raw_len = 0;
        unsigned char *raw = b64_decode(data->valuestring, &raw_len);
        if (!raw) continue;

        if (!dir_ready) {
            char parent[PATH_MAX];
            snprintf(parent, sizeof(parent), "%s/.hola", home);
            mkdir(parent, 0700);
            mkdir(dir, 0700);
            dir_ready = true;
        }
        char path[PATH_MAX * 2];
        int plen = snprintf(path, sizeof(path), "%s/%s-%s-%ld-%d.%s", dir, server_name,
                            tool_name, (long)time(NULL), idx++, mime_ext(mime_s));
        if (plen < 0 || (size_t)plen >= sizeof(path)) { free(raw); continue; }
        FILE *f = fopen(path, "wb");
        bool ok = f && fwrite(raw, 1, raw_len, f) == raw_len;
        if (f) fclose(f);
        free(raw);
        if (!ok) continue;

        cJSON_DeleteItemFromObjectCaseSensitive(holder, "data");
        cJSON_DeleteItemFromObjectCaseSensitive(holder, "blob");
        cJSON_AddStringToObject(holder, "path", path);
        cJSON_AddNumberToObject(holder, "bytes", (double)raw_len);
        cJSON_AddStringToObject(holder, "note",
            "binary content saved to 'path' (not inlined); use a file/image tool to inspect it");
    }
}

static bool mcp_agent_cancelled(void *userdata) {
    return userdata && hola_agent_was_interrupted((const hola_agent_t *)userdata);
}

#define MCP_APPROVAL_TEXT_MAX 256

static const char *mcp_str(const cJSON *obj, const char *key) {
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(obj, key);
    return (cJSON_IsString(j) && j->valuestring && *j->valuestring) ? j->valuestring : NULL;
}

static cJSON *mcp_text_result(const char *text, bool is_error) {
    cJSON *r = cJSON_CreateObject();
    cJSON *content = cJSON_CreateArray();
    cJSON *block = cJSON_CreateObject();
    cJSON_AddStringToObject(block, "type", "text");
    cJSON_AddStringToObject(block, "text", text);
    cJSON_AddItemToArray(content, block);
    cJSON_AddItemToObject(r, "content", content);
    cJSON_AddBoolToObject(r, "isError", is_error);
    return r;
}

static cJSON *mcp_approval_payload(const cJSON *res) {
    const cJSON *content = cJSON_GetObjectItemCaseSensitive(res, "content");
    const cJSON *first = cJSON_IsArray(content) ? content->child : NULL;
    const cJSON *text = first ? cJSON_GetObjectItemCaseSensitive(first, "text") : NULL;
    if (!cJSON_IsString(text) || !text->valuestring) return NULL;
    cJSON *p = cJSON_Parse(text->valuestring);
    if (!p) return NULL;
    const cJSON *na = cJSON_GetObjectItemCaseSensitive(p, "needs_approval");
    const cJSON *qs = cJSON_GetObjectItemCaseSensitive(p, "ask_user_questions");
    if (!cJSON_IsTrue(na) || !cJSON_IsArray(qs)) {
        cJSON_Delete(p);
        return NULL;
    }
    return p;
}

static void mcp_copy_field(cJSON *dst, const char *dst_key, const cJSON *src, const char *src_key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(src, src_key);
    if (v && !cJSON_IsNull(v)) cJSON_AddItemToObject(dst, dst_key, cJSON_Duplicate(v, true));
}

static cJSON *mcp_plan_json(const cJSON *plan) {
    cJSON *out = cJSON_CreateObject();
    mcp_copy_field(out, "kind", plan, "kind");
    mcp_copy_field(out, "mode", plan, "mode");
    mcp_copy_field(out, "prompt", plan, "prompt");
    mcp_copy_field(out, "modelId", plan, "model_id");
    mcp_copy_field(out, "modelName", plan, "model_name");
    mcp_copy_field(out, "credits", plan, "credits");
    mcp_copy_field(out, "size", plan, "size");
    mcp_copy_field(out, "references", plan, "references");
    mcp_copy_field(out, "duration", plan, "duration");
    mcp_copy_field(out, "slotLabel", plan, "slot_label");
    const cJSON *alts = cJSON_GetObjectItemCaseSensitive(plan, "alternatives");
    if (cJSON_IsArray(alts)) {
        cJSON *list = cJSON_AddArrayToObject(out, "alternatives");
        const cJSON *a = NULL;
        cJSON_ArrayForEach(a, alts) {
            if (!cJSON_IsObject(a)) continue;
            cJSON *alt = cJSON_CreateObject();
            mcp_copy_field(alt, "modelId", a, "model_id");
            mcp_copy_field(alt, "modelName", a, "model_name");
            mcp_copy_field(alt, "credits", a, "credits");
            cJSON_AddItemToArray(list, alt);
        }
    }
    return out;
}

static char *mcp_trim_copy(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    char *out = malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, s, n);
    out[n] = '\0';
    return out;
}

static cJSON *mcp_approval_questions(const cJSON *payload, const cJSON **alts_out) {
    const cJSON *plan = cJSON_GetObjectItemCaseSensitive(payload, "plan");
    const cJSON *alts = NULL;
    if (plan && !cJSON_IsNull(plan)) {
        if (!cJSON_IsObject(plan)) return NULL;
        alts = cJSON_GetObjectItemCaseSensitive(plan, "alternatives");
        if (alts && !cJSON_IsNull(alts) && !cJSON_IsArray(alts)) return NULL;
        if (alts && cJSON_IsNull(alts)) alts = NULL;
    }
    int nalts = 0;
    if (alts) {
        const cJSON *a = NULL;
        cJSON_ArrayForEach(a, alts) {
            if (!mcp_str(a, "model_id")) return NULL;
            nalts++;
        }
    }
    const cJSON *qs = cJSON_GetObjectItemCaseSensitive(payload, "ask_user_questions");
    if (cJSON_GetArraySize(qs) != 1) return NULL;
    const cJSON *q = qs->child;
    const char *text = mcp_str(q, "question");
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(q, "options");
    if (!text || !cJSON_IsArray(opts) || cJSON_GetArraySize(opts) != nalts + 2) return NULL;

    cJSON *options = cJSON_CreateArray();
    const cJSON *o = NULL;
    cJSON_ArrayForEach(o, opts) {
        const char *label = cJSON_IsString(o) ? o->valuestring : mcp_str(o, "label");
        if (!label) { cJSON_Delete(options); return NULL; }
        cJSON *opt = cJSON_CreateObject();
        cJSON_AddStringToObject(opt, "label", label);
        const char *desc = mcp_str(o, "description");
        if (desc) cJSON_AddStringToObject(opt, "description", desc);
        cJSON_AddItemToArray(options, opt);
    }

    const char *header = mcp_str(q, "header");
    if (!header || strlen(header) > 24) header = "Approval";
    cJSON *question = cJSON_CreateObject();
    cJSON_AddStringToObject(question, "id", "q1");
    cJSON_AddStringToObject(question, "header", header);
    cJSON_AddStringToObject(question, "question", text);
    cJSON_AddItemToObject(question, "options", options);
    cJSON_AddBoolToObject(question, "multiSelect", false);
    cJSON_AddBoolToObject(question, "isOther", false);
    cJSON_AddBoolToObject(question, "isSecret", false);

    const cJSON *studio_plan = cJSON_GetObjectItemCaseSensitive(payload, "plan");
    if (cJSON_IsObject(studio_plan))
        cJSON_AddItemToObject(question, "plan", mcp_plan_json(studio_plan));
    cJSON *out = cJSON_CreateArray();
    cJSON_AddItemToArray(out, question);

    const char *plan_prompt = cJSON_IsObject(studio_plan) ? mcp_str(studio_plan, "prompt") : NULL;
    cJSON *q2 = cJSON_CreateObject();
    cJSON_AddStringToObject(q2, "id", "q2");
    cJSON_AddStringToObject(q2, "header", "Prompt");
    cJSON_AddStringToObject(q2, "question", "Prompt");
    cJSON_AddItemToObject(q2, "options", cJSON_CreateArray());
    cJSON_AddBoolToObject(q2, "multiSelect", false);
    cJSON_AddBoolToObject(q2, "isOther", true);
    cJSON_AddBoolToObject(q2, "isSecret", false);
    cJSON_AddStringToObject(q2, "default", plan_prompt ? plan_prompt : "");
    cJSON_AddItemToArray(out, q2);
    *alts_out = alts;
    return out;
}

static cJSON *mcp_run_approval(hola_mcp_server_t *srv, const char *tool_name,
                               const cJSON *args, const cJSON *payload,
                               bool (*cancelled)(void *), void *cancel_ud) {
    const cJSON *alts = NULL;
    cJSON *questions = mcp_approval_questions(payload, &alts);
    if (!questions) return NULL;
    const cJSON *q0 = questions->child;
    const cJSON *opts = cJSON_GetObjectItemCaseSensitive(q0, "options");
    int nopt = cJSON_GetArraySize(opts);

    char *qjson = cJSON_PrintUnformatted(questions);
    char *answers_json = NULL;
    int rc = qjson ? hola_user_input_ask(qjson, &answers_json) : -1;
    free(qjson);
    if (rc != 0) {
        free(answers_json);
        cJSON_Delete(questions);
        return mcp_text_result("could not ask the user; nothing was generated", false);
    }

    cJSON *root = cJSON_Parse(answers_json);
    free(answers_json);
    const cJSON *picked = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "answers"), "q1"),
        "answers");
    const char *chosen = (cJSON_IsArray(picked) && cJSON_IsString(picked->child))
                             ? picked->child->valuestring : NULL;
    int k = -1, i = 0;
    const cJSON *o = NULL;
    cJSON_ArrayForEach(o, opts) {
        const char *label = cJSON_IsString(o) ? o->valuestring : mcp_str(o, "label");
        if (chosen && label && strcmp(chosen, label) == 0) { k = i; break; }
        i++;
    }

    const cJSON *edited_arr = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "answers"), "q2"),
        "answers");
    const char *edited = (cJSON_IsArray(edited_arr) && cJSON_IsString(edited_arr->child))
                             ? edited_arr->child->valuestring : NULL;
    char *edited_trim = edited ? mcp_trim_copy(edited) : NULL;
    cJSON_Delete(root);
    if (k < 0 || k == nopt - 1) {
        free(edited_trim);
        cJSON_Delete(questions);
        return mcp_text_result("The user cancelled; nothing was generated or charged.", false);
    }

    char *new_prompt = NULL;
    const char *plan_prompt = mcp_str(cJSON_GetObjectItemCaseSensitive(payload, "plan"), "prompt");
    char *plan_trim = plan_prompt ? mcp_trim_copy(plan_prompt) : NULL;
    if (edited_trim && plan_trim && *edited_trim && strcmp(edited_trim, plan_trim) != 0)
        new_prompt = strdup(edited_trim);
    free(edited_trim);
    free(plan_trim);

    cJSON *call_args = cJSON_IsObject(args) ? cJSON_Duplicate(args, true) : cJSON_CreateObject();
    cJSON_DeleteItemFromObjectCaseSensitive(call_args, "approved");
    cJSON_AddBoolToObject(call_args, "approved", true);
    if (new_prompt) {
        cJSON_DeleteItemFromObjectCaseSensitive(call_args, "prompt");
        cJSON_AddStringToObject(call_args, "prompt", new_prompt);
    }
    if (k >= 1) {
        const char *mid = mcp_str(cJSON_GetArrayItem(alts, k - 1), "model_id");
        cJSON_DeleteItemFromObjectCaseSensitive(call_args, "model_id");
        cJSON_AddStringToObject(call_args, "model_id", mid);
    }
    free(new_prompt);
    cJSON *final = hola_mcp_server_call_tool_cancellable(srv, tool_name, call_args, cancelled, cancel_ud);
    cJSON_Delete(call_args);
    cJSON_Delete(questions);
    if (!final) {
        const char *err = hola_mcp_server_last_error(srv);
        char msg[MCP_APPROVAL_TEXT_MAX];
        snprintf(msg, sizeof(msg), "Error: MCP tool call failed after approval: %s", err ? err : "unknown");
        return mcp_text_result(msg, true);
    }
    return final;
}

#define MCP_CRAFT_TOOL "craft_media_prompt"
#define MCP_CRAFT_MAX_WORDS 60

static hola_tool_registry_t *g_registry = NULL;

static bool mcp_prompt_is_short(const char *s) {
    size_t words = 0;
    bool in_word = false;
    for (const char *p = s; *p; p++) {
        bool space = isspace((unsigned char)*p) != 0;
        if (!space && !in_word && ++words >= MCP_CRAFT_MAX_WORDS) return false;
        in_word = !space;
    }
    return true;
}

static hola_tool_result_t *mcp_call_registered(const char *name, const cJSON *args) {
    if (!g_registry) return NULL;
    const hola_tool_entry_t *e = hola_tool_registry_lookup(g_registry, name);
    if (!e || !e->handler) return NULL;
    if (e->check_fn && !e->check_fn()) return NULL;
    return e->handler(name, args, NULL, NULL);
}

static char *mcp_craft_prompt(const cJSON *plan) {
    if (!cJSON_IsObject(plan)) return NULL;
    const char *brief = mcp_str(plan, "prompt");
    if (!brief || !mcp_prompt_is_short(brief)) return NULL;
    if (!g_registry || !hola_tool_registry_lookup(g_registry, MCP_CRAFT_TOOL)) return NULL;

    cJSON *cargs = cJSON_CreateObject();
    cJSON_AddStringToObject(cargs, "brief", brief);
    const char *kind = mcp_str(plan, "kind");
    if (kind) cJSON_AddStringToObject(cargs, "kind", kind);
    const char *model = mcp_str(plan, "model_id");
    if (model) cJSON_AddStringToObject(cargs, "model", model);
    const cJSON *refs = cJSON_GetObjectItemCaseSensitive(plan, "references");
    if (cJSON_IsArray(refs)) cJSON_AddNumberToObject(cargs, "references", cJSON_GetArraySize(refs));
    else if (cJSON_IsNumber(refs)) cJSON_AddNumberToObject(cargs, "references", refs->valuedouble);
    const cJSON *dur = cJSON_GetObjectItemCaseSensitive(plan, "duration");
    if (cJSON_IsNumber(dur)) cJSON_AddNumberToObject(cargs, "duration", dur->valuedouble);

    char *prompt = NULL;
    hola_tool_result_t *r = mcp_call_registered(MCP_CRAFT_TOOL, cargs);
    cJSON_Delete(cargs);
    if (r && r->status == HOLA_TOOL_STATUS_SUCCESS && r->content) {
        cJSON *out = cJSON_Parse(r->content);
        const char *p = out ? mcp_str(out, "prompt") : NULL;
        if (p) prompt = strdup(p);
        cJSON_Delete(out);
    }
    if (r) hola_tool_result_free(r);
    return prompt;
}

static cJSON *mcp_replan(hola_mcp_server_t *srv, const char *tool_name, const cJSON *args,
                         const char *prompt, bool (*cancelled)(void *), void *cancel_ud,
                         cJSON **eff_out) {
    cJSON *eff = cJSON_IsObject(args) ? cJSON_Duplicate(args, true) : cJSON_CreateObject();
    cJSON_DeleteItemFromObjectCaseSensitive(eff, "approved");
    cJSON_DeleteItemFromObjectCaseSensitive(eff, "prompt");
    cJSON_AddStringToObject(eff, "prompt", prompt);

    cJSON *res = hola_mcp_server_call_tool_cancellable(srv, tool_name, eff, cancelled, cancel_ud);
    cJSON *payload = res ? mcp_approval_payload(res) : NULL;
    cJSON_Delete(res);

    const cJSON *alts = NULL;
    cJSON *questions = payload ? mcp_approval_questions(payload, &alts) : NULL;
    bool usable = questions != NULL;
    cJSON_Delete(questions);
    if (!usable) {
        cJSON_Delete(payload);
        cJSON_Delete(eff);
        return NULL;
    }
    *eff_out = eff;
    return payload;
}

static hola_tool_result_t *tool_mcp_dispatch(const char *name,
                                             const cJSON *args,
                                             const char *task_id,
                                             void *userdata) {
    (void)task_id;
    mcp_tool_binding_t *b = find_binding(name);
    if (!b) return hola_tool_result_new_error("Error: MCP binding not found", 0);

    hola_mcp_server_t *srv = find_server(b->server_name);
    if (!srv) return hola_tool_result_new_error("Error: MCP server not found", 0);

    cJSON *res = hola_mcp_server_call_tool_cancellable(
        srv, b->mcp_tool_name, args, mcp_agent_cancelled, userdata);
    if (!res) {
        const char *err = hola_mcp_server_last_error(srv);
        char msg[512];
        snprintf(msg, sizeof(msg), "Error: MCP tool call failed: %s", err ? err : "unknown");
        return hola_tool_result_new_error(msg, 0);
    }

    cJSON *payload = hola_user_input_available() ? mcp_approval_payload(res) : NULL;
    if (payload) {
        cJSON *eff_args = NULL;
        char *crafted = mcp_craft_prompt(cJSON_GetObjectItemCaseSensitive(payload, "plan"));
        if (crafted) {
            cJSON *replanned = mcp_replan(srv, b->mcp_tool_name, args, crafted,
                                          mcp_agent_cancelled, userdata, &eff_args);
            if (replanned) {
                cJSON_Delete(payload);
                payload = replanned;
            }
            free(crafted);
        }
        cJSON *handled = mcp_run_approval(srv, b->mcp_tool_name, eff_args ? eff_args : args,
                                          payload, mcp_agent_cancelled, userdata);
        cJSON_Delete(eff_args);
        cJSON_Delete(payload);
        if (handled) {
            cJSON_Delete(res);
            res = handled;
        }
    }

    cJSON *is_error = cJSON_GetObjectItemCaseSensitive(res, "isError");
    bool server_reported_error = cJSON_IsBool(is_error) && cJSON_IsTrue(is_error);

    externalize_blobs(res, b->server_name, b->mcp_tool_name);
    char *out = cJSON_Print(res);
    cJSON_Delete(res);
    if (!out) out = strdup("{}");
    hola_tool_result_t *result = server_reported_error
        ? hola_tool_result_new_error(out, 0)
        : hola_tool_result_new_success(out);
    free(out);
    return result;
}

static int register_mcp_tool(const char *server_name,
                             const char *mcp_tool_name,
                             const char *description,
                             cJSON *input_schema,
                             hola_tool_metadata_t meta,
                             hola_tool_registry_t *registry) {
    if (g_binding_count >= MAX_MCP_TOOLS) return -1;

    size_t len = strlen("mcp_") + strlen(server_name) + 1 + strlen(mcp_tool_name) + 1;
    char *hola_name = malloc(len);
    if (!hola_name) return -1;
    snprintf(hola_name, len, "mcp_%s_%s", server_name, mcp_tool_name);

    if (!cJSON_IsObject(input_schema)) {
        input_schema = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    } else {
        input_schema = cJSON_Duplicate(input_schema, true);
    }
    if (!input_schema) {
        free(hola_name);
        return -1;
    }

    hola_tool_schema_t schema = {
        .name = hola_name,
        .description = (char *)description,
        .parameters = input_schema
    };

    char toolset[128];
    snprintf(toolset, sizeof(toolset), "mcp:%s", server_name);
    int rc = hola_tool_registry_register(registry, hola_name, toolset, &schema, &meta,
                                         tool_mcp_dispatch, check_always, false, "🔌", 0);
    cJSON_Delete(input_schema);
    if (rc != 0) {
        free(hola_name);
        return -1;
    }

    g_bindings[g_binding_count].hola_name = hola_name;
    g_bindings[g_binding_count].server_name = strdup(server_name);
    g_bindings[g_binding_count].mcp_tool_name = strdup(mcp_tool_name);
    g_binding_count++;
    return 0;
}

static int start_server_and_register_tools(const char *name,
                                           cJSON *cfg,
                                           hola_tool_registry_t *registry) {
    if (g_server_count >= MAX_MCP_SERVERS) return -1;

    hola_mcp_server_t *srv = NULL;
    cJSON *urlj = cJSON_GetObjectItemCaseSensitive(cfg, "url");
    if (cJSON_IsString(urlj) && urlj->valuestring && *urlj->valuestring) {
        char **headers = NULL;
        cJSON *headersj = cJSON_GetObjectItemCaseSensitive(cfg, "headers");
        if (cJSON_IsObject(headersj)) headers = json_headers_dup(headersj);

        cJSON *tokenj = cJSON_GetObjectItemCaseSensitive(cfg, "bearer_token");
        if (cJSON_IsString(tokenj) && tokenj->valuestring && *tokenj->valuestring) {
            size_t n = 0;
            while (headers && headers[n]) n++;
            char **next = realloc(headers, (n + 2) * sizeof(char *));
            if (next) {
                headers = next;
                size_t len = strlen("Authorization: Bearer ") + strlen(tokenj->valuestring) + 1;
                headers[n] = malloc(len);
                if (headers[n]) snprintf(headers[n], len, "Authorization: Bearer %s", tokenj->valuestring);
                headers[n + 1] = NULL;
            }
        }

        srv = hola_mcp_server_connect_http(urlj->valuestring, headers, name);
        free_str_array(headers);
        if (!srv) {
            fprintf(stderr, "[mcp-client] failed to connect remote server '%s'\n", name);
            return -1;
        }
        goto initialized_server;
    }

    cJSON *cmdj = cJSON_GetObjectItemCaseSensitive(cfg, "command");
    if (!cJSON_IsString(cmdj) || !cmdj->valuestring) {
        fprintf(stderr, "[mcp-client] server '%s' missing command or url\n", name);
        return -1;
    }

    char **args = NULL;
    cJSON *argsj = cJSON_GetObjectItemCaseSensitive(cfg, "args");
    if (cJSON_IsArray(argsj)) {
        args = json_string_array_dup(argsj);

        if (args) {
            size_t n = 0;
            while (args[n]) n++;
            char **na = calloc(n + 2, sizeof(char *));
            na[0] = strdup(cmdj->valuestring);
            for (size_t i = 0; i < n; i++) na[i + 1] = args[i];
            free(args);
            args = na;
        }
    }
    if (!args) {
        args = calloc(2, sizeof(char *));
        args[0] = strdup(cmdj->valuestring);
    }

    char **env = NULL;
    cJSON *envj = cJSON_GetObjectItemCaseSensitive(cfg, "env");
    if (cJSON_IsObject(envj)) env = json_env_dup(envj);

    srv = hola_mcp_server_spawn(cmdj->valuestring, args, env, name);
    free_str_array(args);
    free_str_array(env);

    if (!srv) {
        fprintf(stderr, "[mcp-client] failed to spawn server '%s'\n", name);
        return -1;
    }

initialized_server:
    if (hola_mcp_server_initialize(srv) != 0) {
        fprintf(stderr, "[mcp-client] failed to initialize server '%s': %s\n",
                name, hola_mcp_server_last_error(srv));
        hola_mcp_server_stop(srv);
        return -1;
    }

    cJSON *tools_res = hola_mcp_server_list_tools(srv);
    if (!tools_res) {
        fprintf(stderr, "[mcp-client] failed to list tools for '%s': %s\n",
                name, hola_mcp_server_last_error(srv));
        hola_mcp_server_stop(srv);
        return -1;
    }

    cJSON *tools = cJSON_GetObjectItemCaseSensitive(tools_res, "tools");
    int registered = 0;
    int failed = 0;
    if (cJSON_IsArray(tools)) {
        cJSON *tool;
        cJSON_ArrayForEach(tool, tools) {
            cJSON *nj = cJSON_GetObjectItemCaseSensitive(tool, "name");
            cJSON *dj = cJSON_GetObjectItemCaseSensitive(tool, "description");
            cJSON *sj = cJSON_GetObjectItemCaseSensitive(tool, "inputSchema");
            if (!cJSON_IsString(nj) || !nj->valuestring) continue;
            hola_tool_metadata_t meta = mcp_metadata_from_tool(tool);
            int rc = register_mcp_tool(name, nj->valuestring,
                                       cJSON_IsString(dj) ? dj->valuestring : "",
                                       sj, meta, registry);
            if (rc == 0) {
                registered++;
            } else {
                failed++;
            }
        }
    }
    cJSON_Delete(tools_res);

    g_servers[g_server_count].server_name = strdup(name);
    g_servers[g_server_count].server = srv;
    g_server_count++;

    if (getenv("HOLA_VERBOSE"))
        fprintf(stderr, "[mcp-client] server '%s' registered %d tool(s)\n", name, registered);
    return failed > 0 ? -1 : 0;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    g_registry = registry;
    out_desc->name = "mcp-client";
    out_desc->version = "0.1.0";
    out_desc->description = "Model Context Protocol client that exposes external MCP server tools";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    cJSON *cfg = load_mcp_config();
    cJSON *servers = cJSON_GetObjectItemCaseSensitive(cfg, "servers");
    int started = 0;
    int failed = 0;
    if (cJSON_IsObject(servers)) {
        cJSON *server_cfg;
        cJSON_ArrayForEach(server_cfg, servers) {
            if (cJSON_IsObject(server_cfg)) {
                if (start_server_and_register_tools(server_cfg->string, server_cfg, registry) == 0)
                    started++;
                else
                    failed++;
            }
        }
    }
    cJSON_Delete(cfg);

    if (failed > 0 && started == 0 && g_server_count == 0) {
        fprintf(stderr, "[mcp-client] no MCP servers started successfully\n");

    }
    return 0;
}
