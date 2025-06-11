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

#include <stdlib.h>
#include <string.h>

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)args;
    (void)task_id;
    (void)userdata;
    char buf[256];
    snprintf(buf, sizeof(buf), "ran:%s", name);
    return hola_tool_result_new_success(buf);
}

static bool check_true(void) { return true; }

static void register_tool(hola_tool_registry_t *reg, const char *name) {
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t schema = {
        .name = (char *)name,
        .description = "test tool",
        .parameters = params
    };
    int rc = hola_tool_registry_register(
        reg, name, "mcp:binance_usdm", &schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW,
                        false, false, false),
        dummy_handler, check_true, false, NULL, 0);
    ASSERT_EQ(rc, 0);
    cJSON_Delete(params);
}

TEST(provider_namespaces_resolve_to_canonical_tool) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const char *canonical = "mcp_binance_usdm_ticker_24h";
    register_tool(&reg, canonical);

    const hola_tool_entry_t *expected = hola_tool_registry_lookup(&reg, canonical);
    ASSERT_NOT_NULL(expected);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "default.mcp_binance_usdm_ticker_24h") == expected);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "functions.mcp_binance_usdm_ticker_24h") == expected);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "function.mcp_binance_usdm_ticker_24h") == expected);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "tools.mcp_binance_usdm_ticker_24h") == expected);
    ASSERT_TRUE(hola_tool_registry_lookup(&reg, "tool.mcp_binance_usdm_ticker_24h") == expected);

    ASSERT_NULL(hola_tool_registry_lookup(&reg, "other.mcp_binance_usdm_ticker_24h"));
    ASSERT_NULL(hola_tool_registry_lookup(&reg, "default.not_a_real_tool"));

    hola_tool_registry_destroy(&reg);
}

TEST(decorated_dispatch_calls_handler_with_canonical_name) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const char *canonical = "mcp_binance_usdm_ticker_price";
    register_tool(&reg, canonical);

    cJSON *args = cJSON_CreateObject();
    char *error = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(
        &reg, "default.mcp_binance_usdm_ticker_price", args,
        "task-1", NULL, &error);

    ASSERT_NOT_NULL(result);
    ASSERT_NULL(error);
    if (result) ASSERT_STREQ(result->content, "ran:mcp_binance_usdm_ticker_price");

    hola_tool_result_free(result);
    free(error);
    cJSON_Delete(args);
    hola_tool_registry_destroy(&reg);
}

TEST(exact_registered_name_wins_over_namespace_fallback) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_tool(&reg, "echo");
    register_tool(&reg, "default.echo");

    const hola_tool_entry_t *literal = hola_tool_registry_lookup(&reg, "default.echo");
    ASSERT_NOT_NULL(literal);
    if (literal) ASSERT_STREQ(literal->name, "default.echo");

    cJSON *args = cJSON_CreateObject();
    char *error = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(
        &reg, "default.echo", args, "task-2", NULL, &error);
    ASSERT_NOT_NULL(result);
    ASSERT_NULL(error);
    if (result) ASSERT_STREQ(result->content, "ran:default.echo");

    hola_tool_result_free(result);
    free(error);
    cJSON_Delete(args);
    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(provider_namespaces_resolve_to_canonical_tool);
    RUN_TEST(decorated_dispatch_calls_handler_with_canonical_name);
    RUN_TEST(exact_registered_name_wins_over_namespace_fallback);
    return REPORT();
}
