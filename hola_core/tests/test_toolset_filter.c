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

#include "test_framework.h"
#include "hola/hola.h"
#include <stdlib.h>
#include <string.h>

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args, const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success("ok");
}

static bool check_true(void) { return true; }

static void register_tool(hola_tool_registry_t *reg, const char *name, const char *toolset) {
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t schema = {
        .name = (char *)name,
        .description = "test tool",
        .parameters = params
    };
    hola_tool_registry_register(reg, name, toolset, &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        dummy_handler, check_true, false, "🔧", 0);
    cJSON_Delete(params);
}

TEST(build_tools_includes_toolset) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "fs");
    register_tool(&reg, "run_command", "exec");

    cJSON *arr = hola_tool_registry_build_tools(&reg);
    ASSERT_NOT_NULL(arr);
    ASSERT_EQ(cJSON_GetArraySize(arr), 2);

    cJSON *item = cJSON_GetArrayItem(arr, 0);
    cJSON *ts = cJSON_GetObjectItemCaseSensitive(item, "x-toolset");
    ASSERT_TRUE(cJSON_IsString(ts));
    ASSERT_TRUE(strcmp(ts->valuestring, "fs") == 0 || strcmp(ts->valuestring, "exec") == 0);

    cJSON_Delete(arr);
    hola_tool_registry_destroy(&reg);
}

TEST(filter_disabled_toolset) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "fs");
    register_tool(&reg, "run_command", "exec");

    const char *disabled[] = {"exec", NULL};
    cJSON *arr = hola_tool_registry_build_tools_filtered(&reg, NULL, disabled);
    ASSERT_NOT_NULL(arr);
    ASSERT_EQ(cJSON_GetArraySize(arr), 1);

    cJSON *func = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(arr, 0), "function");
    cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
    ASSERT_STREQ(name->valuestring, "read_file");

    cJSON_Delete(arr);
    hola_tool_registry_destroy(&reg);
}

TEST(filter_enabled_toolset) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "read_file", "fs");
    register_tool(&reg, "run_command", "exec");
    register_tool(&reg, "git_status", "git");

    const char *enabled[] = {"fs", "git", NULL};
    cJSON *arr = hola_tool_registry_build_tools_filtered(&reg, enabled, NULL);
    ASSERT_NOT_NULL(arr);
    ASSERT_EQ(cJSON_GetArraySize(arr), 2);

    cJSON_Delete(arr);
    hola_tool_registry_destroy(&reg);
}

TEST(filter_shell_persona_toolset) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "list_dir", "fs");
    register_tool(&reg, "read_file", "fs");
    register_tool(&reg, "search_code", "search");
    register_tool(&reg, "run_command", "exec");
    register_tool(&reg, "git_status", "git");
    register_tool(&reg, "write_file", "edit");
    register_tool(&reg, "create_plan", "plan");
    register_tool(&reg, "list_snapshots", "snapshots");

    const char *disabled[] = {"edit", "snapshots", "plan", NULL};
    cJSON *arr = hola_tool_registry_build_tools_filtered(&reg, NULL, disabled);
    ASSERT_NOT_NULL(arr);
    ASSERT_EQ(cJSON_GetArraySize(arr), 5);

    cJSON_Delete(arr);
    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(build_tools_includes_toolset);
    RUN_TEST(filter_disabled_toolset);
    RUN_TEST(filter_enabled_toolset);
    RUN_TEST(filter_shell_persona_toolset);
    return REPORT();
}
