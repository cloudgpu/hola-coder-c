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

#include "hola/prompt_builder.h"
#include "hola/agent_config.h"
#include "hola/tool_registry.h"
#include "hola/knowledge_graph.h"
#include "hola/hpl_compiler.h"
#include "hola/hpl_provider_adapter.h"
#include "hola/token_estimator.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int test_count = 0;
static int fail_count = 0;

#define ASSERT_TRUE(cond) do { \
    test_count++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        fail_count++; \
    } \
} while (0)

#define ASSERT_NOT_NULL(p) ASSERT_TRUE((p) != NULL)
#define ASSERT_NULL(p)    ASSERT_TRUE((p) == NULL)
#define ASSERT_STR_EQ(a, b) ASSERT_TRUE(strcmp((a), (b)) == 0)
#define ASSERT_STR_CONTAINS(hay, needle) ASSERT_TRUE(strstr((hay), (needle)) != NULL)
#define ASSERT_STR_ABSENT(hay, needle)  ASSERT_TRUE(strstr((hay), (needle)) == NULL)

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args,
    const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success("ok");
}

static hola_tool_registry_t make_registry(int n_tools) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    for (int i = 0; i < n_tools; i++) {
        char name[32], desc[64];
        snprintf(name, sizeof(name), "tool_%d", i);
        snprintf(desc, sizeof(desc), "Test tool %d", i);
        cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"arg1\":{\"type\":\"string\"}}}");
        hola_tool_schema_t s = { .name = name, .description = desc, .parameters = params };
        hola_tool_registry_register(&reg, name, "test", &s,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            dummy_handler, NULL, false, "🔧", 0);
        cJSON_Delete(params);
    }
    return reg;
}

static void free_tiers(hola_prompt_tiers_t *t) {
    hola_prompt_tiers_free(t);
    free(t);
}

static void test_hpl_build_basic(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(2);

    char *prompt = hola_prompt_build_hpl(cfg, &reg, "sess-1", "m", "p", NULL);
    ASSERT_NOT_NULL(prompt);
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7header");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7task");

    free(prompt);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_build_has_sections(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(2);
    hola_knowledge_graph_t *graph = hola_graph_new();
    unsigned n1 = hola_graph_add_node(graph, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned n2 = hola_graph_add_node(graph, HOLA_GRAPH_NODE_FUNC, "main");
    hola_graph_add_edge(graph, n1, HOLA_GRAPH_PRED_CONTAINS, n2);

    char *prompt = hola_prompt_build_hpl(cfg, &reg, "sess-1", "m", "p", graph);
    ASSERT_NOT_NULL(prompt);

    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7header");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7identity");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7" "env");
    ASSERT_TRUE(strstr(prompt, "\xC2\xA7" "dict") == NULL);
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7tools");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7graph");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7" "context");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7" "files");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7memory");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7plan");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7session");
    ASSERT_STR_CONTAINS(prompt, "\xC2\xA7task");

    free(prompt);
    hola_graph_free(graph);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_returns_struct(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_NOT_NULL(t->full);
    ASSERT_TRUE(strlen(t->tier0_hash) == 64);
    ASSERT_TRUE(strlen(t->tier1_hash) == 64);
    ASSERT_TRUE(t->budget.tier0_tokens > 0);

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_deterministic(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(2);

    char *p1 = hola_prompt_build_hpl(cfg, &reg, "s", "m", "p", NULL);
    char *p2 = hola_prompt_build_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(p1);
    ASSERT_NOT_NULL(p2);
    ASSERT_STR_EQ(p1, p2);

    free(p1);
    free(p2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_with_graph(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);
    hola_knowledge_graph_t *graph = hola_graph_new();
    hola_graph_add_node(graph, HOLA_GRAPH_NODE_FILE, "src/a.c");
    hola_graph_add_node(graph, HOLA_GRAPH_NODE_FUNC, "helper");

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", graph);
    ASSERT_NOT_NULL(t);
    ASSERT_NOT_NULL(t->tier1);
    ASSERT_STR_CONTAINS(t->tier1, "src/a.c");

    free_tiers(t);
    hola_graph_free(graph);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_with_tools(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(3);

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);

    ASSERT_TRUE(strstr(t->tier0, "tool_0") == NULL);
    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tools: count=3 native");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_with_files(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);
    hola_prompt_file_t files[1];
    files[0].path = "test.txt";
    files[0].content = "file content here\n";
    files[0].start_line = 0;
    files[0].end_line = 0;

    hola_prompt_input_t in = {0};
    in.user_prompt = "read it";
    in.config = cfg;
    in.registry = &reg;
    in.files = files;
    in.file_count = 1;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);
    ASSERT_STR_CONTAINS(t->tier1, "test.txt");
    ASSERT_STR_CONTAINS(t->tier1, "file content here");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_minimal_mode(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_input_t in = {0};
    in.user_prompt = "quick";
    in.config = cfg;
    in.registry = &reg;
    in.minimal_mode = true;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);
    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7header");
    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tools");
    ASSERT_STR_ABSENT(t->tier0, "\xC2\xA7identity");
    ASSERT_TRUE(t->tier1[0] == '\0');
    ASSERT_STR_CONTAINS(t->tier2, "quick");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_backward_compat(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->use_hpl_prompt = false;
    hola_tool_registry_t reg = make_registry(1);

    char *prompt = hola_prompt_build_system_prompt(cfg, &reg, "s", "m", "p");
    ASSERT_NOT_NULL(prompt);
    ASSERT_TRUE(strlen(prompt) > 0);

    free(prompt);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_adapter_openai_messages(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);

    const hpl_provider_adapter_t *ad = hpl_adapter_get(HPL_PROVIDER_OPENAI);
    ASSERT_NOT_NULL(ad);
    cJSON *msgs = ad->build_messages(t, &reg, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_IsArray(msgs));

    cJSON *sys = cJSON_GetArrayItem(msgs, 0);
    ASSERT_NOT_NULL(sys);
    ASSERT_TRUE(cJSON_HasObjectItem(sys, "role"));
    ASSERT_TRUE(cJSON_HasObjectItem(sys, "content"));
    cJSON *role = cJSON_GetObjectItem(sys, "role");
    ASSERT_TRUE(cJSON_IsString(role));
    ASSERT_STR_EQ(role->valuestring, "system");

    cJSON *tools = ad->build_tools(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_IsArray(tools));

    ad->apply_cache(msgs, t);

    cJSON_Delete(msgs);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_adapter_anthropic_messages(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);

    const hpl_provider_adapter_t *ad = hpl_adapter_get(HPL_PROVIDER_ANTHROPIC);
    ASSERT_NOT_NULL(ad);
    cJSON *msgs = ad->build_messages(t, &reg, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_IsArray(msgs));

    cJSON *sys = cJSON_GetArrayItem(msgs, 0);
    ASSERT_NOT_NULL(sys);
    ASSERT_TRUE(cJSON_HasObjectItem(sys, "content"));

    ad->apply_cache(msgs, t);

    cJSON *content = cJSON_GetObjectItem(sys, "content");
    ASSERT_TRUE(cJSON_IsArray(content));
    cJSON *block = cJSON_GetArrayItem(content, 0);
    ASSERT_NOT_NULL(block);
    cJSON *cc = cJSON_GetObjectItem(block, "cache_control");
    ASSERT_NOT_NULL(cc);
    cJSON *cc_type = cJSON_GetObjectItem(cc, "type");
    ASSERT_TRUE(cJSON_IsString(cc_type));
    ASSERT_STR_EQ(cc_type->valuestring, "ephemeral");

    cJSON *tools = ad->build_tools(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_IsArray(tools));

    cJSON_Delete(msgs);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_adapter_ollama_messages(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);

    const hpl_provider_adapter_t *ad = hpl_adapter_get(HPL_PROVIDER_OLLAMA);
    ASSERT_NOT_NULL(ad);
    cJSON *msgs = ad->build_messages(t, &reg, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_IsArray(msgs));

    size_t n = cJSON_GetArraySize(msgs);
    ASSERT_TRUE(n == 1);

    cJSON *tools = ad->build_tools(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_IsArray(tools));

    cJSON_Delete(msgs);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_token_count(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_TRUE(t->budget.tier0_tokens > 0);
    ASSERT_TRUE(t->budget.tier2_tokens > 0);
    ASSERT_TRUE(t->budget.tier0_tokens + t->budget.tier1_tokens + t->budget.tier2_tokens
        <= (unsigned)hola_hpl_estimate_tokens(t->full) + 2);

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_tier0_hash_stable(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(2);

    hola_prompt_tiers_t *t1 = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    hola_prompt_tiers_t *t2 = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t1);
    ASSERT_NOT_NULL(t2);
    ASSERT_STR_EQ(t1->tier0_hash, t2->tier0_hash);

    free_tiers(t1);
    free_tiers(t2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_tier1_hash_changes(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);

    hola_prompt_tiers_t *t1 = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    hola_knowledge_graph_t *graph = hola_graph_new();
    hola_graph_add_node(graph, HOLA_GRAPH_NODE_FILE, "newfile.c");
    hola_prompt_tiers_t *t2 = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", graph);

    ASSERT_NOT_NULL(t1);
    ASSERT_NOT_NULL(t2);
    ASSERT_TRUE(strcmp(t1->tier1_hash, t2->tier1_hash) != 0);

    free_tiers(t1);
    free_tiers(t2);
    hola_graph_free(graph);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_full_pipeline(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(2);
    hola_knowledge_graph_t *graph = hola_graph_new();
    hola_graph_add_node(graph, HOLA_GRAPH_NODE_FILE, "src/main.c");
    hola_graph_add_node(graph, HOLA_GRAPH_NODE_FUNC, "main");

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", graph);
    ASSERT_NOT_NULL(t);

    const hpl_provider_adapter_t *ad = hpl_adapter_get(HPL_PROVIDER_OPENAI);
    ASSERT_NOT_NULL(ad);
    cJSON *msgs = ad->build_messages(t, &reg, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_IsArray(msgs));

    char *rendered = cJSON_PrintUnformatted(msgs);
    ASSERT_NOT_NULL(rendered);
    cJSON *parsed = cJSON_Parse(rendered);
    ASSERT_NOT_NULL(parsed);

    cJSON_Delete(parsed);
    free(rendered);
    cJSON_Delete(msgs);
    free_tiers(t);
    hola_graph_free(graph);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_with_memory(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);
    hola_project_memory_t mem = {0};
    mem.model = "mem-model";
    mem.verify_command = "make test";
    mem.project_md = "notes";

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;
    in.memory = &mem;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);
    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7memory");
    ASSERT_STR_CONTAINS(t->tier2, "mem-model");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_with_plan(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);
    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;
    in.plan_text = "[x] step 1\n[ ] step 2\n";

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);
    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7plan");
    ASSERT_STR_CONTAINS(t->tier2, "step 1");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_env_abbreviated(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, "s", "m", "p", NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7" "env\n");
    ASSERT_STR_ABSENT(t->tier0, "## Environment");
    ASSERT_STR_ABSENT(t->tier0, "## Active Plan");
    ASSERT_STR_ABSENT(t->tier0, "## Context Files");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_hpl_compile_no_crash_on_nulls(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_tool_registry_t reg = make_registry(0);

    hola_prompt_tiers_t *t = hola_prompt_compile_hpl(cfg, &reg, NULL, NULL, NULL, NULL);
    ASSERT_NOT_NULL(t);
    ASSERT_STR_CONTAINS(t->tier1, "\xC2\xA7graph: nodes=0");
    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7memory: count=0");
    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7plan: tasks=0");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

int main(void) {
    fprintf(stderr, "RUN test_hpl_integration\n");

    test_hpl_build_basic();
    test_hpl_build_has_sections();
    test_hpl_compile_returns_struct();
    test_hpl_compile_deterministic();
    test_hpl_compile_with_graph();
    test_hpl_compile_with_tools();
    test_hpl_compile_with_files();
    test_hpl_compile_minimal_mode();
    test_hpl_compile_backward_compat();
    test_hpl_adapter_openai_messages();
    test_hpl_adapter_anthropic_messages();
    test_hpl_adapter_ollama_messages();
    test_hpl_compile_token_count();
    test_hpl_compile_tier0_hash_stable();
    test_hpl_compile_tier1_hash_changes();
    test_hpl_full_pipeline();
    test_hpl_compile_with_memory();
    test_hpl_compile_with_plan();
    test_hpl_compile_env_abbreviated();
    test_hpl_compile_no_crash_on_nulls();

    fprintf(stderr, "  %d checks, %d failures\n", test_count, fail_count);
    if (fail_count > 0) {
        fprintf(stderr, "FAIL: test_hpl_integration had %d failures\n", fail_count);
        return 1;
    }
    fprintf(stderr, "All HPL integration tests passed.\n");
    return 0;
}
