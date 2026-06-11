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
#include "hola/task_planner.h"
#include "test_framework.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <limits.h>

typedef struct {
    int call_count;
    int final_after;
    const char *const *tool_names;
    size_t tool_name_count;
    const char *const *commands;
    size_t command_count;
    bool saw_repeat_hint;
    bool saw_fuzzy_hint;
} cycling_mock_state_t;

static int cycling_mock_chat(hola_provider_t *p,
                             const char *model,
                             const hola_message_t *messages,
                             const cJSON *tools,
                             float temperature,
                             unsigned max_tokens,
                             hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    cycling_mock_state_t *st = (cycling_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    for (const hola_message_t *m = messages; m; m = m->next) {
        if (m->role == HOLA_ROLE_TOOL && m->content &&
            (strstr(m->content, "Hint: you recently made") ||
             strstr(m->content, "Hint: this call returned the same result as before")))
            st->saw_repeat_hint = true;
        if (m->role == HOLA_ROLE_TOOL && m->content &&
            strstr(m->content, "looks like a repeat of one you already ran"))
            st->saw_fuzzy_hint = true;
    }
    hola_response_t *r = hola_response_new();
    if (st->final_after > 0 && st->call_count >= st->final_after) {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    } else {
        const char *name = st->tool_names[st->call_count % st->tool_name_count];
        cJSON *args = cJSON_Parse("{}");
        if (strcmp(name, "run_command") == 0) {
            const char *command = st->commands
                ? st->commands[st->call_count % st->command_count] : "true";
            cJSON_AddStringToObject(args, "command", command);
        }
        if (strcmp(name, "shell_run") == 0) {
            const char *command = st->commands
                ? st->commands[st->call_count % st->command_count] : "cat A";
            cJSON_AddStringToObject(args, "cmd", command);
        }
        if (strcmp(name, "order_lookup") == 0) {
            cJSON_AddStringToObject(args, "symbol", "SUIUSDT");
            cJSON_AddNumberToObject(args, "order_id", st->call_count);
        }
        hola_tool_call_t *tc = hola_tool_call_new("call1", name, args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->tools = tc;
        r->content = strdup("");
    }
    st->call_count++;
    *out_resp = r;
    (void)messages;
    return 0;
}

static int cycling_mock_chat_stream(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp,
                                    void (*on_delta)(const char *, void *),
                                    void (*on_reasoning)(const char *, void *),
                                    void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return cycling_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void cycling_mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->base_url);
    free(p->provider_name);
    free(p->model);
    free(p->api_key);
    free(p);
}

static long cycling_mock_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *cycling_mock_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_cycling_mock_provider(
    const char *const *names,
    size_t name_count,
    int final_after) {

    static const hola_provider_vtable_t vt = {
        .chat = cycling_mock_chat,
        .chat_stream = cycling_mock_chat_stream,
        .destroy = cycling_mock_destroy,
        .last_http_status = cycling_mock_status,
        .last_error = cycling_mock_err,
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    cycling_mock_state_t *st = calloc(1, sizeof(*st));
    st->tool_names = names;
    st->tool_name_count = name_count;
    st->final_after = final_after;
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_calc(const char *name, const cJSON *args,
                                     const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, "a");
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(args, "b");
    const cJSON *op = cJSON_GetObjectItemCaseSensitive(args, "operation");
    if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b) || !cJSON_IsString(op))
        return hola_tool_result_new_success("bad args");
    double res = 0;
    if (strcmp(op->valuestring, "add") == 0) res = a->valuedouble + b->valuedouble;
    char buf[32]; snprintf(buf, sizeof(buf), "%.0f", res);
    return hola_tool_result_new_success(buf);
}

static bool check_always(void) { return true; }

static unsigned shell_result_counter;

static unsigned run_command_counter;
static hola_tool_result_t *tool_run_command(const char *name, const cJSON *args,
                                            const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *command = cJSON_GetObjectItemCaseSensitive(args, "command");
    const char *cmd = cJSON_IsString(command) ? command->valuestring : "";
    run_command_counter++;
    char output[512];
    snprintf(output, sizeof(output),
             "$ %s\n[risk: LOW]\n[job_id: job-1-%u, state: completed, pid: %u, exit: 0, runtime: %ums]\n%s",
             cmd, run_command_counter, 4000 + run_command_counter, run_command_counter,
             strstr(cmd, "echo") ? "Exit: 0\n" : "");
    return hola_tool_result_new_success(output);
}

static hola_tool_result_t *tool_shell_run(const char *name, const cJSON *args,
                                          const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *command = cJSON_GetObjectItemCaseSensitive(args, "cmd");
    shell_result_counter++;
    char output[256];
    const char *cmd = cJSON_IsString(command) ? command->valuestring : "";
    snprintf(output, sizeof(output),
             "$ %s\n[risk: SAFE, exit: 0, runtime: %ums]\n\ncommand output %u",
             cmd, shell_result_counter,
             strcmp(cmd, "changing output") == 0 ? shell_result_counter : 0);
    return hola_tool_result_new_success(output);
}

static hola_tool_result_t *tool_edit_bad_path(const char *name, const cJSON *args,
                                              const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_error("Error: '/some/dir' is a directory, not a file.", 0);
}

static hola_tool_result_t *tool_order_lookup(const char *name, const cJSON *args,
                                             const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;

    return hola_tool_result_new_success(
        "{\"content\":[{\"text\":\"{\\\"error\\\":\\\"BinanceAPIError\\\","
        "\\\"message\\\":\\\"Order was archived\\\"}\"}],\"isError\":false}");
}

static hola_tool_result_t *tool_noop_read(const char *name, const cJSON *args,
                                          const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("new evidence");
}

static hola_tool_result_t *tool_model_info(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("# Wan-2.5 Image Edit\nModel ID: alibaba/wan-2.5/image-edit\n"
                                        "Input: images (array of URLs), prompt (string)");
}

static void setup_registry(hola_tool_registry_t *reg) {
    hola_tool_registry_init(reg);
    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(reg, "calc", "math", &cs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ,
                                                HOLA_TOOL_RISK_LOW,
                                                false, false, false),
                                tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    cJSON *sp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"cmd\":{\"type\":\"string\"}},"
        "\"required\":[\"cmd\"]}");
    hola_tool_schema_t ss = { .name = "shell_run", .description = "run a shell command", .parameters = sp };
    hola_tool_registry_register(reg, "shell_run", "shell", &ss,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SHELL_EXEC,
                                                HOLA_TOOL_RISK_MEDIUM,
                                                true, false, false),
                                tool_shell_run, check_always, false, "$", 0);
    cJSON_Delete(sp);

    cJSON *rcp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\"}},"
        "\"required\":[\"command\"]}");
    hola_tool_schema_t rcs = { .name = "run_command", .description = "run a shell command", .parameters = rcp };
    hola_tool_registry_register(reg, "run_command", "shell", &rcs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SHELL_EXEC,
                                                HOLA_TOOL_RISK_MEDIUM,
                                                true, false, false),
                                tool_run_command, check_always, false, "$", 0);
    cJSON_Delete(rcp);

    cJSON *mp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ms = { .name = "model_info", .description = "describe a model", .parameters = mp };
    hola_tool_registry_register(reg, "model_info", "mcp:atlas", &ms,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN,
                                                HOLA_TOOL_RISK_MEDIUM,
                                                false, false, false),
                                tool_model_info, check_always, false, "m", 0);
    cJSON_Delete(mp);

    cJSON *ep = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},"
        "\"required\":[\"path\"]}");
    hola_tool_schema_t es = { .name = "edit_bad_path", .description = "edit a file", .parameters = ep };
    hola_tool_registry_register(reg, "edit_bad_path", "fs", &es,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE,
                                                HOLA_TOOL_RISK_MEDIUM,
                                                true, false, false),
                                tool_edit_bad_path, check_always, false, "e", 0);
    cJSON_Delete(ep);

    cJSON *op = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\"},"
        "\"order_id\":{\"type\":\"integer\"}},\"required\":[\"symbol\",\"order_id\"]}");
    hola_tool_schema_t os = { .name = "order_lookup", .description = "look up an order", .parameters = op };
    hola_tool_registry_register(reg, "order_lookup", "trade", &os,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ,
                                                HOLA_TOOL_RISK_LOW,
                                                false, false, false),
                                tool_order_lookup, check_always, false, "o", 0);
    cJSON_Delete(op);

    cJSON *np = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ns = { .name = "noop_read", .description = "read unrelated data", .parameters = np };
    hola_tool_registry_register(reg, "noop_read", "fs", &ns,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ,
                                                HOLA_TOOL_RISK_LOW,
                                                false, false, false),
                                tool_noop_read, check_always, false, "r", 0);
    cJSON_Delete(np);
}

TEST(repeated_same_invalid_tool_becomes_fatal) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 12;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;

    const char *names[] = { "fake_tool" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_TRUE(rc != 0);
    ASSERT_TRUE(st->call_count < 12);
    ASSERT_TRUE(st->call_count >= 5);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(schema_repair_nudge_does_not_split_tool_call_group) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 8;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    cfg->convergence_policy.auto_schema_repair = true;
    cfg->convergence_policy.max_schema_repair_attempts = 3;

    const char *names[] = { "calc" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, 2);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    hola_agent_run(agent, "do something", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Internal context error") == NULL);
    ASSERT_TRUE(st->call_count >= 3);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(alternating_invalid_tools_hit_total_invalid_cap) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 12;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;

    const char *names[] = { "fake_a", "fake_b", "fake_c" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 3, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    (void)rc;
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_EQ(st->call_count, 8);
    ASSERT_TRUE(result != NULL && strstr(result, "invalid tool calls") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(max_turns_zero_still_stops_on_invalid_cap) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 0;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;

    const char *names[] = { "fake_a", "fake_b" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 2, 102);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_TRUE(rc != 0);
    ASSERT_EQ(st->call_count, 8);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_identical_shell_call_becomes_fatal) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 12;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;

    const char *names[] = { "shell_run" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_TRUE(rc != 0);
    ASSERT_TRUE(st->call_count < 12);
    ASSERT_TRUE(st->call_count >= 3);
    ASSERT_TRUE(result && strstr(result, "returned the same result") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_unknown_tool_with_same_result_is_stopped) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 12;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    const char *names[] = { "model_info" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;
    int rc = hola_agent_run(agent, "edit the reference image", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    ASSERT_TRUE(rc != 0);
    ASSERT_TRUE(st->call_count <= 5);
    ASSERT_TRUE(result && strstr(result, "returned the same result") != NULL);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(cosmetic_variants_of_one_shell_command_become_fatal) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = 14;
    cfg->compression_enabled = false;
    const char *names[] = {"run_command"};
    const char *commands[] = {
        "festival --batch <<< '(SayText \"hi\")' 2>&1 | head -20",
        "festival --batch <<< '(SayText \"hi\")' 2>&1",
        "festival --batch <<< '(SayText \"hi\")' 2>&1; echo \"Exit: $?\"",
        "festival --batch <<< '(SayText \"hi\")' 2>&1; echo \"---EXIT: $?\"",
        "festival --batch <<< '(SayText \"hi\")' 2>&1; echo \"---\"; cat /etc/x | head -30",
        "festival --batch <<< '(SayText \"hi\")'",
    };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    st->commands = commands;
    st->command_count = 6;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_TRUE(hola_agent_run(agent, "say something with the default voice", NULL, NULL, &result) != 0);
    ASSERT_TRUE(st->call_count <= 6);
    ASSERT_TRUE(st->saw_repeat_hint);
    ASSERT_NOT_NULL(strstr(result, "returned the same result"));
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int g_decider_asks;
static int g_decider_bad_requests;
static double g_decider_answer;

static int fake_decider(const char *request_json, char **result_json, void *userdata) {
    (void)userdata;
    cJSON *req = cJSON_Parse(request_json);
    const cJSON *state = req ? cJSON_GetObjectItemCaseSensitive(req, "state") : NULL;
    const cJSON *recent = state ? cJSON_GetObjectItemCaseSensitive(state, "recent_calls") : NULL;
    const cJSON *now = state ? cJSON_GetObjectItemCaseSensitive(state, "new_call") : NULL;
    const cJSON *q = req ? cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(req, "questions"), "is_repeat") : NULL;

    if (!q) {
        cJSON_Delete(req);
        return -1;
    }
    g_decider_asks++;
    const cJSON *type = q ? cJSON_GetObjectItemCaseSensitive(q, "type") : NULL;
    if (!cJSON_IsArray(recent) || cJSON_GetArraySize(recent) < 1 || !cJSON_IsString(now) ||
        !cJSON_IsString(type) || strcmp(type->valuestring, "noul") != 0)
        g_decider_bad_requests++;
    cJSON_Delete(req);
    char buf[160];
    snprintf(buf, sizeof(buf), "[{\"answers\":{\"is_repeat\":{\"type\":\"noul\",\"noul\":%.2f}}}]", g_decider_answer);
    *result_json = strdup(buf);
    return 0;
}

static void run_paraphrase_loop(cycling_mock_state_t **st_out, char **result_out,
                                const char *const *commands, size_t n, int max_turns) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = max_turns;
    cfg->compression_enabled = false;
    const char *names[] = {"run_command"};
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    st->commands = commands;
    st->command_count = n;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    hola_agent_run(agent, "look for todos", NULL, NULL, &result);
    *st_out = (cycling_mock_state_t *)calloc(1, sizeof(**st_out));
    **st_out = *st;
    *result_out = result;
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(paraphrased_shell_repeat_gets_a_nudge_but_never_a_stop) {
    static const char *const cmds[] = {
        "grep -rn TODO src", "rg -n TODO src/", "grep -n -r TODO src", "grep -rni TODO src",
        "rg TODO src", "grep -r TODO ./src", "rg --line-number TODO src", "grep -rnH TODO src"};
    g_decider_asks = 0; g_decider_bad_requests = 0; g_decider_answer = 0.92;
    hola_decision_set_provider(fake_decider, NULL);
    cycling_mock_state_t *st; char *result;
    run_paraphrase_loop(&st, &result, cmds, 8, 8);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_TRUE(g_decider_asks >= 2);
    ASSERT_EQ(g_decider_bad_requests, 0);
    ASSERT_TRUE(st->saw_fuzzy_hint);
    ASSERT_TRUE(st->call_count >= 8);
    ASSERT_TRUE(result == NULL || strstr(result, "returned the same result") == NULL);
    free(result); free(st);
}

TEST(no_nudge_when_the_decider_says_different_or_is_missing) {
    static const char *const cmds[] = {
        "grep -rn TODO src", "rg -n TODO src/", "grep -n -r TODO src", "grep -rni TODO src",
        "rg TODO src", "grep -r TODO ./src", "rg --line-number TODO src", "grep -rnH TODO src"};
    cycling_mock_state_t *st; char *result;

    g_decider_asks = 0; g_decider_bad_requests = 0; g_decider_answer = 0.10;
    hola_decision_set_provider(fake_decider, NULL);
    run_paraphrase_loop(&st, &result, cmds, 8, 8);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_TRUE(g_decider_asks >= 1);
    ASSERT_FALSE(st->saw_fuzzy_hint);
    free(result); free(st);

    g_decider_asks = 0;
    run_paraphrase_loop(&st, &result, cmds, 8, 8);
    ASSERT_EQ(g_decider_asks, 0);
    ASSERT_FALSE(st->saw_fuzzy_hint);
    free(result); free(st);
}

TEST(unrelated_shell_commands_never_request_repeat_decision) {
    static const char *const cmds[] = {"ls /etc", "git log --oneline", "python3 --version", "cat README"};
    g_decider_asks = 0; g_decider_bad_requests = 0; g_decider_answer = 0.99;
    hola_decision_set_provider(fake_decider, NULL);
    cycling_mock_state_t *st; char *result;
    run_paraphrase_loop(&st, &result, cmds, 4, 8);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_EQ(g_decider_asks, 0);
    ASSERT_FALSE(st->saw_fuzzy_hint);
    free(result); free(st);
}

TEST(alternating_shell_commands_are_nudged_then_stopped) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = 12;
    cfg->compression_enabled = false;
    const char *names[] = {"shell_run"};
    const char *commands[] = {"cat A", "cat B"};
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    st->commands = commands;
    st->command_count = 2;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_TRUE(hola_agent_run(agent, "Investigate these files.", NULL, NULL, &result) != 0);
    ASSERT_EQ(st->call_count, 5);
    ASSERT_TRUE(st->saw_repeat_hint);
    ASSERT_NOT_NULL(strstr(result, "returned the same result"));
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(novel_shell_evidence_resets_repeat_streak) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = 12;
    cfg->compression_enabled = false;
    const char *names[] = {"shell_run"};
    const char *commands[] = {"cat A", "cat A", "cat C", "cat A", "cat A"};
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, 5);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    st->commands = commands;
    st->command_count = 5;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Investigate, follow new evidence, then revisit A.",
                             NULL, NULL, &result), 0);
    ASSERT_EQ(st->call_count, 6);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(changing_shell_results_do_not_trigger_repeat_guard) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = 12;
    cfg->compression_enabled = false;
    const char *names[] = {"shell_run"};
    const char *commands[] = {"changing output"};
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, 6);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    st->commands = commands;
    st->command_count = 1;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Check changing results.", NULL, NULL, &result), 0);
    ASSERT_EQ(st->call_count, 7);
    ASSERT_FALSE(st->saw_repeat_hint);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(successful_edit_resets_shell_repeat_window) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    cJSON *params = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t schema = {.name = "edit_project", .description = "edit", .parameters = params};
    hola_tool_registry_register(&reg, "edit_project", "edit", &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_LOW, true, true, true),
        tool_shell_run, check_always, false, NULL, 0);
    cJSON_Delete(params);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->max_turns = 12;
    cfg->compression_enabled = false;
    const char *names[] = {"shell_run", "edit_project"};
    hola_provider_t *prov = make_cycling_mock_provider(names, 2, 8);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Fix code and rerun tests after edits.", NULL, NULL, &result), 0);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    ASSERT_EQ(st->call_count, 9);
    ASSERT_FALSE(st->saw_repeat_hint);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_identical_plugin_error_becomes_fatal) {

    hola_tool_registry_t reg;
    setup_registry(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 12;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;

    const char *names[] = { "edit_bad_path" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 1, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;

    ASSERT_TRUE(rc != 0);
    ASSERT_TRUE(st->call_count < 12);
    ASSERT_TRUE(st->call_count >= 3);
    ASSERT_TRUE(result && strstr(result, "edit_bad_path") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(changing_order_ids_and_interleaved_reads_do_not_hide_same_error) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    const char *names[] = { "order_lookup", "noop_read" };
    hola_provider_t *prov = make_cycling_mock_provider(names, 2, -1);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "check my SUI order", NULL, NULL, &result);
    cycling_mock_state_t *st = (cycling_mock_state_t *)prov->base_url;
    ASSERT_TRUE(rc != 0);
    ASSERT_EQ(st->call_count, 5);
    ASSERT_TRUE(result && strstr(result, "same error three times") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    const char *text;
    const char *tools[3];
    bool null_reply;
} fault_step_t;

typedef struct {
    const fault_step_t *steps;
    unsigned n;
    unsigned calls;
    unsigned next_id;
} fault_state_t;

static int fault_chat(hola_provider_t *p, const char *model,
                      const hola_message_t *messages, const cJSON *tools,
                      float temperature, unsigned max_tokens,
                      hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    fault_state_t *st = (fault_state_t *)p->base_url;
    unsigned i = st->calls < st->n ? st->calls : st->n - 1;
    st->calls++;
    const fault_step_t *step = &st->steps[i];
    *out_resp = NULL;
    if (step->null_reply) return 0;
    hola_response_t *r = hola_response_new();
    if (step->tools[0]) {
        hola_tool_call_t *head = NULL, *tail = NULL;
        for (unsigned k = 0; step->tools[k]; k++) {
            char id[32];
            snprintf(id, sizeof(id), "call%u", ++st->next_id);
            cJSON *a = cJSON_Parse("{}");
            hola_tool_call_t *tc = hola_tool_call_new(id, step->tools[k], a);
            cJSON_Delete(a);
            if (!head) head = tc; else tail->next = tc;
            tail = tc;
        }
        r->tools = head;
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup(step->text);
    }
    *out_resp = r;
    return 0;
}

static int fault_chat_stream(hola_provider_t *p, const char *model,
                             const hola_message_t *messages, const cJSON *tools,
                             float temperature, unsigned max_tokens,
                             hola_response_t **out_resp,
                             void (*on_delta)(const char *, void *),
                             void (*on_reasoning)(const char *, void *),
                             void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return fault_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_fault_provider(const fault_step_t *steps, unsigned n) {
    static const hola_provider_vtable_t vt = {
        .chat = fault_chat,
        .chat_stream = fault_chat_stream,
        .destroy = cycling_mock_destroy,
        .last_http_status = cycling_mock_status,
        .last_error = cycling_mock_err,
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    fault_state_t *st = calloc(1, sizeof(*st));
    st->steps = steps;
    st->n = n;
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *fault_tool_interrupt(const char *name, const cJSON *args,
                                                const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id;
    hola_agent_interrupt((hola_agent_t *)ud);
    return hola_tool_result_new_success("first call done");
}

static hola_tool_result_t *fault_tool_ok(const char *name, const cJSON *args,
                                         const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("second call result");
}

static char fault_root[PATH_MAX];
static char fault_plan_path[PATH_MAX * 2];

static hola_tool_result_t *fault_tool_create_plan(const char *name, const cJSON *args,
                                                  const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id;
    hola_agent_t *agent = (hola_agent_t *)ud;
    hola_task_plan_t *plan = hola_task_plan_create("fault plan");
    hola_task_plan_add_task(plan, "open step", NULL, 0, NULL);
    hola_task_plan_set_session(plan, hola_agent_session_id(agent));
    hola_task_plan_save(fault_root, plan);
    snprintf(fault_plan_path, sizeof(fault_plan_path), "%s/.hola/tasks/%s.json",
             fault_root, plan->id);
    hola_task_plan_free(plan);
    return hola_tool_result_new_success("plan created");
}

static hola_tool_result_t *fault_tool_drop_plan(const char *name, const cJSON *args,
                                                const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    unlink(fault_plan_path);
    return hola_tool_result_new_success("plan file removed");
}

static void fault_register_tool(hola_tool_registry_t *reg, const char *name,
                                hola_tool_handler_fn fn) {
    cJSON *sp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t sc = { .name = (char *)name, .description = "fault", .parameters = sp };
    hola_tool_registry_register(reg, name, "test", &sc,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false),
        fn, check_always, false, "x", 0);
    cJSON_Delete(sp);
}

TEST(batch_interrupt_answers_remaining_calls_and_skips_nudge) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    fault_register_tool(&reg, "interrupt_probe", fault_tool_interrupt);
    fault_register_tool(&reg, "probe_two", fault_tool_ok);

    static const fault_step_t steps[] = {
        { NULL, { "interrupt_probe", "probe_two", NULL }, false },
        { "Done.", { NULL }, false },
    };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 6;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_fault_provider(steps, 2);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    hola_agent_run(agent, "do two things", NULL, NULL, &result);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strcmp(result, "Interrupted.") == 0);

    bool filled = false, nudged = false;
    for (const hola_message_t *m = hola_agent_messages(agent); m; m = m->next) {
        if (m->role == HOLA_ROLE_TOOL && m->tool_call_id && strcmp(m->tool_call_id, "call2") == 0)
            filled = m->content && strstr(m->content, "[interrupted]") != NULL;
        if (m->control) nudged = true;
    }
    ASSERT_TRUE(filled);
    ASSERT_FALSE(nudged);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(empty_provider_replies_end_the_run_without_spinning) {
    hola_tool_registry_t reg;
    setup_registry(&reg);
    static const fault_step_t steps[] = { { NULL, { NULL }, true } };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 0;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_fault_provider(steps, 1);
    fault_state_t *st = (fault_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "do something", NULL, NULL, &result);
    ASSERT_TRUE(rc != 0);
    ASSERT_EQ(st->calls, 3u);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "no response") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(unloadable_plan_is_unpinned_so_it_stops_blocking_completion) {
    char root[] = "/tmp/hola-plan-fault-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    snprintf(fault_root, sizeof(fault_root), "%s", root);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    fault_register_tool(&reg, "create_plan", fault_tool_create_plan);
    fault_register_tool(&reg, "drop_plan", fault_tool_drop_plan);

    static const fault_step_t steps[] = {
        { NULL, { "create_plan", NULL }, false },
        { NULL, { "drop_plan", NULL }, false },
        { "Done.", { NULL }, false },
    };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 8;
    cfg->max_tokens = 64;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->project_root = strdup(root);
    hola_provider_t *prov = make_fault_provider(steps, 3);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "make a plan and report", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strcmp(result, "Done.") == 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

int main(void) {
    RUN_TEST(batch_interrupt_answers_remaining_calls_and_skips_nudge);
    RUN_TEST(empty_provider_replies_end_the_run_without_spinning);
    RUN_TEST(unloadable_plan_is_unpinned_so_it_stops_blocking_completion);
    RUN_TEST(repeated_same_invalid_tool_becomes_fatal);
    RUN_TEST(schema_repair_nudge_does_not_split_tool_call_group);
    RUN_TEST(alternating_invalid_tools_hit_total_invalid_cap);
    RUN_TEST(max_turns_zero_still_stops_on_invalid_cap);
    RUN_TEST(repeated_identical_shell_call_becomes_fatal);
    RUN_TEST(repeated_unknown_tool_with_same_result_is_stopped);
    RUN_TEST(alternating_shell_commands_are_nudged_then_stopped);
    RUN_TEST(cosmetic_variants_of_one_shell_command_become_fatal);
    RUN_TEST(paraphrased_shell_repeat_gets_a_nudge_but_never_a_stop);
    RUN_TEST(no_nudge_when_the_decider_says_different_or_is_missing);
    RUN_TEST(unrelated_shell_commands_never_request_repeat_decision);
    RUN_TEST(novel_shell_evidence_resets_repeat_streak);
    RUN_TEST(changing_shell_results_do_not_trigger_repeat_guard);
    RUN_TEST(successful_edit_resets_shell_repeat_window);
    RUN_TEST(repeated_identical_plugin_error_becomes_fatal);
    RUN_TEST(changing_order_ids_and_interleaved_reads_do_not_hide_same_error);
    return REPORT();
}
