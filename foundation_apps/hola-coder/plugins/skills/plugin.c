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

#define META_SKILL_READ \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false)

#define META_SKILL_WRITE \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_SKILL_WRITE, HOLA_TOOL_RISK_LOW, true, true, false)

static hola_skills_t *get_skills(void *userdata) {
    hola_agent_t *agent = (hola_agent_t *)userdata;
    const hola_agent_config_t *cfg = hola_agent_config(agent);
    return cfg ? cfg->skills : NULL;
}

static hola_tool_result_t *tool_skills_list(const char *name,
                                            const cJSON *args,
                                            const char *task_id,
                                            void *userdata) {
    (void)name; (void)args; (void)task_id;
    hola_skills_t *skills = get_skills(userdata);
    if (!skills) return hola_tool_result_new_error("Error: skill system not initialized", 0);
    char *md = hola_skills_list_markdown(skills);
    if (!md) return hola_tool_result_new_success("No skills available.");
    hola_tool_result_t *res = hola_tool_result_new_success(md);
    free(md);
    return res;
}

static hola_tool_result_t *tool_skill_view(const char *name,
                                           const cJSON *args,
                                           const char *task_id,
                                           void *userdata) {
    (void)name; (void)task_id;
    hola_skills_t *skills = get_skills(userdata);
    if (!skills) return hola_tool_result_new_error("Error: skill system not initialized", 0);

    const cJSON *nj = cJSON_GetObjectItemCaseSensitive(args, "name");
    if (!cJSON_IsString(nj) || !nj->valuestring || !*nj->valuestring)
        return hola_tool_result_new_error("Error: name is required", 0);

    const hola_skill_t *skill = hola_skills_find(skills, nj->valuestring);
    if (!skill) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Error: skill '%s' not found", nj->valuestring);
        return hola_tool_result_new_error(msg, 0);
    }

    if (hola_skill_activate(skills, nj->valuestring) != 0)
        return hola_tool_result_new_error("Error: failed to activate skill", 0);

    const char *prompt = hola_skill_prompt(skill);
    return hola_tool_result_new_success(prompt ? prompt : "");
}

static hola_tool_result_t *tool_skill_manage(const char *name,
                                             const cJSON *args,
                                             const char *task_id,
                                             void *userdata) {
    (void)name; (void)task_id;
    hola_skills_t *skills = get_skills(userdata);

    const cJSON *nj = cJSON_GetObjectItemCaseSensitive(args, "name");
    const cJSON *pj = cJSON_GetObjectItemCaseSensitive(args, "prompt");
    const cJSON *mj = cJSON_GetObjectItemCaseSensitive(args, "meta_json");

    if (!cJSON_IsString(nj) || !nj->valuestring || !*nj->valuestring)
        return hola_tool_result_new_error("Error: name is required", 0);
    if (!cJSON_IsString(pj) || !pj->valuestring)
        return hola_tool_result_new_error("Error: prompt is required", 0);

    const char *meta = cJSON_IsString(mj) ? mj->valuestring : NULL;

    char *default_dir = hola_skills_default_dir();
    const char *dir = default_dir ? default_dir : ".";

    int rc = hola_skills_save(dir, nj->valuestring, pj->valuestring, meta);
    free(default_dir);

    if (rc != 0) return hola_tool_result_new_error("Error: failed to save skill", 0);

    if (skills) hola_skills_load_directory(skills, dir);

    char msg[256];
    snprintf(msg, sizeof(msg), "Skill '%s' saved.", nj->valuestring);
    return hola_tool_result_new_success(msg);
}

static int reg(const char *name, const char *toolset, const char *desc,
               const char *params_json, hola_tool_metadata_t meta,
               hola_tool_handler_fn handler, hola_tool_registry_t *registry) {
    cJSON *params = cJSON_Parse(params_json);
    if (!params) {
        fprintf(stderr, "Warning: bad schema for tool %s\n", name);
        return -1;
    }
    hola_tool_schema_t schema = {
        .name = (char *)name,
        .description = (char *)desc,
        .parameters = params
    };
    int rc = hola_tool_registry_register(registry, name, toolset, &schema, &meta, handler, check_always, false, "🧠", 0);
    cJSON_Delete(params);
    return rc;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "skills";
    out_desc->version = "0.1.0";
    out_desc->description = "Skill management tools for loading, listing, and saving reusable instructions";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    int rc = 0;
    rc |= reg("skills_list", "skills",
        "List all available skills",
        "{\"type\":\"object\",\"properties\":{},\"required\":[]}",
        META_SKILL_READ, tool_skills_list, registry);

    rc |= reg("skill_view", "skills",
        "Load a skill's instructions into the active context",
        "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\",\"description\":\"skill id\"}},\"required\":[\"name\"]}",
        META_SKILL_READ, tool_skill_view, registry);

    rc |= reg("skill_manage", "skills",
        "Create or update a skill by saving its instructions",
        "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"prompt\":{\"type\":\"string\",\"description\":\"SKILL.md content\"},\"meta_json\":{\"type\":\"string\",\"description\":\"optional skill.json content\"}},\"required\":[\"name\",\"prompt\"]}",
        META_SKILL_WRITE, tool_skill_manage, registry);

    return rc == 0 ? 0 : -1;
}
