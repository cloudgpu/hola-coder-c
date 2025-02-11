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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool check_always(void) { return true; }

static hola_tool_result_t *tool_test_ping(const char *name, const cJSON *args,
                                           const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success("pong");
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;

    out_desc->name = "test-minimal";
    out_desc->version = "0.0.1";
    out_desc->description = "Unit test plugin";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    if (!params) return -1;

    hola_tool_schema_t schema = {
        .name = (char*)"ping",
        .description = (char*)"Test ping tool from plugin",
        .parameters = params
    };

    int rc = hola_tool_registry_register(registry, "ping", "test", &schema,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
                                tool_test_ping, check_always, false, "🧪", 256);

    cJSON_Delete(params);
    return rc == 0 ? 0 : -1;
}
