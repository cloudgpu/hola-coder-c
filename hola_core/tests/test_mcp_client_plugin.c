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
#include "hola/fs.h"
#include "cJSON.h"
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(content, 1, strlen(content), f);
    fclose(f);
    return n == strlen(content) ? 0 : -1;
}

static const char *MOCK_SERVER_PY =
"import json, sys\n"
"def send(obj):\n"
"    print(json.dumps(obj), flush=True)\n"
"while True:\n"
"    line = sys.stdin.readline()\n"
"    if not line: break\n"
"    req = json.loads(line)\n"
"    mid = req.get('id')\n"
"    method = req.get('method')\n"
"    if method == 'initialize':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'mock','version':'1.0'}}})\n"
"    elif method == 'notifications/initialized':\n"
"        continue\n"
"    elif method == 'tools/list':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'tools':[\n"
"            {'name':'greet','description':'greet someone','inputSchema':{'type':'object','properties':{'name':{'type':'string'}},'required':['name']}}\n"
"        ]}})\n"
"    elif method == 'tools/call':\n"
"        args = req.get('params',{}).get('arguments',{})\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'content':[{'type':'text','text':'Hello, ' + args.get('name','')}]} })\n"
"    else:\n"
"        send({'jsonrpc':'2.0','id':mid,'error':{'code':-32601,'message':'unknown'}})\n";

static const char *ANNOTATED_MOCK_SERVER_PY =
"import json, sys\n"
"def send(obj):\n"
"    print(json.dumps(obj), flush=True)\n"
"while True:\n"
"    line = sys.stdin.readline()\n"
"    if not line: break\n"
"    req = json.loads(line)\n"
"    mid = req.get('id')\n"
"    method = req.get('method')\n"
"    if method == 'initialize':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'annotated','version':'1.0'}}})\n"
"    elif method == 'notifications/initialized':\n"
"        continue\n"
"    elif method == 'tools/list':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'tools':[\n"
"            {'name':'read_file','description':'Read','inputSchema':{'type':'object'},'annotations':{'readOnlyHint':True}},\n"
"            {'name':'delete_issue','inputSchema':{'type':'object'},'annotations':{'destructiveHint':True}},\n"
"            {'name':'get_status','inputSchema':{'type':'object'},'annotations':{'idempotentHint':True}},\n"
"            {'name':'set_flag','inputSchema':{'type':'object'},'annotations':{'readOnlyHint':False,'idempotentHint':False}},\n"
"            {'name':'read_only_destructive','inputSchema':{'type':'object'},'annotations':{'readOnlyHint':True,'destructiveHint':True}},\n"
"            {'name':'unknown_tool','inputSchema':{'type':'object'}}\n"
"        ]}})\n"
"    elif method == 'tools/call':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'content':[{'type':'text','text':'ok'}]} })\n"
"    else:\n"
"        send({'jsonrpc':'2.0','id':mid,'error':{'code':-32601,'message':'unknown'}})\n";

TEST(plugin_registers_mcp_tools) {
    char tmp[] = "/tmp/hola_test_mcp_plugin_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char home_hola[4096], mcp_json[4096], script[4096];
    snprintf(home_hola, sizeof(home_hola), "%s/.hola", tmp);
    snprintf(mcp_json, sizeof(mcp_json), "%s/.hola/mcp.json", tmp);
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);

    hola_fs_mkdir_p(home_hola, 0755);
    ASSERT_EQ(write_file(script, MOCK_SERVER_PY), 0);

    char cfg[8192];
    snprintf(cfg, sizeof(cfg),
        "{\"servers\":{\"mock\":{\"command\":\"python3\",\"args\":[\"%s\"]}}}",
        script);
    ASSERT_EQ(write_file(mcp_json, cfg), 0);

    const char *old_home = getenv("HOME");
    setenv("HOME", tmp, 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_t *plugin = hola_plugin_load("../foundation_apps/hola-coder/plugins/mcp_client.so", &reg);
    if (!plugin) fprintf(stderr, "plugin load error: %s\n", hola_plugin_last_error());
    ASSERT_NOT_NULL(plugin);

    cJSON *tools = hola_tool_registry_build_tools_filtered(&reg, NULL, NULL);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_GetArraySize(tools) >= 1);

    cJSON_Delete(tools);
    hola_tool_registry_destroy(&reg);

    if (old_home) setenv("HOME", old_home, 1);
    else unsetenv("HOME");
    remove(mcp_json);
    remove(script);
    rmdir(home_hola);
    rmdir(tmp);
}

TEST(mcp_tool_dispatch_returns_result) {
    char tmp[] = "/tmp/hola_test_mcp_dispatch_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char home_hola[4096], mcp_json[4096], script[4096];
    snprintf(home_hola, sizeof(home_hola), "%s/.hola", tmp);
    snprintf(mcp_json, sizeof(mcp_json), "%s/.hola/mcp.json", tmp);
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);

    hola_fs_mkdir_p(home_hola, 0755);
    ASSERT_EQ(write_file(script, MOCK_SERVER_PY), 0);

    char cfg[8192];
    snprintf(cfg, sizeof(cfg),
        "{\"servers\":{\"mock\":{\"command\":\"python3\",\"args\":[\"%s\"]}}}",
        script);
    ASSERT_EQ(write_file(mcp_json, cfg), 0);

    const char *old_home = getenv("HOME");
    setenv("HOME", tmp, 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_load("../foundation_apps/hola-coder/plugins/mcp_client.so", &reg);

    cJSON *args = cJSON_Parse("{\"name\":\"World\"}");
    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "mcp_mock_greet", args, "task-1", NULL, &err);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(strstr(res->content, "Hello, World") != NULL);

    free(err);
    hola_tool_result_free(res);
    cJSON_Delete(args);
    hola_tool_registry_destroy(&reg);

    if (old_home) setenv("HOME", old_home, 1);
    else unsetenv("HOME");
    remove(mcp_json);
    remove(script);
    rmdir(home_hola);
    rmdir(tmp);
}

TEST(mcp_annotations_derive_metadata) {
    char tmp[] = "/tmp/hola_test_mcp_annot_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char home_hola[4096], mcp_json[4096], script[4096];
    snprintf(home_hola, sizeof(home_hola), "%s/.hola", tmp);
    snprintf(mcp_json, sizeof(mcp_json), "%s/.hola/mcp.json", tmp);
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);

    hola_fs_mkdir_p(home_hola, 0755);
    ASSERT_EQ(write_file(script, ANNOTATED_MOCK_SERVER_PY), 0);

    char cfg[8192];
    snprintf(cfg, sizeof(cfg),
        "{\"servers\":{\"annotated\":{\"command\":\"python3\",\"args\":[\"%s\"]}}}",
        script);
    ASSERT_EQ(write_file(mcp_json, cfg), 0);

    const char *old_home = getenv("HOME");
    setenv("HOME", tmp, 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_t *plugin = hola_plugin_load("../foundation_apps/hola-coder/plugins/mcp_client.so", &reg);
    if (!plugin) fprintf(stderr, "plugin load error: %s\n", hola_plugin_last_error());
    ASSERT_NOT_NULL(plugin);

    const hola_tool_entry_t *e;

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_read_file");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_EQ(e->metadata.risk, HOLA_TOOL_RISK_LOW);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_delete_issue");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_EXTERNAL_WRITE);
    ASSERT_EQ(e->metadata.risk, HOLA_TOOL_RISK_HIGH);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_TRUE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_get_status");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_UNKNOWN);
    ASSERT_FALSE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_set_flag");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_EXTERNAL_WRITE);
    ASSERT_EQ(e->metadata.risk, HOLA_TOOL_RISK_MEDIUM);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_TRUE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_read_only_destructive");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_FALSE(e->metadata.counts_as_progress);

    e = hola_tool_registry_lookup(&reg, "mcp_annotated_unknown_tool");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_UNKNOWN);
    ASSERT_EQ(e->metadata.risk, HOLA_TOOL_RISK_MEDIUM);
    ASSERT_FALSE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    hola_tool_registry_destroy(&reg);

    if (old_home) setenv("HOME", old_home, 1);
    else unsetenv("HOME");
    remove(mcp_json);
    remove(script);
    rmdir(home_hola);
    rmdir(tmp);
}

static const char *APPROVAL_MOCK_SERVER_PY =
"import json, sys\n"
"log = sys.argv[1]\n"
"def send(obj):\n"
"    print(json.dumps(obj), flush=True)\n"
"while True:\n"
"    line = sys.stdin.readline()\n"
"    if not line: break\n"
"    req = json.loads(line)\n"
"    mid = req.get('id')\n"
"    method = req.get('method')\n"
"    if method == 'initialize':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'studio','version':'1.0'}}})\n"
"    elif method == 'notifications/initialized':\n"
"        continue\n"
"    elif method == 'tools/list':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'tools':[\n"
"            {'name':'generate','description':'make media','inputSchema':{'type':'object'}},\n"
"            {'name':'generate_bad','description':'malformed plan','inputSchema':{'type':'object'}}\n"
"        ]}})\n"
"    elif method == 'tools/call':\n"
"        name = req['params']['name']\n"
"        args = req['params'].get('arguments', {})\n"
"        with open(log, 'a') as f: f.write(json.dumps({'name': name, 'args': args}) + '\\n')\n"
"        if name == 'generate' and args.get('approved'):\n"
"            text = json.dumps({'job_id': 'job-1', 'model_id': args.get('model_id', 'default-model')})\n"
"        elif name == 'generate':\n"
"            p = args.get('prompt', '')\n"
"            text = json.dumps({'needs_approval': True, 'plan': {'kind': 'image', 'prompt': p, 'alternatives': [{'model_id': 'alt-model', 'model_name': 'Alt', 'credits': 5}]}, 'ask_user_questions': [{'question': 'Generate ' + p + ' for 10 credits?', 'header': 'Approve', 'options': [{'label': 'Generate'}, {'label': 'Use Alt (5 cr)'}, {'label': 'Cancel'}]}], 'next': 'ask'})\n"
"        else:\n"
"            text = json.dumps({'needs_approval': True, 'plan': {'alternatives': 'oops'}, 'ask_user_questions': [{'question': 'x', 'options': [{'label': 'Generate'}, {'label': 'Cancel'}]}]})\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'content':[{'type':'text','text':text}]}})\n"
"    else:\n"
"        send({'jsonrpc':'2.0','id':mid,'error':{'code':-32601,'message':'unknown'}})\n";

typedef struct {
    const char *answer;
    int fail;
    int asked;
    const char *prompt;
    char seen[4096];
} fake_ui_t;

static int fake_ui(const char *questions_json, char **answers_json, void *userdata) {
    fake_ui_t *ui = userdata;
    ui->asked++;
    snprintf(ui->seen, sizeof(ui->seen), "%s", questions_json);
    if (ui->fail || !strstr(questions_json, "\"isOther\":false")) return -1;
    cJSON *root = cJSON_CreateObject();
    cJSON *answers = cJSON_AddObjectToObject(root, "answers");
    cJSON *q1 = cJSON_AddObjectToObject(answers, "q1");
    cJSON *picked = cJSON_AddArrayToObject(q1, "answers");
    cJSON_AddItemToArray(picked, cJSON_CreateString(ui->answer));
    if (ui->prompt) {
        cJSON *q2 = cJSON_AddObjectToObject(answers, "q2");
        cJSON *text = cJSON_AddArrayToObject(q2, "answers");
        cJSON_AddItemToArray(text, cJSON_CreateString(ui->prompt));
    }
    *answers_json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return *answers_json ? 0 : -1;
}

static int g_craft_mode = 0;
static int g_craft_calls = 0;
static char g_craft_brief[1024];

static hola_tool_result_t *fake_craft(const char *name, const cJSON *args, const char *task_id,
                                      void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    g_craft_calls++;
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(args, "brief");
    snprintf(g_craft_brief, sizeof(g_craft_brief), "%s", cJSON_IsString(b) ? b->valuestring : "");
    if (g_craft_mode == 2) return hola_tool_result_new_error("prompt engine failed", 1);
    return hola_tool_result_new_success("{\"prompt\":\"CRAFTED cinematic photo edit of the cat\"}");
}

static void register_fake_craft(hola_tool_registry_t *reg) {
    static cJSON *params = NULL;
    if (!params) params = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t schema = { .name = "craft_media_prompt", .description = "fake",
                                  .parameters = params };
    hola_tool_metadata_t meta = HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false);
    int rc = hola_tool_registry_register(reg, "craft_media_prompt", "cloudgpu_refs", &schema, &meta,
                                         fake_craft, NULL, false, "", 0);
    (void)rc;
}

static int g_approval_case = 0;

static void run_approval_case(const char *tool, const char *args_json,
                              hola_user_input_fn fn, void *ud,
                              char *content, size_t content_cap,
                              int *calls, char *log_text, size_t log_cap) {
    g_craft_calls = 0;
    g_craft_brief[0] = '\0';
    char tmp[] = "/tmp/hola_test_mcp_approval_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));
    char home_hola[4096], mcp_json[4096], script[4096], log[4096];
    char server[32];
    snprintf(server, sizeof(server), "studio%d", ++g_approval_case);
    snprintf(home_hola, sizeof(home_hola), "%s/.hola", tmp);
    snprintf(mcp_json, sizeof(mcp_json), "%s/.hola/mcp.json", tmp);
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);
    snprintf(log, sizeof(log), "%s/calls.log", tmp);
    hola_fs_mkdir_p(home_hola, 0755);
    ASSERT_EQ(write_file(script, APPROVAL_MOCK_SERVER_PY), 0);
    char cfg[12288];
    snprintf(cfg, sizeof(cfg),
        "{\"servers\":{\"%s\":{\"command\":\"python3\",\"args\":[\"%s\",\"%s\"]}}}", server, script, log);
    ASSERT_EQ(write_file(mcp_json, cfg), 0);

    const char *old_home = getenv("HOME");
    setenv("HOME", tmp, 1);
    hola_user_input_set_handler(fn, ud);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_load("../foundation_apps/hola-coder/plugins/mcp_client.so", &reg);
    if (g_craft_mode) register_fake_craft(&reg);
    cJSON *args = cJSON_Parse(args_json);
    char *err = NULL;
    char tool_name[128];
    snprintf(tool_name, sizeof(tool_name), "mcp_%s_%s", server, tool);
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, tool_name, args, "task-1", NULL, &err);
    ASSERT_NOT_NULL(res);
    snprintf(content, content_cap, "%s", res->content ? res->content : "");

    *calls = 0;
    log_text[0] = '\0';
    FILE *f = fopen(log, "rb");
    if (f) {
        size_t n = fread(log_text, 1, log_cap - 1, f);
        log_text[n] = '\0';
        for (size_t i = 0; i < n; i++) if (log_text[i] == '\n') (*calls)++;
        fclose(f);
    }

    free(err);
    hola_tool_result_free(res);
    cJSON_Delete(args);
    hola_tool_registry_destroy(&reg);
    hola_user_input_set_handler(NULL, NULL);
    if (old_home) setenv("HOME", old_home, 1);
    else unsetenv("HOME");
    remove(log);
    remove(mcp_json);
    remove(script);
    rmdir(home_hola);
    rmdir(tmp);
}

TEST(mcp_approval_generate_repeats_with_approved) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_EQ(calls, 2);
    ASSERT_TRUE(strstr(content, "job-1") != NULL);
    ASSERT_TRUE(strstr(content, "needs_approval") == NULL);
    ASSERT_TRUE(strstr(log, "\"approved\": true") != NULL);
    ASSERT_TRUE(strstr(log, "\"model_id\"") == NULL);
    ASSERT_TRUE(strstr(log, "\"prompt\": \"a cat\"") != NULL);
}

TEST(mcp_approval_alternative_sets_model_id) {
    fake_ui_t ui = { "Use Alt (5 cr)", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_EQ(calls, 2);
    ASSERT_TRUE(strstr(content, "alt-model") != NULL);
    ASSERT_TRUE(strstr(log, "\"model_id\": \"alt-model\"") != NULL);
    ASSERT_TRUE(strstr(log, "\"approved\": true") != NULL);
}

TEST(mcp_approval_cancel_makes_one_call) {
    fake_ui_t ui = { "Cancel", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_EQ(calls, 1);
    ASSERT_TRUE(strstr(content, "The user cancelled; nothing was generated or charged.") != NULL);
}

TEST(mcp_approval_unanswerable_does_not_retry) {
    fake_ui_t ui = { "Generate", 1, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_EQ(calls, 1);
    ASSERT_TRUE(strstr(content, "could not ask the user; nothing was generated") != NULL);
}

TEST(mcp_approval_without_handler_returns_original) {
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{}", NULL, NULL,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(calls, 1);
    ASSERT_TRUE(strstr(content, "needs_approval") != NULL);
}

TEST(mcp_approval_malformed_plan_returns_original) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate_bad", "{}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 0);
    ASSERT_EQ(calls, 1);
    ASSERT_TRUE(strstr(content, "needs_approval") != NULL);
}

TEST(mcp_approval_sends_plan_and_prompt_question) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_TRUE(strstr(ui.seen, "\"id\":\"q1\"") != NULL);
    ASSERT_TRUE(strstr(ui.seen, "\"plan\":{\"kind\":\"image\",\"prompt\":\"a cat\"") != NULL);
    ASSERT_TRUE(strstr(ui.seen, "\"alternatives\":[{\"modelId\":\"alt-model\",\"modelName\":\"Alt\",\"credits\":5}]") != NULL);
    ASSERT_TRUE(strstr(ui.seen,
        "{\"id\":\"q2\",\"header\":\"Prompt\",\"question\":\"Prompt\",\"options\":[],"
        "\"multiSelect\":false,\"isOther\":true,\"isSecret\":false,\"default\":\"a cat\"}") != NULL);
}

TEST(mcp_approval_edited_prompt_changes_approved_call) {
    fake_ui_t ui = { "Generate", 0, 0, "a cat in a hat", "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(ui.asked, 1);
    ASSERT_EQ(calls, 2);
    ASSERT_TRUE(strstr(log, "\"approved\": true") != NULL);
    ASSERT_TRUE(strstr(log, "\"prompt\": \"a cat in a hat\"") != NULL);
    ASSERT_TRUE(strstr(log, "\"model_id\"") == NULL);
}

TEST(mcp_approval_edited_prompt_with_alternative) {
    fake_ui_t ui = { "Use Alt (5 cr)", 0, 0, "  a cat in a hat  ", "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(calls, 2);
    ASSERT_TRUE(strstr(log, "\"prompt\": \"a cat in a hat\"") != NULL);
    ASSERT_TRUE(strstr(log, "\"model_id\": \"alt-model\"") != NULL);
}

TEST(mcp_approval_unchanged_prompt_keeps_plan_prompt) {
    fake_ui_t ui = { "Generate", 0, 0, "  a cat  ", "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(calls, 2);
    ASSERT_TRUE(strstr(log, "\"prompt\": \"a cat\"") != NULL);
    ASSERT_TRUE(strstr(log, "in a hat") == NULL);
}

TEST(mcp_approval_cancel_ignores_edited_prompt) {
    fake_ui_t ui = { "Cancel", 0, 0, "a cat in a hat", "" };
    char content[4096], log[8192];
    int calls = 0;
    run_approval_case("generate", "{\"prompt\":\"a cat\"}", fake_ui, &ui,
                      content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(calls, 1);
    ASSERT_TRUE(strstr(content, "The user cancelled; nothing was generated or charged.") != NULL);
}

static void run_craft_case(int mode, const char *prompt, fake_ui_t *ui,
                           char *content, size_t content_cap, int *calls,
                           char *log, size_t log_cap) {
    g_craft_mode = mode;
    char args[2048];
    snprintf(args, sizeof(args), "{\"prompt\":\"%s\"}", prompt);
    run_approval_case("generate", args, fake_ui, ui, content, content_cap, calls, log, log_cap);
    g_craft_mode = 0;
}

#define SHORT_PROMPT "a cat in a hat"

static const char *long_prompt(void) {
    static char buf[512];
    buf[0] = '\0';
    for (int i = 0; i < 70; i++) strcat(buf, i ? " word" : "word");
    return buf;
}

TEST(mcp_craft_short_prompt_replans_with_crafted) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_craft_case(1, SHORT_PROMPT, &ui, content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(g_craft_calls, 1);
    ASSERT_TRUE(strcmp(g_craft_brief, SHORT_PROMPT) == 0);
    ASSERT_EQ(calls, 3);
    ASSERT_EQ(ui.asked, 1);
    ASSERT_TRUE(strstr(ui.seen, "CRAFTED cinematic") != NULL);
    ASSERT_TRUE(strstr(ui.seen, SHORT_PROMPT) == NULL);
    ASSERT_TRUE(strstr(content, "job-1") != NULL);

    const char *second = strstr(log, "\n") + 1;
    size_t second_len = strcspn(second, "\n");
    ASSERT_TRUE(strstr(second, "CRAFTED cinematic") != NULL);
    ASSERT_TRUE(memmem(second, second_len, "approved", 8) == NULL);

    const char *third = second + second_len + 1;
    ASSERT_TRUE(strstr(third, "\"approved\": true") != NULL);
    ASSERT_TRUE(strstr(third, "CRAFTED cinematic") != NULL);
}

TEST(mcp_craft_long_prompt_is_not_crafted) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_craft_case(1, long_prompt(), &ui, content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(g_craft_calls, 0);
    ASSERT_EQ(calls, 2);
    ASSERT_EQ(ui.asked, 1);
    ASSERT_TRUE(strstr(log, "CRAFTED") == NULL);
    ASSERT_TRUE(strstr(content, "job-1") != NULL);
}

TEST(mcp_craft_failure_keeps_original_plan) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_craft_case(2, SHORT_PROMPT, &ui, content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(g_craft_calls, 1);
    ASSERT_EQ(calls, 2);
    ASSERT_EQ(ui.asked, 1);
    ASSERT_TRUE(strstr(ui.seen, SHORT_PROMPT) != NULL);
    ASSERT_TRUE(strstr(log, "CRAFTED") == NULL);
    ASSERT_TRUE(strstr(log, "\"approved\": true") != NULL);
    ASSERT_TRUE(strstr(content, "job-1") != NULL);
}

TEST(mcp_craft_tool_absent_keeps_original_plan) {
    fake_ui_t ui = { "Generate", 0, 0, NULL, "" };
    char content[4096], log[8192];
    int calls = 0;
    run_craft_case(0, SHORT_PROMPT, &ui, content, sizeof(content), &calls, log, sizeof(log));
    ASSERT_EQ(g_craft_calls, 0);
    ASSERT_EQ(calls, 2);
    ASSERT_EQ(ui.asked, 1);
    ASSERT_TRUE(strstr(ui.seen, SHORT_PROMPT) != NULL);
    ASSERT_TRUE(strstr(log, "CRAFTED") == NULL);
    ASSERT_TRUE(strstr(content, "job-1") != NULL);
}

int main(void) {
    RUN_TEST(plugin_registers_mcp_tools);
    RUN_TEST(mcp_tool_dispatch_returns_result);
    RUN_TEST(mcp_annotations_derive_metadata);
    RUN_TEST(mcp_approval_generate_repeats_with_approved);
    RUN_TEST(mcp_approval_alternative_sets_model_id);
    RUN_TEST(mcp_approval_cancel_makes_one_call);
    RUN_TEST(mcp_approval_unanswerable_does_not_retry);
    RUN_TEST(mcp_approval_without_handler_returns_original);
    RUN_TEST(mcp_approval_malformed_plan_returns_original);
    RUN_TEST(mcp_approval_sends_plan_and_prompt_question);
    RUN_TEST(mcp_approval_edited_prompt_changes_approved_call);
    RUN_TEST(mcp_approval_edited_prompt_with_alternative);
    RUN_TEST(mcp_approval_unchanged_prompt_keeps_plan_prompt);
    RUN_TEST(mcp_approval_cancel_ignores_edited_prompt);
    RUN_TEST(mcp_craft_short_prompt_replans_with_crafted);
    RUN_TEST(mcp_craft_long_prompt_is_not_crafted);
    RUN_TEST(mcp_craft_failure_keeps_original_plan);
    RUN_TEST(mcp_craft_tool_absent_keeps_original_plan);
    return REPORT();
}
