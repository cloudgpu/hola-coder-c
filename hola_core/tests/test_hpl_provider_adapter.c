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

#include "hola/hpl_provider_adapter.h"
#include "hola/hpl_compiler.h"
#include "hola/agent_config.h"
#include "hola/tool_registry.h"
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

static hola_prompt_tiers_t *make_tiers(void) {
    hola_prompt_tiers_t *t = calloc(1, sizeof(*t));
    t->tier0 = strdup("tier zero content");
    t->tier1 = strdup("tier one content");
    t->tier2 = strdup("tier two content");
    strcpy(t->tier0_hash, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(t->tier1_hash, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    return t;
}

static void free_tiers(hola_prompt_tiers_t *t) {
    hola_prompt_tiers_free(t);
    free(t);
}

static cJSON *make_history(void) {
    cJSON *h = cJSON_CreateArray();
    cJSON *m1 = cJSON_CreateObject();
    cJSON_AddStringToObject(m1, "role", "user");
    cJSON_AddStringToObject(m1, "content", "earlier question");
    cJSON_AddItemToArray(h, m1);
    cJSON *m2 = cJSON_CreateObject();
    cJSON_AddStringToObject(m2, "role", "assistant");
    cJSON_AddStringToObject(m2, "content", "earlier answer");
    cJSON_AddItemToArray(h, m2);
    return h;
}

static void test_adapter_get_openai(void) {
    const hpl_provider_adapter_t *a = hpl_adapter_get(HPL_PROVIDER_OPENAI);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_EQ(a->name, "openai");
}

static void test_adapter_get_anthropic(void) {
    const hpl_provider_adapter_t *a = hpl_adapter_get(HPL_PROVIDER_ANTHROPIC);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_EQ(a->name, "anthropic");
}

static void test_adapter_get_ollama(void) {
    const hpl_provider_adapter_t *a = hpl_adapter_get(HPL_PROVIDER_OLLAMA);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_EQ(a->name, "ollama");
}

static void test_adapter_get_unknown(void) {
    const hpl_provider_adapter_t *a = hpl_adapter_get((hpl_provider_t)999);
    ASSERT_NULL(a);
}

static void test_openai_messages_has_system(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_openai(t, NULL, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_IsArray(msgs));
    cJSON *first = cJSON_GetArrayItem(msgs, 0);
    ASSERT_NOT_NULL(first);
    cJSON *role = cJSON_GetObjectItemCaseSensitive(first, "role");
    ASSERT_TRUE(role && cJSON_IsString(role) && strcmp(role->valuestring, "system") == 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(first, "content");
    ASSERT_TRUE(content && cJSON_IsString(content));
    ASSERT_TRUE(strstr(content->valuestring, "tier zero content") != NULL);
    ASSERT_TRUE(strstr(content->valuestring, "tier one content") != NULL);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_openai_messages_has_user(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_openai(t, NULL, NULL);
    ASSERT_NOT_NULL(msgs);
    int n = cJSON_GetArraySize(msgs);
    cJSON *last = cJSON_GetArrayItem(msgs, n - 1);
    cJSON *role = cJSON_GetObjectItemCaseSensitive(last, "role");
    ASSERT_TRUE(role && cJSON_IsString(role) && strcmp(role->valuestring, "user") == 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(last, "content");
    ASSERT_TRUE(content && cJSON_IsString(content));
    ASSERT_STR_EQ(content->valuestring, "tier two content");
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_openai_messages_includes_history(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *history = make_history();
    cJSON *msgs = hpl_adapter_build_messages_openai(t, NULL, history);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_GetArraySize(msgs) == 4);
    cJSON *m2 = cJSON_GetArrayItem(msgs, 1);
    cJSON *c2 = cJSON_GetObjectItemCaseSensitive(m2, "content");
    ASSERT_TRUE(c2 && cJSON_IsString(c2) && strcmp(c2->valuestring, "earlier question") == 0);
    cJSON *m3 = cJSON_GetArrayItem(msgs, 2);
    cJSON *c3 = cJSON_GetObjectItemCaseSensitive(m3, "content");
    ASSERT_TRUE(c3 && cJSON_IsString(c3) && strcmp(c3->valuestring, "earlier answer") == 0);
    cJSON_Delete(msgs);
    cJSON_Delete(history);
    free_tiers(t);
}

static void test_openai_messages_empty_history(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_openai(t, NULL, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_GetArraySize(msgs) == 2);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_openai_tools_format(void) {
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *tools = hpl_adapter_build_tools_openai(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_IsArray(tools));
    ASSERT_TRUE(cJSON_GetArraySize(tools) == 1);
    cJSON *tool0 = cJSON_GetArrayItem(tools, 0);
    cJSON *func = cJSON_GetObjectItemCaseSensitive(tool0, "function");
    ASSERT_NOT_NULL(func);
    cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
    ASSERT_TRUE(name && cJSON_IsString(name) && strcmp(name->valuestring, "tool_0") == 0);
    cJSON *desc = cJSON_GetObjectItemCaseSensitive(func, "description");
    ASSERT_TRUE(desc && cJSON_IsString(desc));
    cJSON *params = cJSON_GetObjectItemCaseSensitive(func, "parameters");
    ASSERT_NOT_NULL(params);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
}

static void test_openai_tools_empty_registry(void) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *tools = hpl_adapter_build_tools_openai(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_GetArraySize(tools) == 0);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
}

static void test_anthropic_messages_content_blocks(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_anthropic(t, NULL, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_GetArraySize(msgs) == 1);
    cJSON *m0 = cJSON_GetArrayItem(msgs, 0);
    cJSON *role = cJSON_GetObjectItemCaseSensitive(m0, "role");
    ASSERT_TRUE(role && cJSON_IsString(role) && strcmp(role->valuestring, "user") == 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(m0, "content");
    ASSERT_NOT_NULL(content);
    ASSERT_TRUE(cJSON_IsArray(content));
    ASSERT_TRUE(cJSON_GetArraySize(content) == 3);
    cJSON *b0 = cJSON_GetArrayItem(content, 0);
    cJSON *type0 = cJSON_GetObjectItemCaseSensitive(b0, "type");
    ASSERT_TRUE(type0 && cJSON_IsString(type0) && strcmp(type0->valuestring, "text") == 0);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_anthropic_cache_breakpoints(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_anthropic(t, NULL, NULL);
    hpl_adapter_apply_cache_anthropic(msgs, t);
    cJSON *m0 = cJSON_GetArrayItem(msgs, 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(m0, "content");
    cJSON *b0 = cJSON_GetArrayItem(content, 0);
    cJSON *cc0 = cJSON_GetObjectItemCaseSensitive(b0, "cache_control");
    ASSERT_NOT_NULL(cc0);
    cJSON *type0 = cJSON_GetObjectItemCaseSensitive(cc0, "type");
    ASSERT_TRUE(type0 && cJSON_IsString(type0) && strcmp(type0->valuestring, "ephemeral") == 0);
    cJSON *b1 = cJSON_GetArrayItem(content, 1);
    cJSON *cc1 = cJSON_GetObjectItemCaseSensitive(b1, "cache_control");
    ASSERT_NOT_NULL(cc1);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_anthropic_no_cache_on_tier2(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_anthropic(t, NULL, NULL);
    hpl_adapter_apply_cache_anthropic(msgs, t);
    cJSON *m0 = cJSON_GetArrayItem(msgs, 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(m0, "content");
    cJSON *b2 = cJSON_GetArrayItem(content, 2);
    cJSON *cc2 = cJSON_GetObjectItemCaseSensitive(b2, "cache_control");
    ASSERT_NULL(cc2);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_anthropic_tools_format(void) {
    hola_tool_registry_t reg = make_registry(1);
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *tools = hpl_adapter_build_tools_anthropic(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_GetArraySize(tools) == 1);
    cJSON *tool0 = cJSON_GetArrayItem(tools, 0);
    cJSON *name = cJSON_GetObjectItemCaseSensitive(tool0, "name");
    ASSERT_TRUE(name && cJSON_IsString(name) && strcmp(name->valuestring, "tool_0") == 0);
    cJSON *schema = cJSON_GetObjectItemCaseSensitive(tool0, "input_schema");
    ASSERT_NOT_NULL(schema);
    cJSON *params = cJSON_GetObjectItemCaseSensitive(tool0, "parameters");
    ASSERT_NULL(params);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
}

static void test_ollama_messages_single_system(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_ollama(t, NULL, NULL);
    ASSERT_NOT_NULL(msgs);
    ASSERT_TRUE(cJSON_GetArraySize(msgs) == 1);
    cJSON *m0 = cJSON_GetArrayItem(msgs, 0);
    cJSON *role = cJSON_GetObjectItemCaseSensitive(m0, "role");
    ASSERT_TRUE(role && cJSON_IsString(role) && strcmp(role->valuestring, "system") == 0);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(m0, "content");
    ASSERT_TRUE(content && cJSON_IsString(content));
    ASSERT_TRUE(strstr(content->valuestring, "tier zero content") != NULL);
    ASSERT_TRUE(strstr(content->valuestring, "tier one content") != NULL);
    ASSERT_TRUE(strstr(content->valuestring, "tier two content") != NULL);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_ollama_no_cache(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_ollama(t, NULL, NULL);
    char *before = cJSON_PrintUnformatted(msgs);
    hpl_adapter_apply_cache_ollama(msgs, t);
    char *after = cJSON_PrintUnformatted(msgs);
    ASSERT_STR_EQ(before, after);
    free(before);
    free(after);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_ollama_tools_format(void) {
    hola_tool_registry_t reg = make_registry(2);
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *tools = hpl_adapter_build_tools_ollama(t, &reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_GetArraySize(tools) == 2);
    cJSON *tool0 = cJSON_GetArrayItem(tools, 0);
    cJSON *func = cJSON_GetObjectItemCaseSensitive(tool0, "function");
    ASSERT_NOT_NULL(func);
    cJSON *params = cJSON_GetObjectItemCaseSensitive(func, "parameters");
    ASSERT_NOT_NULL(params);
    cJSON_Delete(tools);
    free_tiers(t);
    hola_tool_registry_destroy(&reg);
}

static void test_openai_cache_noop(void) {
    hola_prompt_tiers_t *t = make_tiers();
    cJSON *msgs = hpl_adapter_build_messages_openai(t, NULL, NULL);
    char *before = cJSON_PrintUnformatted(msgs);
    hpl_adapter_apply_cache_openai(msgs, t);
    char *after = cJSON_PrintUnformatted(msgs);
    ASSERT_STR_EQ(before, after);
    free(before);
    free(after);
    cJSON_Delete(msgs);
    free_tiers(t);
}

static void test_vllm_maps_to_openai(void) {
    const hpl_provider_adapter_t *a = hpl_adapter_get(HPL_PROVIDER_VLLM);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_EQ(a->name, "openai");
}

static void test_null_tiers(void) {
    ASSERT_NULL(hpl_adapter_build_messages_openai(NULL, NULL, NULL));
    ASSERT_NULL(hpl_adapter_build_messages_anthropic(NULL, NULL, NULL));
    ASSERT_NULL(hpl_adapter_build_messages_ollama(NULL, NULL, NULL));
    ASSERT_NULL(hpl_adapter_build_tools_openai(NULL, NULL));
    ASSERT_NULL(hpl_adapter_build_tools_anthropic(NULL, NULL));
    ASSERT_NULL(hpl_adapter_build_tools_ollama(NULL, NULL));
}

int main(void) {
    fprintf(stderr, "RUN test_hpl_provider_adapter\n");
    test_adapter_get_openai();
    test_adapter_get_anthropic();
    test_adapter_get_ollama();
    test_adapter_get_unknown();
    test_openai_messages_has_system();
    test_openai_messages_has_user();
    test_openai_messages_includes_history();
    test_openai_messages_empty_history();
    test_openai_tools_format();
    test_openai_tools_empty_registry();
    test_anthropic_messages_content_blocks();
    test_anthropic_cache_breakpoints();
    test_anthropic_no_cache_on_tier2();
    test_anthropic_tools_format();
    test_ollama_messages_single_system();
    test_ollama_no_cache();
    test_ollama_tools_format();
    test_openai_cache_noop();
    test_vllm_maps_to_openai();
    test_null_tiers();
    fprintf(stderr, "  %d checks, %d failures\n", test_count, fail_count);
    if (fail_count > 0) return 1;
    fprintf(stderr, "All HPL provider adapter tests passed.\n");
    return 0;
}
