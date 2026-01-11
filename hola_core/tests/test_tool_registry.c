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

#include "hola/tool_registry.h"
#include "hola/tool.h"
#include "test_framework.h"

#include <string.h>
#include <stdlib.h>

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args,
                                         const char *task_id, void *ud) {
    (void)args; (void)task_id; (void)ud;
    char buf[64];
    snprintf(buf, sizeof(buf), "ran:%s", name);
    return hola_tool_result_new_success(buf);
}

static bool check_true(void) { return true; }

static bool check_false(void) { return false; }

TEST(register_lookup) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t sch = { .name = "echo", .description = "echo tool", .parameters = p };

    hola_tool_registry_register(&reg, "echo", "util", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "🔊", 1024);

    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "echo");
    ASSERT_NOT_NULL(e);
    ASSERT_STREQ(e->name, "echo");
    ASSERT_STREQ(e->toolset, "util");
    ASSERT_TRUE(e->handler == dummy_handler);
    ASSERT_EQ(hola_tool_registry_count(&reg), 1);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(duplicate_registration_preserves_first_tool) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t schema = {
        .name = "echo", .description = "original tool", .parameters = params
    };
    ASSERT_EQ(hola_tool_registry_register(&reg, "echo", "util", &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, NULL, 0), 0);
    const hola_tool_entry_t *original = hola_tool_registry_lookup(&reg, "echo");
    unsigned generation = reg.generation;

    schema.description = "duplicate tool";
    ASSERT_EQ(hola_tool_registry_register(&reg, "echo", "other", &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_HIGH, true, true, true),
        dummy_handler, check_false, true, NULL, 8192), 0);
    ASSERT_EQ(hola_tool_registry_count(&reg), 1);
    ASSERT_EQ(reg.generation, generation);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "echo") == original);
    ASSERT_STREQ(original->toolset, "util");
    ASSERT_EQ(original->metadata.effect, HOLA_TOOL_EFFECT_READ);

    cJSON *tools = hola_tool_registry_build_tools(&reg);
    ASSERT_EQ(cJSON_GetArraySize(tools), 1);
    cJSON *function = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(tools, 0), "function");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(function, "description")->valuestring,
                 "original tool");
    cJSON_Delete(tools);
    const char *enabled[] = {"util", NULL};
    tools = hola_tool_registry_build_tools_filtered(&reg, enabled, NULL);
    ASSERT_EQ(cJSON_GetArraySize(tools), 1);
    cJSON_Delete(tools);

    char *error = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(&reg, "echo", NULL, NULL, NULL, &error);
    ASSERT_NOT_NULL(result);
    ASSERT_NULL(error);
    if (result) ASSERT_STREQ(result->content, "ran:echo");
    hola_tool_result_free(result);
    free(error);

    hola_tool_registry_deregister(&reg, "echo");
    ASSERT_EQ(hola_tool_registry_count(&reg), 0);
    ASSERT_EQ(hola_tool_registry_register(&reg, "echo", "replacement", &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, NULL, 0), 0);
    ASSERT_STREQ(hola_tool_registry_lookup(&reg, "echo")->toolset, "replacement");
    cJSON_Delete(params);
    hola_tool_registry_destroy(&reg);
}

TEST(dispatch) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"string\"}}}");
    hola_tool_schema_t sch = { .name = "echo", .description = "echo", .parameters = p };
    hola_tool_registry_register(&reg, "echo", "util", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "🔊", 0);

    cJSON *args = cJSON_Parse("{\"x\":\"hi\"}");
    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "echo", args, "t1", NULL, &err);
    ASSERT_NOT_NULL(res);
    ASSERT_STREQ(res->content, "ran:echo");
    ASSERT_NULL(err);
    hola_tool_result_free(res);
    cJSON_Delete(args);

    res = hola_tool_registry_dispatch(&reg, "nope", NULL, NULL, NULL, &err);
    ASSERT_NULL(res);
    ASSERT_NOT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(unavailable) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{}");
    hola_tool_schema_t sch = { .name = "off", .description = "off", .parameters = p };
    hola_tool_registry_register(&reg, "off", "util", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_false, false, "🚫", 0);

    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "off", NULL, NULL, NULL, &err);
    ASSERT_NULL(res);
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(strstr(err, "unavailable") != NULL);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(snapshot_deregister) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p1 = cJSON_Parse("{}");
    cJSON *p2 = cJSON_Parse("{}");
    hola_tool_schema_t s1 = { .name="a", .description="a", .parameters=p1 };
    hola_tool_schema_t s2 = { .name="b", .description="b", .parameters=p2 };
    hola_tool_registry_register(&reg, "a", NULL, &s1,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, NULL, 0);
    hola_tool_registry_register(&reg, "b", NULL, &s2,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, NULL, 0);

    ASSERT_EQ(hola_tool_registry_count(&reg), 2);

    hola_tool_registry_deregister(&reg, "a");
    ASSERT_EQ(hola_tool_registry_count(&reg), 1);

    size_t n = 0;
    hola_tool_entry_t **snap = hola_tool_registry_snapshot(&reg, &n);
    ASSERT_EQ(n, 1);
    ASSERT_STREQ(snap[0]->name, "b");
    hola_tool_registry_snapshot_free(snap);

    cJSON_Delete(p1);
    cJSON_Delete(p2);
    hola_tool_registry_destroy(&reg);
}

TEST(build_tools_json) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t sch = { .name = "calc", .description = "math", .parameters = p };
    hola_tool_registry_register(&reg, "calc", "math", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "🧮", 0);

    cJSON *tools = hola_tool_registry_build_tools(&reg);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_IsArray(tools));
    ASSERT_EQ(cJSON_GetArraySize(tools), 1);
    cJSON *first = cJSON_GetArrayItem(tools, 0);
    ASSERT_NOT_NULL(first);
    cJSON *func = cJSON_GetObjectItemCaseSensitive(first, "function");
    ASSERT_NOT_NULL(func);
    cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
    ASSERT_STREQ(name ? name->valuestring : "", "calc");

    cJSON_Delete(tools);
    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

static bool json_has_null(const cJSON *n, const char *key) {
    if (cJSON_IsNull(n) && !(key && (!strcmp(key, "default") || !strcmp(key, "const"))))
        return true;
    for (const cJSON *c = (cJSON_IsObject(n) || cJSON_IsArray(n)) ? n->child : NULL; c; c = c->next)
        if (json_has_null(c, c->string)) return true;
    return false;
}

TEST(null_schema_members_are_stripped) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const char *shapes[] = {
        "{\"type\":\"object\",\"properties\":null,\"required\":null}",
        "{\"type\":\"object\",\"properties\":{\"a\":{\"type\":\"string\",\"items\":null,\"default\":null}}}",
        "{}",
        NULL,
    };
    char name[16];
    for (int i = 0; i < 4; i++) {
        cJSON *params = shapes[i] ? cJSON_Parse(shapes[i]) : cJSON_CreateNull();
        snprintf(name, sizeof(name), "tool_%d", i);
        hola_tool_schema_t schema = { .name = name, .description = "d", .parameters = params };
        ASSERT_EQ(hola_tool_registry_register(&reg, name, "t", &schema,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            dummy_handler, check_true, false, "x", 0), 0);
        cJSON_Delete(params);
    }
    cJSON *tools = hola_tool_registry_build_tools(&reg);
    ASSERT_EQ(cJSON_GetArraySize(tools), 4);
    cJSON *t;
    cJSON_ArrayForEach(t, tools) {
        cJSON *p = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(t, "function"), "parameters");
        ASSERT_TRUE(cJSON_IsObject(p));
        cJSON *type = cJSON_GetObjectItemCaseSensitive(p, "type");
        ASSERT_TRUE(cJSON_IsString(type) && strcmp(type->valuestring, "object") == 0);
        ASSERT_TRUE(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(p, "properties")));
        ASSERT_FALSE(json_has_null(p, NULL) && !cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(p, "properties"), "a"));
    }

    cJSON *t1 = NULL;
    cJSON_ArrayForEach(t, tools) {
        cJSON *nm = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(t, "function"), "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, "tool_1") == 0) t1 = t;
    }
    ASSERT_NOT_NULL(t1);
    cJSON *a = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(t1, "function"), "parameters"),
        "properties"), "a");
    ASSERT_TRUE(cJSON_GetObjectItemCaseSensitive(a, "items") == NULL);
    ASSERT_TRUE(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(a, "default")));
    cJSON_Delete(tools);
    hola_tool_registry_destroy(&reg);
}

TEST(metadata_stores_values) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t sch = { .name = "edit", .description = "edit", .parameters = p };
    hola_tool_registry_register(&reg, "edit", "edit", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE,
                        HOLA_TOOL_RISK_MEDIUM,
                        true, true, true),
        dummy_handler, check_true, false, "✏️", 0);

    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "edit");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_PROJECT_WRITE);
    ASSERT_EQ(e->metadata.risk, HOLA_TOOL_RISK_MEDIUM);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_TRUE(e->metadata.counts_as_completion);
    ASSERT_TRUE(e->metadata.requires_verification);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(register_without_metadata_fails) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t sch = { .name = "noop", .description = "noop", .parameters = p };

    unsigned gen_before = reg.generation;
    int rc = hola_tool_registry_register(&reg, "noop", "test", &sch,
                                          NULL, dummy_handler, check_true,
                                          false, "🔧", 0);
    ASSERT_EQ(rc, -1);
    ASSERT_EQ(hola_tool_registry_count(&reg), 0);
    ASSERT_EQ(reg.generation, gen_before);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(registration_success_increments_generation) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\"}");
    hola_tool_schema_t sch = { .name = "calc", .description = "calc", .parameters = p };

    unsigned gen_before = reg.generation;
    int rc = hola_tool_registry_register(&reg, "calc", "math", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "🧮", 0);
    ASSERT_EQ(rc, 0);
    ASSERT_EQ(hola_tool_registry_count(&reg), 1);
    ASSERT_EQ(reg.generation, gen_before + 1);

    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "calc");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(result_failure_heuristic) {
    ASSERT_TRUE(hola_tool_result_appears_failed(NULL));
    ASSERT_TRUE(hola_tool_result_appears_failed("Tool call invalid: missing x"));
    ASSERT_TRUE(hola_tool_result_appears_failed("Error: cannot read file"));
    ASSERT_TRUE(hola_tool_result_appears_failed("MCP error: server disconnected"));
    ASSERT_TRUE(hola_tool_result_appears_failed("Failed to update src/main.c: permission denied"));

    ASSERT_FALSE(hola_tool_result_appears_failed("Successfully updated src/main.c"));
    ASSERT_FALSE(hola_tool_result_appears_failed("Patch applied successfully"));
    ASSERT_FALSE(hola_tool_result_appears_failed("File updated (no project root; snapshot skipped)."));
    ASSERT_FALSE(hola_tool_result_appears_failed("Directory listing for ."));
}

static void register_edit_file_and_search_replace(hola_tool_registry_t *reg,
                                                   cJSON **out_edit_p, cJSON **out_sr_p) {
    cJSON *edit_p = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"old_string\":{\"type\":\"string\"},"
        "\"new_string\":{\"type\":\"string\"}},"
        "\"required\":[\"path\",\"old_string\",\"new_string\"]}");
    hola_tool_schema_t edit_sch = { .name = "edit_file", .description = "edit", .parameters = edit_p };
    hola_tool_registry_register(reg, "edit_file", "edit", &edit_sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        dummy_handler, check_true, false, "✏️", 0);

    cJSON *sr_p = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"search\":{\"type\":\"string\"},"
        "\"replace\":{\"type\":\"string\"}},"
        "\"required\":[\"path\",\"search\",\"replace\"]}");
    hola_tool_schema_t sr_sch = { .name = "search_replace", .description = "search_replace", .parameters = sr_p };
    hola_tool_registry_register(reg, "search_replace", "edit", &sr_sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        dummy_handler, check_true, false, "✏️", 0);

    *out_edit_p = edit_p;
    *out_sr_p = sr_p;
}

TEST(validate_args_accepts_search_replace_alias_for_edit_file) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *edit_p, *sr_p;
    register_edit_file_and_search_replace(&reg, &edit_p, &sr_p);

    cJSON *args = cJSON_Parse(
        "{\"path\":\"f.c\",\"search\":\"old\",\"replace\":\"new\"}");
    char *err = hola_tool_registry_validate_args(&reg, "edit_file", args);
    ASSERT_NULL(err);
    free(err);
    cJSON_Delete(args);

    cJSON_Delete(edit_p);
    cJSON_Delete(sr_p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_args_accepts_old_new_string_alias_for_search_replace) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *edit_p, *sr_p;
    register_edit_file_and_search_replace(&reg, &edit_p, &sr_p);

    cJSON *args = cJSON_Parse(
        "{\"path\":\"f.c\",\"old_string\":\"old\",\"new_string\":\"new\"}");
    char *err = hola_tool_registry_validate_args(&reg, "search_replace", args);
    ASSERT_NULL(err);
    free(err);
    cJSON_Delete(args);

    cJSON_Delete(edit_p);
    cJSON_Delete(sr_p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_args_reports_all_missing_params_at_once) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *edit_p, *sr_p;
    register_edit_file_and_search_replace(&reg, &edit_p, &sr_p);

    cJSON *args = cJSON_Parse("{\"path\":\"f.c\"}");
    char *err = hola_tool_registry_validate_args(&reg, "edit_file", args);
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(strstr(err, "old_string") != NULL);
    ASSERT_TRUE(strstr(err, "new_string") != NULL);

    ASSERT_TRUE(strstr(err, "search") != NULL);

    free(err);
    cJSON_Delete(args);

    cJSON_Delete(edit_p);
    cJSON_Delete(sr_p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_args_example_call_for_search_replace) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *edit_p, *sr_p;
    register_edit_file_and_search_replace(&reg, &edit_p, &sr_p);

    cJSON *args = cJSON_Parse("{\"path\":\"f.c\"}");
    char *err = hola_tool_registry_validate_args(&reg, "search_replace", args);
    ASSERT_NOT_NULL(err);
    free(err);
    cJSON_Delete(args);

    cJSON_Delete(edit_p);
    cJSON_Delete(sr_p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_args_no_alias_for_unrelated_tool) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},"
        "\"required\":[\"path\"]}");
    hola_tool_schema_t sch = { .name = "read_file", .description = "read", .parameters = p };
    hola_tool_registry_register(&reg, "read_file", "fs", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "📖", 0);

    cJSON *args = cJSON_Parse("{}");
    char *err = hola_tool_registry_validate_args(&reg, "read_file", args);
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(strstr(err, "path") != NULL);
    free(err);
    cJSON_Delete(args);
    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

static bool contains(const char *s, const char *sub) {
    return s && strstr(s, sub) != NULL;
}

static cJSON *register_schema_tool(hola_tool_registry_t *reg, char *name,
                                   const char *toolset, const char *schema_json) {
    cJSON *p = cJSON_Parse(schema_json);
    hola_tool_schema_t sch = { .name = name, .description = name, .parameters = p };
    hola_tool_registry_register(reg, name, toolset, &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "📖", 0);
    return p;
}

static char *validate_call(hola_tool_registry_t *reg, const char *name,
                           const char *args_json) {
    cJSON *args = cJSON_Parse(args_json);
    char *err = hola_tool_registry_validate_args(reg, name, args);
    cJSON_Delete(args);
    return err;
}

#define MCP_DEMO_SCHEMA \
    "{\"type\":\"object\",\"properties\":{" \
    "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":10}," \
    "\"side\":{\"enum\":[\"BUY\",\"SELL\"]}," \
    "\"note\":{\"type\":\"string\"}}}"

TEST(validate_mcp_rejects_string_for_integer) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order", "{\"limit\":\"5\"}");
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(contains(err, "parameter 'limit' must be integer (got string \"5\")"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_accepts_integer_valued_float_for_integer) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order", "{\"limit\":5.0}");
    ASSERT_NULL(err);
    free(err);

    err = validate_call(&reg, "mcp_demo_order", "{\"limit\":5.5}");
    ASSERT_TRUE(contains(err, "parameter 'limit' must be integer"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_rejects_enum_violation_listing_allowed_values) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order", "{\"side\":\"buy\"}");
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(contains(err, "parameter 'side' must be one of \"BUY\", \"SELL\" (got \"buy\")"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_rejects_minimum_and_maximum_violations) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order", "{\"limit\":0}");
    ASSERT_TRUE(contains(err, "parameter 'limit' must be >= 1 (got 0)"));
    free(err);

    err = validate_call(&reg, "mcp_demo_order", "{\"limit\":11}");
    ASSERT_TRUE(contains(err, "parameter 'limit' must be <= 10 (got 11)"));
    free(err);

    err = validate_call(&reg, "mcp_demo_order", "{\"limit\":10}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_rejects_unknown_key_when_additional_properties_false) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_closed", "mcp:demo",
        "{\"type\":\"object\",\"additionalProperties\":false,"
        "\"properties\":{\"limit\":{\"type\":\"integer\"}}}");

    char *err = validate_call(&reg, "mcp_demo_closed", "{\"limit\":1,\"bogus\":2}");
    ASSERT_TRUE(contains(err, "parameter 'bogus' is not in the tool's schema"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_accepts_unknown_key_when_additional_properties_absent) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order", "{\"limit\":1,\"bogus\":2}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_accepts_unknown_constructs_and_type_lists) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_any", "mcp:demo",
        "{\"type\":\"object\",\"properties\":{"
        "\"either\":{\"oneOf\":[{\"type\":\"string\"},{\"type\":\"integer\"}]},"
        "\"maybe\":{\"type\":[\"string\",\"null\"]},"
        "\"untyped\":{\"description\":\"anything\"}}}");

    char *err = validate_call(&reg, "mcp_demo_any",
        "{\"either\":\"x\",\"maybe\":\"x\",\"untyped\":[1,2]}");
    ASSERT_NULL(err);
    free(err);

    err = validate_call(&reg, "mcp_demo_any", "{\"maybe\":5}");
    ASSERT_TRUE(contains(err, "parameter 'maybe' must be one of [\"string\",\"null\"]"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_reports_all_violations_in_one_message) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order",
        "{\"limit\":\"5\",\"side\":\"buy\"}");
    ASSERT_TRUE(contains(err, "parameter 'limit' must be integer (got string \"5\")"));
    ASSERT_TRUE(contains(err, "parameter 'side' must be one of \"BUY\", \"SELL\" (got \"buy\")"));

    ASSERT_TRUE(contains(err, "Parameter schema: {\"limit\":"));
    ASSERT_TRUE(contains(err, "\"side\":{\"enum\""));
    ASSERT_FALSE(contains(err, "\"note\""));
    ASSERT_TRUE(contains(err, "Fix these values and call the tool again."));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_valid_call_returns_null) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_order", "mcp:demo", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "mcp_demo_order",
        "{\"limit\":3,\"side\":\"SELL\",\"note\":\"ok\"}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

#define MCP_ANYOF_SCHEMA(BRANCHES) \
    "{\"type\":\"object\",\"properties\":{\"p\":{\"anyOf\":[" BRANCHES "]}}}"

TEST(validate_mcp_anyof_integer_or_null) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_anyof", "mcp:demo",
        MCP_ANYOF_SCHEMA("{\"type\":\"integer\"},{\"type\":\"null\"}"));

    char *err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":5}");
    ASSERT_NULL(err);
    free(err);

    err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":\"5\"}");
    ASSERT_NOT_NULL(err);
    ASSERT_TRUE(contains(err, "parameter 'p' must match one of: integer | null"));
    ASSERT_TRUE(contains(err, "(got string \"5\")"));
    free(err);

    err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":null}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_anyof_string_or_null) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_anyof", "mcp:demo",
        MCP_ANYOF_SCHEMA("{\"type\":\"string\"},{\"type\":\"null\"}"));

    char *err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":42}");
    ASSERT_TRUE(contains(err, "parameter 'p' must match one of: string | null (got number 42)"));
    free(err);

    err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":\"BTC\"}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_anyof_enum_branch_lists_enum_values) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_anyof", "mcp:demo",
        MCP_ANYOF_SCHEMA("{\"enum\":[\"A\",\"B\"],\"type\":\"string\"},{\"type\":\"null\"}"));

    char *err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":\"C\"}");
    ASSERT_TRUE(contains(err, "parameter 'p' must match one of: [\"A\",\"B\"] | null (got string \"C\")"));
    free(err);

    err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":\"A\"}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_anyof_with_opaque_branch_accepts_anything) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_anyof", "mcp:demo",
        MCP_ANYOF_SCHEMA("{\"$ref\":\"#/$defs/thing\"},{\"type\":\"integer\"}"));

    char *err = validate_call(&reg, "mcp_demo_anyof", "{\"p\":\"anything\"}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_oneof_behaves_like_anyof) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "mcp_demo_oneof", "mcp:demo",
        "{\"type\":\"object\",\"properties\":{\"p\":{\"oneOf\":["
        "{\"type\":\"string\"},{\"type\":\"integer\"}]}}}");

    char *err = validate_call(&reg, "mcp_demo_oneof", "{\"p\":\"x\"}");
    ASSERT_NULL(err);
    free(err);

    err = validate_call(&reg, "mcp_demo_oneof", "{\"p\":7}");
    ASSERT_NULL(err);
    free(err);

    err = validate_call(&reg, "mcp_demo_oneof", "{\"p\":true}");
    ASSERT_TRUE(contains(err, "parameter 'p' must match one of: string | integer (got boolean true)"));
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_non_mcp_tool_ignores_anyof) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "anyof_local", "trading",
        MCP_ANYOF_SCHEMA("{\"type\":\"integer\"},{\"type\":\"null\"}"));

    char *err = validate_call(&reg, "anyof_local", "{\"p\":\"5\"}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_mcp_binance_anyof_shapes) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    static struct {
        char *name;
        const char *branches;
        const char *good;
        const char *bad;
        const char *bad_msg;
    } shapes[] = {
        { "mcp_binance_str", "{\"type\":\"string\"},{\"type\":\"null\"}",
          "{\"p\":\"BTCUSDT\"}", "{\"p\":5}", "string | null" },
        { "mcp_binance_int", "{\"type\":\"integer\"},{\"type\":\"null\"}",
          "{\"p\":5}", "{\"p\":\"5\"}", "integer | null" },
        { "mcp_binance_bool", "{\"type\":\"boolean\"},{\"type\":\"null\"}",
          "{\"p\":true}", "{\"p\":\"yes\"}", "boolean | null" },
        { "mcp_binance_obj",
          "{\"type\":\"object\",\"additionalProperties\":true},{\"type\":\"null\"}",
          "{\"p\":{\"a\":1}}", "{\"p\":\"x\"}", "object | null" },
        { "mcp_binance_arr",
          "{\"type\":\"array\",\"items\":{\"type\":\"string\"}},{\"type\":\"null\"}",
          "{\"p\":[\"a\"]}", "{\"p\":\"a\"}", "array | null" },
    };
    cJSON *parsed[5];
    for (size_t i = 0; i < 5; i++) {
        char schema[512];
        snprintf(schema, sizeof schema,
                 "{\"type\":\"object\",\"properties\":{\"p\":{\"anyOf\":[%s]}}}",
                 shapes[i].branches);
        parsed[i] = register_schema_tool(&reg, shapes[i].name, "mcp:binance", schema);
    }
    for (size_t i = 0; i < 5; i++) {
        char *err = validate_call(&reg, shapes[i].name, shapes[i].good);
        ASSERT_NULL(err);
        free(err);

        err = validate_call(&reg, shapes[i].name, shapes[i].bad);
        ASSERT_NOT_NULL(err);
        ASSERT_TRUE(contains(err, shapes[i].bad_msg));
        free(err);
    }
    for (size_t i = 0; i < 5; i++) cJSON_Delete(parsed[i]);
    hola_tool_registry_destroy(&reg);
}

TEST(validate_non_mcp_tool_ignores_type_and_enum_violations) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *p = register_schema_tool(&reg, "order_local", "trading", MCP_DEMO_SCHEMA);

    char *err = validate_call(&reg, "order_local",
        "{\"limit\":\"5\",\"side\":\"buy\",\"bogus\":1}");
    ASSERT_NULL(err);
    free(err);

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(validate_mcp_rejects_string_for_integer);
    RUN_TEST(validate_mcp_accepts_integer_valued_float_for_integer);
    RUN_TEST(validate_mcp_rejects_enum_violation_listing_allowed_values);
    RUN_TEST(validate_mcp_rejects_minimum_and_maximum_violations);
    RUN_TEST(validate_mcp_rejects_unknown_key_when_additional_properties_false);
    RUN_TEST(validate_mcp_accepts_unknown_key_when_additional_properties_absent);
    RUN_TEST(validate_mcp_accepts_unknown_constructs_and_type_lists);
    RUN_TEST(validate_mcp_reports_all_violations_in_one_message);
    RUN_TEST(validate_mcp_valid_call_returns_null);
    RUN_TEST(validate_mcp_anyof_integer_or_null);
    RUN_TEST(validate_mcp_anyof_string_or_null);
    RUN_TEST(validate_mcp_anyof_enum_branch_lists_enum_values);
    RUN_TEST(validate_mcp_anyof_with_opaque_branch_accepts_anything);
    RUN_TEST(validate_mcp_oneof_behaves_like_anyof);
    RUN_TEST(validate_non_mcp_tool_ignores_anyof);
    RUN_TEST(validate_mcp_binance_anyof_shapes);
    RUN_TEST(validate_non_mcp_tool_ignores_type_and_enum_violations);
    RUN_TEST(duplicate_registration_preserves_first_tool);
    RUN_TEST(register_lookup);
    RUN_TEST(dispatch);
    RUN_TEST(unavailable);
    RUN_TEST(snapshot_deregister);
    RUN_TEST(build_tools_json);
    RUN_TEST(metadata_stores_values);
    RUN_TEST(null_schema_members_are_stripped);
    RUN_TEST(register_without_metadata_fails);
    RUN_TEST(registration_success_increments_generation);
    RUN_TEST(result_failure_heuristic);
    RUN_TEST(validate_args_accepts_search_replace_alias_for_edit_file);
    RUN_TEST(validate_args_accepts_old_new_string_alias_for_search_replace);
    RUN_TEST(validate_args_reports_all_missing_params_at_once);
    RUN_TEST(validate_args_example_call_for_search_replace);
    RUN_TEST(validate_args_no_alias_for_unrelated_tool);
    return REPORT();
}
