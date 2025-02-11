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
#include <sys/stat.h>
#include <unistd.h>

static int mock_chat_stream(hola_provider_t *p,
                            const char *model,
                            const hola_message_t *messages,
                            const cJSON *tools,
                            float temperature,
                            unsigned max_tokens,
                            hola_response_t **out_resp,
                            void (*on_delta)(const char *text, void *ud),
                            void (*on_reasoning)(const char *text, void *ud),
                            void *userdata) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature;
    (void)max_tokens; (void)on_delta; (void)on_reasoning; (void)userdata;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("ok");
    *out_resp = r;
    return 0;
}

static void mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->provider_name);
    free(p->model);
    free(p->base_url);
    free(p->api_key);
    free(p);
}

static long mock_last_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *mock_last_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = NULL,
        .chat_stream = mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(content, 1, strlen(content), f);
    fclose(f);
    return n == strlen(content) ? 0 : -1;
}

TEST(plugin_registers_skills_tools) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/skills.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    cJSON *tools = hola_tool_registry_build_tools_filtered(&reg, NULL, NULL);
    ASSERT_NOT_NULL(tools);
    ASSERT_TRUE(cJSON_GetArraySize(tools) >= 3);

    hola_tool_registry_destroy(&reg);
    cJSON_Delete(tools);
}

TEST(skills_metadata) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/skills.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    const hola_tool_entry_t *e;

    e = hola_tool_registry_lookup(&reg, "skills_list");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);

    e = hola_tool_registry_lookup(&reg, "skill_view");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_TRUE(e->metadata.counts_as_progress);

    e = hola_tool_registry_lookup(&reg, "skill_manage");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_SKILL_WRITE);
    ASSERT_TRUE(e->metadata.counts_as_completion);
    ASSERT_FALSE(e->metadata.requires_verification);

    hola_tool_registry_destroy(&reg);
}

TEST(skill_view_activates_skill) {
    char tmp[] = "/tmp/hola_test_skills_plugin_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char skill_dir[4096], md[4096];
    snprintf(skill_dir, sizeof(skill_dir), "%s/test-skill", tmp);
    snprintf(md, sizeof(md), "%s/test-skill/SKILL.md", tmp);
    mkdir(skill_dir, 0755);
    ASSERT_EQ(write_file(md, "Use emojis liberally."), 0);

    hola_skills_t *skills = hola_skills_new();
    ASSERT_EQ(hola_skills_load_directory(skills, tmp), 1);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->skills = skills;

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/skills.so", &reg));

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cJSON *args = cJSON_Parse("{\"name\":\"test-skill\"}");
    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "skill_view", args, "task-1", agent, &err);
    ASSERT_NOT_NULL(res);
    free(err);
    ASSERT_TRUE(strstr(res->content, "Use emojis liberally.") != NULL);
    ASSERT_TRUE(hola_skill_is_active(skills, "test-skill"));

    cJSON_Delete(args);
    hola_tool_result_free(res);
    hola_agent_destroy(agent);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_provider_destroy(prov);
    remove(md);
    rmdir(skill_dir);
    rmdir(tmp);
}

int main(void) {
    RUN_TEST(plugin_registers_skills_tools);
    RUN_TEST(skills_metadata);
    RUN_TEST(skill_view_activates_skill);
    return REPORT();
}
