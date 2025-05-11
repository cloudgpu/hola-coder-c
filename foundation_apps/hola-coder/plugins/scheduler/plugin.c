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

static hola_tool_result_t *tool_schedule_next_check(const char *name, const cJSON *args,
                                                     const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const cJSON *secj = cJSON_GetObjectItemCaseSensitive(args, "seconds");
    if (!cJSON_IsNumber(secj)) {
        return hola_tool_result_new_error(
            "Error: schedule_next_check requires a numeric 'seconds'", 0);
    }
    int seconds = (int)secj->valuedouble;
    if (seconds < 15) seconds = 15;
    if (seconds > 3600) seconds = 3600;
    const cJSON *reasonj = cJSON_GetObjectItemCaseSensitive(args, "reason");
    const char *reason = cJSON_IsString(reasonj) ? reasonj->valuestring : "";

    cJSON *out = cJSON_CreateObject();
    cJSON_AddNumberToObject(out, "seconds", seconds);
    cJSON_AddStringToObject(out, "reason", reason);
    char *text = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    hola_tool_result_t *res = hola_tool_result_new_success(text);
    free(text);
    return res;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "scheduler";
    out_desc->version = "0.1.0";
    out_desc->description = "Lets the agent set its own next check-in time under --auto-resume";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    const char *active = getenv("HOLA_AUTO_RESUME");
    if (!active || strcmp(active, "1") != 0) return 0;

    cJSON *params = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"seconds\":{\"type\":\"integer\",\"description\":"
          "\"How long until the next check makes sense, 15-3600. Clamped either way - "
          "use a short value near a threshold (a stop-loss, a deploy finishing), a long "
          "one when genuinely nothing is expected to change soon.\"},"
        "\"reason\":{\"type\":\"string\",\"description\":\"One line: why this interval\"}"
        "},\"required\":[\"seconds\"]}");
    if (!params) return -1;
    hola_tool_schema_t schema = {
        .name = "schedule_next_check",
        .description =
            "Call this in a turn where there is nothing further to do right now, to set how "
            "long until the next automatic check-in - instead of the fixed --auto-resume "
            "interval applying uniformly. Takes effect for the next wait only; call it again "
            "each time you want to keep steering your own cadence, since a stale interval from "
            "several checks ago shouldn't keep governing a situation that may have changed. "
            "This does not schedule any action by itself - it only changes how long hola-coder "
            "waits before sending you its next auto-resume prompt.",
        .parameters = params
    };

    hola_tool_metadata_t meta =
        HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN, HOLA_TOOL_RISK_LOW, false, true, false);
    int rc = hola_tool_registry_register(registry, "schedule_next_check", "scheduler", &schema,
                                          &meta, tool_schedule_next_check, check_always, false,
                                          "\xe2\x8f\xb0", 0);
    cJSON_Delete(params);
    return rc == 0 ? 0 : -1;
}
