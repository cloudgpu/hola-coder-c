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

#include "hola/hpl_compiler.h"
#include "hola/agent_config.h"
#include "hola/tool_registry.h"
#include "hola/knowledge_graph.h"
#include "hola/project_memory.h"
#include "hola/token_estimator.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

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
        cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"arg1\":{\"type\":\"string\"},\"arg2\":{\"type\":\"integer\"}},\"required\":[\"arg1\"]}");
        hola_tool_schema_t s = { .name = name, .description = desc, .parameters = params };
        hola_tool_registry_register(&reg, name, "test", &s,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            dummy_handler, NULL, false, "🔧", 0);
        cJSON_Delete(params);
    }
    return reg;
}

static hola_agent_config_t *make_config(void) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    return cfg;
}

static void free_tiers(hola_prompt_tiers_t *t) {
    hola_prompt_tiers_free(t);
    free(t);
}

static void test_compile_null_input(void) {
    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(NULL, &err);
    ASSERT_NULL(t);
    ASSERT_NOT_NULL(err);
    free(err);
}

static void test_compile_null_prompt(void) {
    hola_prompt_input_t in = {0};
    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NULL(t);
    ASSERT_NOT_NULL(err);
    free(err);
}

static void test_compile_basic(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(2);
    hola_prompt_input_t in = {0};
    in.user_prompt = "Hello, world!";
    in.config = cfg;
    in.registry = &reg;
    in.model = "test-model";
    in.provider_name = "test-provider";

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_NOT_NULL(t->tier0);
    ASSERT_NOT_NULL(t->tier1);
    ASSERT_NOT_NULL(t->tier2);
    ASSERT_NOT_NULL(t->full);

    ASSERT_STR_CONTAINS(t->full, t->tier0);
    ASSERT_STR_CONTAINS(t->full, t->tier2);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7header");

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7identity");

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tools: count=");
    ASSERT_STR_CONTAINS(t->tier0, " native");
    ASSERT_TRUE(strstr(t->tier0, "\xC2\xA7" "dict") == NULL);

    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7task");
    ASSERT_STR_CONTAINS(t->tier2, "Hello, world!");

    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7session");

    ASSERT_TRUE(strlen(t->tier0_hash) == 64);
    ASSERT_TRUE(strlen(t->tier1_hash) == 64);

    ASSERT_TRUE(t->budget.tier0_tokens > 0);

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_minimal_mode(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_input_t in = {0};
    in.user_prompt = "Quick task";
    in.config = cfg;
    in.registry = &reg;
    in.minimal_mode = true;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7header");
    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tools");

    ASSERT_TRUE(strstr(t->tier0, "\xC2\xA7identity") == NULL);

    ASSERT_TRUE(t->tier1[0] == '\0');

    ASSERT_STR_CONTAINS(t->tier2, "Quick task");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_tool_table_format(void) {
    hola_agent_config_t *cfg = make_config();

    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_XML;
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "tool_0");

    ASSERT_STR_CONTAINS(t->tier0, " | ");

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7" "dict");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_with_files(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);
    hola_prompt_file_t files[1];
    files[0].path = "test.txt";
    files[0].content = "This is test file content.\nLine 2.\n";
    files[0].start_line = 0;
    files[0].end_line = 0;

    hola_prompt_input_t in = {0};
    in.user_prompt = "Read the file";
    in.config = cfg;
    in.registry = &reg;
    in.files = files;
    in.file_count = 1;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier1, "test.txt");
    ASSERT_STR_CONTAINS(t->tier1, "This is test file content.");

    ASSERT_STR_CONTAINS(t->tier1, "hash=");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_with_graph(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);
    hola_knowledge_graph_t *graph = hola_graph_new();
    unsigned n1 = hola_graph_add_node(graph, HOLA_GRAPH_NODE_FILE, "test.c");
    unsigned n2 = hola_graph_add_node(graph, HOLA_GRAPH_NODE_FUNC, "main");
    hola_graph_add_edge(graph, n1, HOLA_GRAPH_PRED_CONTAINS, n2);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;
    in.graph = graph;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier1, "\xC2\xA7graph");

    free_tiers(t);
    hola_graph_free(graph);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_with_memory(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);
    hola_project_memory_t mem = {0};
    mem.model = "test-model-x";
    mem.verify_command = "make test";
    mem.project_md = "Project notes here";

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
    ASSERT_STR_CONTAINS(t->tier2, "test-model-x");
    ASSERT_STR_CONTAINS(t->tier2, "make test");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_with_plan(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);
    const char *plan = "[x] Task 1\n[ ] Task 2\n[~] Task 3\n";

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;
    in.plan_text = plan;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier2, "\xC2\xA7plan");
    ASSERT_STR_CONTAINS(t->tier2, "Task 1");
    ASSERT_STR_CONTAINS(t->tier2, "Task 2");
    ASSERT_STR_CONTAINS(t->tier2, "Task 3");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_tool_parser_xml(void) {
    hola_agent_config_t *cfg = make_config();
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_XML;
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tool_format");
    ASSERT_STR_CONTAINS(t->tier0, "TOOL_NAME");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_tool_parser_json(void) {
    hola_agent_config_t *cfg = make_config();
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_JSON;
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tool_format");
    ASSERT_STR_CONTAINS(t->tier0, "JSON");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_tool_parser_qwen(void) {
    hola_agent_config_t *cfg = make_config();
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_QWEN;
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tool_format");
    ASSERT_STR_CONTAINS(t->tier0, "Qwen");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_openai_no_tool_format(void) {
    hola_agent_config_t *cfg = make_config();
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_OPENAI;
    hola_tool_registry_t reg = make_registry(1);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_TRUE(strstr(t->tier0, "\xC2\xA7tool_format") == NULL);

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_sha256_hex(void) {
    char hash[65];
    hola_hpl_sha256_hex("hello", hash);
    ASSERT_TRUE(strlen(hash) == 64);

    ASSERT_STR_EQ(hash, "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
}

static void test_sha256_hex_empty(void) {
    char hash[65];
    hola_hpl_sha256_hex("", hash);
    ASSERT_TRUE(strlen(hash) == 64);

    ASSERT_STR_EQ(hash, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

static void test_estimate_tokens(void) {
    unsigned tokens = hola_hpl_estimate_tokens("hello world");
    ASSERT_TRUE(tokens > 0);

    ASSERT_TRUE(tokens <= 10);
}

static void test_compile_deterministic_hash(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(2);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test prompt";
    in.config = cfg;
    in.registry = &reg;
    in.model = "m";
    in.provider_name = "p";

    char *err1 = NULL, *err2 = NULL;
    hola_prompt_tiers_t *t1 = hola_hpl_compile(&in, &err1);
    hola_prompt_tiers_t *t2 = hola_hpl_compile(&in, &err2);

    ASSERT_NOT_NULL(t1);
    ASSERT_NOT_NULL(t2);
    ASSERT_NULL(err1);
    ASSERT_NULL(err2);

    ASSERT_STR_EQ(t1->tier0_hash, t2->tier0_hash);
    ASSERT_STR_EQ(t1->tier1_hash, t2->tier1_hash);

    free_tiers(t1);
    free_tiers(t2);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_env_section(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7" "env");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static void test_compile_no_registry(void) {
    hola_agent_config_t *cfg = make_config();

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = NULL;

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier0, "\xC2\xA7tools: count=0");

    free_tiers(t);
    hola_agent_config_free(cfg);
}

static void test_compile_session_info(void) {
    hola_agent_config_t *cfg = make_config();
    hola_tool_registry_t reg = make_registry(0);

    hola_prompt_input_t in = {0};
    in.user_prompt = "test";
    in.config = cfg;
    in.registry = &reg;
    in.session_id = "test-session-42";
    in.model = "gpt-test";
    in.provider_name = "openai-test";

    char *err = NULL;
    hola_prompt_tiers_t *t = hola_hpl_compile(&in, &err);
    ASSERT_NOT_NULL(t);
    ASSERT_NULL(err);

    ASSERT_STR_CONTAINS(t->tier2, "test-session-42");
    ASSERT_STR_CONTAINS(t->tier2, "gpt-test");
    ASSERT_STR_CONTAINS(t->tier2, "openai-test");

    free_tiers(t);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

int main(void) {
    fprintf(stderr, "RUN test_hpl_compiler\n");

    test_compile_null_input();
    test_compile_null_prompt();
    test_compile_basic();
    test_compile_minimal_mode();
    test_compile_tool_table_format();
    test_compile_with_files();
    test_compile_with_graph();
    test_compile_with_memory();
    test_compile_with_plan();
    test_compile_tool_parser_xml();
    test_compile_tool_parser_json();
    test_compile_tool_parser_qwen();
    test_compile_openai_no_tool_format();
    test_sha256_hex();
    test_sha256_hex_empty();
    test_estimate_tokens();
    test_compile_deterministic_hash();
    test_compile_env_section();
    test_compile_no_registry();
    test_compile_session_info();

    fprintf(stderr, "  %d checks, %d failures\n", test_count, fail_count);
    if (fail_count > 0) {
        fprintf(stderr, "FAIL: test_hpl_compiler had %d failures\n", fail_count);
        return 1;
    }
    fprintf(stderr, "All HPL compiler tests passed.\n");
    return 0;
}
