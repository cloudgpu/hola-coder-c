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
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { char seen[16]; unsigned visible_tools; } effort_state_t;

static int effort_chat(hola_provider_t *p, const char *model,
                       const hola_message_t *messages, const cJSON *tools,
                       float temperature, unsigned max_tokens,
                       hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    effort_state_t *st = (effort_state_t *)p->base_url;
    snprintf(st->seen, sizeof(st->seen), "%s", p->reasoning_effort ? p->reasoning_effort : "(none)");
    st->visible_tools = (unsigned)cJSON_GetArraySize(tools);
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("Here is the answer.");
    *out_resp = r;
    return 0;
}

static int effort_stream(hola_provider_t *p, const char *model,
                         const hola_message_t *messages, const cJSON *tools,
                         float temperature, unsigned max_tokens,
                         hola_response_t **out_resp,
                         void (*on_delta)(const char*, void*),
                         void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return effort_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->provider_name); free(p->model); free(p->base_url); free(p->api_key); free(p);
}
static long mock_last_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *mock_last_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_tool_result_t *routing_read(const char *name, const cJSON *args,
                                        const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success("ok");
}

static unsigned probe_for_task(const char *task, char out[16], bool tools_enabled) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = tools_enabled;
    cfg->skip_context_files = true;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    if (tools_enabled) {
        cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
        hola_tool_schema_t schema = { .name = "read_file", .description = "Read a file", .parameters = params };
        hola_tool_registry_register(&reg, "read_file", "fs", &schema,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            routing_read, NULL, false, "", 0);
        cJSON_Delete(params);
    }
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = effort_chat, .chat_stream = effort_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(effort_state_t));
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    hola_agent_run(agent, task, NULL, NULL, &result);
    free(result);
    snprintf(out, 16, "%s", ((effort_state_t *)prov->base_url)->seen);
    unsigned visible_tools = ((effort_state_t *)prov->base_url)->visible_tools;
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    return visible_tools;
}

static bool laya_ready(void) {
    if (getenv("HOLA_SKIP_LAYA_TESTS")) {
        fprintf(stderr, "SKIP: HOLA_SKIP_LAYA_TESTS is set\n");
        return false;
    }
    if (!getenv("HOLA_LAYA_LIBRARY"))
        setenv("HOLA_LAYA_LIBRARY", "../foundation_apps/hola-coder/bin/libhola-laya.so", 0);
    static hola_tool_registry_t reg;
    static bool reg_ready;
    if (!reg_ready) { hola_tool_registry_init(&reg); reg_ready = true; }
    if (access("../foundation_apps/hola-coder/plugins/laya.so", R_OK) != 0 ||
        access(getenv("HOLA_LAYA_LIBRARY"), R_OK) != 0) {
        fprintf(stderr, "SKIP: Laya plugin or bridge not built\n");
        return false;
    }

    if (!hola_plugin_load("../foundation_apps/hola-coder/plugins/laya.so", &reg)) {
        fprintf(stderr, "SKIP: Laya plugin did not load: %s\n", hola_plugin_last_error());
        return false;
    }
    const char *status = hola_decision_status();
    if (!hola_decision_available() || !status || strcmp(status, "ready") != 0) {
        fprintf(stderr, "SKIP: Laya model is not cached (%s); not downloading from a test\n",
                status ? status : "no status");
        hola_decision_set_provider(NULL, NULL);
        return false;
    }
    return true;
}

TEST(laya_lowers_reasoning_for_lookups_and_keeps_it_for_hard_tasks) {
    if (!laya_ready()) return;
    setenv("HOLA_REASONING_STRENGTH", "high", 1);
    unsetenv("HOLA_REASONING_DIRECT");
    unsetenv("HOLA_ADAPTIVE_REASONING");

    static const char *const direct_tasks[] = {
        "what port does ssh use by default?",
        "what is 2+3?",
        "list the files in the current directory",
        NULL
    };
    static const char *const hard_tasks[] = {
        "Refactor the session store to support async writes and fix the deadlock in the retry engine",
        "the test suite segfaults intermittently; find the root cause and fix it",
        "design a migration plan from sqlite to postgres with zero downtime",
        NULL
    };
    char buf[16];
    char *level = buf;
    for (int i = 0; direct_tasks[i]; i++) {
        probe_for_task(direct_tasks[i], buf, false);
        if (strcmp(level, "minimal") != 0)
            fprintf(stderr, "expected minimal for: %s (got %s)\n", direct_tasks[i], level);
        ASSERT_STREQ(level, "minimal");
    }
    for (int i = 0; hard_tasks[i]; i++) {
        probe_for_task(hard_tasks[i], buf, false);
        if (strcmp(level, "high") != 0)
            fprintf(stderr, "expected high for: %s (got %s)\n", hard_tasks[i], level);
        ASSERT_STREQ(level, "high");
    }
    unsetenv("HOLA_REASONING_STRENGTH");
    unsetenv("HOLA_ADAPTIVE_TOOLS");
    ASSERT_EQ(probe_for_task("Hi", buf, true), 0);
    ASSERT_TRUE(probe_for_task("What are my Kraken wallet balances right now?", buf, true) > 0);
    ASSERT_TRUE(probe_for_task("What tools do you have?", buf, true) > 0);
    ASSERT_TRUE(probe_for_task("Check it again", buf, true) > 0);
    ASSERT_TRUE(probe_for_task("Hi, check my Kraken wallet balances", buf, true) > 0);
    ASSERT_TRUE(probe_for_task("How does the market look now?", buf, true) > 0);
    hola_decision_set_provider(NULL, NULL);
}

int main(void) {
    RUN_TEST(laya_lowers_reasoning_for_lookups_and_keeps_it_for_hard_tasks);
    return REPORT();
}
