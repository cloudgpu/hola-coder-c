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

#include "../src/app_server_model.h"
#include "hola/message.h"
#include "hola/session_db.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) {     fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void model_open(hola_app_model_t *m, const hola_agent_config_t *cfg) {
    memset(m, 0, sizeof(*m));
    m->config = cfg;
    pthread_mutex_init(&m->lock, NULL);
}

static int test_bind_root(void) {
    char base[] = "/tmp/hola-bind-XXXXXX";
    CHECK(mkdtemp(base) != NULL);
    char a[PATH_MAX], b[PATH_MAX], real_a[PATH_MAX], launch[PATH_MAX];
    snprintf(a, sizeof(a), "%s/a", base);
    snprintf(b, sizeof(b), "%s/b", base);
    CHECK(mkdir(a, 0755) == 0 && mkdir(b, 0755) == 0);
    CHECK(realpath(a, real_a) != NULL);
    CHECK(getcwd(launch, sizeof(launch)) != NULL);

    hola_agent_config_t *base_cfg = hola_agent_config_default();
    hola_app_model_t m;
    model_open(&m, base_cfg);
    char err[512] = "";

    CHECK(hola_app_model_bind_root(&m, "/nonexistent/hola-bind", err, sizeof(err)) != 0);
    CHECK(strstr(err, "does not exist") != NULL);
    CHECK(m.bound_root == NULL);

    char file[PATH_MAX];
    snprintf(file, sizeof(file), "%s/f", base);
    FILE *fp = fopen(file, "w");
    CHECK(fp != NULL);
    fclose(fp);
    CHECK(hola_app_model_bind_root(&m, file, err, sizeof(err)) != 0);

    CHECK(hola_app_model_bind_root(&m, NULL, err, sizeof(err)) == 0);
    CHECK(m.bound_root == NULL);

    CHECK(hola_app_model_bind_root(&m, a, err, sizeof(err)) == 0);
    CHECK(m.bound_root && strcmp(m.bound_root, real_a) == 0);
    CHECK(m.config != base_cfg);
    CHECK(m.config->project_root && strcmp(m.config->project_root, real_a) == 0);
    char now[PATH_MAX];
    CHECK(getcwd(now, sizeof(now)) && strcmp(now, real_a) == 0);
    const char *env = getenv("HOLA_PROJECT_ROOT");
    CHECK(env && strcmp(env, real_a) == 0);

    CHECK(hola_app_model_bind_root(&m, a, err, sizeof(err)) == 0);
    CHECK(hola_app_model_bind_root(&m, b, err, sizeof(err)) != 0);
    CHECK(strstr(err, "bound to") != NULL);
    CHECK(m.config->project_root && strcmp(m.config->project_root, real_a) == 0);

    hola_app_model_destroy(&m);
    hola_agent_config_free(base_cfg);
    CHECK(chdir(launch) == 0);
    rmdir(a);
    rmdir(b);
    unlink(file);
    rmdir(base);
    return 0;
}

static int test_select_profile_refusals(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_app_model_t m;
    model_open(&m, cfg);
    hola_app_model_set_active_profile(&m, "launch");
    hola_app_thread_t t;
    memset(&t, 0, sizeof(t));
    char err[256] = "";

    CHECK(hola_app_model_select_profile(&m, &t, NULL, err, sizeof(err)) == 0);
    CHECK(hola_app_model_select_profile(&m, &t, "", err, sizeof(err)) == 0);
    CHECK(hola_app_model_select_profile(&m, &t, "launch", err, sizeof(err)) == 0);
    t.profile = strdup("mine");
    CHECK(hola_app_model_select_profile(&m, &t, "mine", err, sizeof(err)) == 0);

    t.turn_active = true;
    CHECK(hola_app_model_select_profile(&m, &t, "other", err, sizeof(err)) == -1);
    CHECK(strstr(err, "turn is running") != NULL);
    t.turn_active = false;

    CHECK(hola_app_model_select_profile(&m, &t, "no-such-profile-xyz", err, sizeof(err)) == -1);
    CHECK(strstr(err, "unknown model 'no-such-profile-xyz'") != NULL);
    CHECK(t.agent == NULL && t.provider == NULL);
    CHECK(t.profile && strcmp(t.profile, "mine") == 0);

    free(t.profile);
    hola_app_model_destroy(&m);
    hola_agent_config_free(cfg);
    return 0;
}

static cJSON *item_of_type_tool(cJSON *items, const char *tool) {
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        cJSON *type = cJSON_GetObjectItemCaseSensitive(it, "type");
        cJSON *name = cJSON_GetObjectItemCaseSensitive(it, "tool");
        if (cJSON_IsString(type) && strcmp(type->valuestring, "mcpToolCall") == 0 &&
            cJSON_IsString(name) && strcmp(name->valuestring, tool) == 0)
            return it;
    }
    return NULL;
}

static int count_items(cJSON *items, const char *type_name) {
    int n = 0;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        cJSON *type = cJSON_GetObjectItemCaseSensitive(it, "type");
        if (cJSON_IsString(type) && strcmp(type->valuestring, type_name) == 0) n++;
    }
    return n;
}

static int test_replay_tool_calls(void) {
    char base[] = "/tmp/hola-replay-XXXXXX";
    CHECK(mkdtemp(base) != NULL);
    char dbpath[PATH_MAX];
    snprintf(dbpath, sizeof(dbpath), "%s/sessions.db", base);
    hola_session_db_t *db = hola_session_db_open(dbpath);
    CHECK(db != NULL);
    const char *sid = "sess-replay-test";
    CHECK(hola_session_db_create_session(db, sid, "app-server", "test-model", NULL) == 0);

    hola_message_t *u = hola_message_new(HOLA_ROLE_USER, "make a logo");
    CHECK(hola_session_db_append_message(db, sid, u) == 0);
    hola_message_t *a = hola_message_new(HOLA_ROLE_ASSISTANT, "On it.");
    cJSON *gen_args = cJSON_Parse("{\"prompt\":\"a red fox\"}");
    cJSON *ask_args = cJSON_Parse("{\"questions\":[]}");
    cJSON *bad_args = cJSON_Parse("{\"prompt\":\"x\"}");
    a->tool_calls = hola_tool_call_new("call-gen", "studio_generate", gen_args);
    a->tool_calls->next = hola_tool_call_new("call-ask", "ask_user", ask_args);
    a->tool_calls->next->next = hola_tool_call_new("call-bad", "studio_generate", bad_args);
    cJSON_Delete(gen_args);
    cJSON_Delete(ask_args);
    cJSON_Delete(bad_args);
    CHECK(hola_session_db_append_message(db, sid, a) == 0);
    hola_message_t *r1 = hola_message_tool_result("call-gen", "studio_generate", "{\"url\":\"/img/fox.png\"}");
    CHECK(hola_session_db_append_message(db, sid, r1) == 0);
    hola_message_t *r2 = hola_message_tool_result("call-ask", "ask_user", "answered: yes");
    CHECK(hola_session_db_append_message(db, sid, r2) == 0);
    hola_message_t *r3 = hola_message_tool_result("call-bad", "studio_generate", "quota exceeded");
    r3->finish_reason = strdup("error");
    CHECK(hola_session_db_append_message(db, sid, r3) == 0);
    hola_message_chain_free(u);
    hola_message_chain_free(a);
    hola_message_chain_free(r1);
    hola_message_chain_free(r2);
    hola_message_chain_free(r3);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_app_model_t m;
    model_open(&m, cfg);
    m.db = db;

    cJSON *thread = hola_app_model_thread_json(&m, sid, true);
    CHECK(thread != NULL);
    cJSON *turns = cJSON_GetObjectItemCaseSensitive(thread, "turns");
    CHECK(cJSON_IsArray(turns) && cJSON_GetArraySize(turns) == 1);
    cJSON *items = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(turns, 0), "items");
    CHECK(cJSON_IsArray(items));

    cJSON *gen = item_of_type_tool(items, "studio_generate");
    CHECK(gen != NULL);
    cJSON *gid = cJSON_GetObjectItemCaseSensitive(gen, "id");
    CHECK(cJSON_IsString(gid) && strcmp(gid->valuestring, "call-gen") == 0);
    cJSON *server = cJSON_GetObjectItemCaseSensitive(gen, "server");
    CHECK(cJSON_IsString(server) && strcmp(server->valuestring, "hola") == 0);
    cJSON *gst = cJSON_GetObjectItemCaseSensitive(gen, "status");
    CHECK(cJSON_IsString(gst) && strcmp(gst->valuestring, "completed") == 0);
    cJSON *gargs = cJSON_GetObjectItemCaseSensitive(gen, "arguments");
    cJSON *prompt = cJSON_GetObjectItemCaseSensitive(gargs, "prompt");
    CHECK(cJSON_IsString(prompt) && strcmp(prompt->valuestring, "a red fox") == 0);
    cJSON *text = cJSON_GetObjectItemCaseSensitive(gen, "result");
    text = cJSON_GetObjectItemCaseSensitive(text, "content");
    text = cJSON_GetArrayItem(text, 0);
    text = cJSON_GetObjectItemCaseSensitive(text, "text");
    CHECK(cJSON_IsString(text) && strcmp(text->valuestring, "{\"url\":\"/img/fox.png\"}") == 0);
    CHECK(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(gen, "error")));

    cJSON *bad = NULL;
    cJSON_ArrayForEach(bad, items) {
        cJSON *id = cJSON_GetObjectItemCaseSensitive(bad, "id");
        if (cJSON_IsString(id) && strcmp(id->valuestring, "call-bad") == 0) break;
    }
    CHECK(bad != NULL);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(bad, "status")->valuestring, "failed") == 0);
    cJSON *emsg = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(bad, "error"), "message");
    CHECK(cJSON_IsString(emsg) && strcmp(emsg->valuestring, "quota exceeded") == 0);

    CHECK(count_items(items, "mcpToolCall") == 2);
    CHECK(item_of_type_tool(items, "ask_user") == NULL);
    CHECK(count_items(items, "functionCallOutput") == 1);
    cJSON *fco = NULL;
    cJSON_ArrayForEach(fco, items) {
        cJSON *type = cJSON_GetObjectItemCaseSensitive(fco, "type");
        if (cJSON_IsString(type) && strcmp(type->valuestring, "functionCallOutput") == 0) {
            cJSON *id = cJSON_GetObjectItemCaseSensitive(fco, "id");
            CHECK(strcmp(id->valuestring, "call-ask") == 0);
        }
    }

    cJSON_Delete(thread);
    hola_session_db_close(db);
    hola_agent_config_free(cfg);
    unlink(dbpath);
    rmdir(base);
    return 0;
}

static int turn_ids_unique(const cJSON *turns, size_t *count) {
    size_t n = 0;
    const cJSON *a = NULL;
    cJSON_ArrayForEach(a, turns) {
        const cJSON *ida = cJSON_GetObjectItemCaseSensitive(a, "id");
        CHECK(cJSON_IsString(ida));
        for (const cJSON *b = a->next; b; b = b->next) {
            const cJSON *idb = cJSON_GetObjectItemCaseSensitive(b, "id");
            CHECK(cJSON_IsString(idb) && strcmp(ida->valuestring, idb->valuestring) != 0);
        }
        n++;
    }
    *count = n;
    return 0;
}

static int text_has(cJSON *thread, const char *needle) {
    char *dump = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(thread, "turns"));
    int found = dump && strstr(dump, needle) != NULL;
    free(dump);
    return found;
}

static int make_session(hola_session_db_t *db, const char *id, const char *source,
                        const char *parent) {
    CHECK(hola_session_db_create_session(db, id, source, "test-model", NULL) == 0);
    if (parent) CHECK(hola_session_db_set_parent(db, id, parent) == 0);
    return 0;
}

static int test_thread_joins_children(void) {
    char base[] = "/tmp/hola-join-XXXXXX";
    CHECK(mkdtemp(base) != NULL);
    char dbpath[PATH_MAX];
    snprintf(dbpath, sizeof(dbpath), "%s/sessions.db", base);
    hola_session_db_t *db = hola_session_db_open(dbpath);
    CHECK(db != NULL);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_app_model_t m;
    model_open(&m, cfg);
    m.db = db;

    if (make_session(db, "sess-root", "app-server", NULL)) return 1;
    if (make_session(db, "sess-c1", "app-server", "sess-root")) return 1;
    if (make_session(db, "sess-c2", "app-server", "sess-root")) return 1;
    if (make_session(db, "sess-g", "app-server", "sess-c2")) return 1;
    if (make_session(db, "sess-w", "app-server:worker", "sess-root")) return 1;

    const struct { const char *sid; const char *text; } rows[] = {
        {"sess-root", "first"}, {"sess-c1", "second"}, {"sess-c2", "third"},
        {"sess-g", "fourth"}, {"sess-w", "worker-only"},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        hola_message_t *u = hola_message_new(HOLA_ROLE_USER, rows[i].text);
        CHECK(hola_session_db_append_message(db, rows[i].sid, u) == 0);
        hola_message_chain_free(u);
        hola_message_t *a = hola_message_new(HOLA_ROLE_ASSISTANT, "reply");
        CHECK(hola_session_db_append_message(db, rows[i].sid, a) == 0);
        hola_message_chain_free(a);
    }

    cJSON *root = hola_app_model_thread_json(&m, "sess-root", true);
    CHECK(root != NULL);
    cJSON *turns = cJSON_GetObjectItemCaseSensitive(root, "turns");
    size_t n = 0;
    CHECK(turn_ids_unique(turns, &n) == 0);
    CHECK(n == 4);
    char *dump = cJSON_PrintUnformatted(turns);
    CHECK(dump != NULL);
    const char *p1 = strstr(dump, "first"), *p2 = strstr(dump, "second");
    const char *p3 = strstr(dump, "third"), *p4 = strstr(dump, "fourth");
    CHECK(p1 && p2 && p3 && p4 && p1 < p2 && p2 < p3 && p3 < p4);
    CHECK(strstr(dump, "worker-only") == NULL);
    free(dump);
    cJSON_Delete(root);

    cJSON *c1 = hola_app_model_thread_json(&m, "sess-c1", true);
    CHECK(c1 != NULL);
    size_t c1n = 0;
    CHECK(turn_ids_unique(cJSON_GetObjectItemCaseSensitive(c1, "turns"), &c1n) == 0);
    CHECK(c1n >= 3 && text_has(c1, "second") && text_has(c1, "first") && text_has(c1, "third"));
    cJSON_Delete(c1);

    cJSON *c2 = hola_app_model_thread_json(&m, "sess-c2", true);
    CHECK(c2 != NULL);
    size_t c2n = 0;
    CHECK(turn_ids_unique(cJSON_GetObjectItemCaseSensitive(c2, "turns"), &c2n) == 0);
    CHECK(c2n >= 3 && text_has(c2, "third") && text_has(c2, "fourth") && text_has(c2, "first"));
    cJSON_Delete(c2);

    hola_message_t *ctx = hola_session_db_load_thread_messages(db, "sess-c1", true);
    size_t ctx_n = 0;
    for (hola_message_t *x = ctx; x; x = x->next) if (x->role == HOLA_ROLE_USER) ctx_n++;
    hola_message_chain_free(ctx);
    CHECK(ctx_n == 4);

    if (make_session(db, "sess-a", "app-server", "sess-b")) return 1;
    if (make_session(db, "sess-b", "app-server", "sess-a")) return 1;
    hola_message_t *ua = hola_message_new(HOLA_ROLE_USER, "cycle-a");
    CHECK(hola_session_db_append_message(db, "sess-a", ua) == 0);
    hola_message_chain_free(ua);
    hola_message_t *ub = hola_message_new(HOLA_ROLE_USER, "cycle-b");
    CHECK(hola_session_db_append_message(db, "sess-b", ub) == 0);
    hola_message_chain_free(ub);
    cJSON *cyc = hola_app_model_thread_json(&m, "sess-a", true);
    CHECK(cyc != NULL);
    size_t cyc_n = 0;
    CHECK(turn_ids_unique(cJSON_GetObjectItemCaseSensitive(cyc, "turns"), &cyc_n) == 0);
    CHECK(cyc_n == 2);
    cJSON_Delete(cyc);
    hola_message_t *cctx = hola_session_db_load_thread_messages(db, "sess-a", true);
    hola_message_chain_free(cctx);

    hola_session_db_close(db);
    hola_agent_config_free(cfg);
    unlink(dbpath);
    rmdir(base);
    return 0;
}

int main(void) {
    if (test_bind_root()) return 1;
    if (test_select_profile_refusals()) return 1;
    if (test_replay_tool_calls()) return 1;
    if (test_thread_joins_children()) return 1;
    printf("app_server_model: ok\n");
    return 0;
}
