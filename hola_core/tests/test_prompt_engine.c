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
#include "hola/prompt_engine.h"
#include "hola/agent_config.h"
#include "hola/tool_registry.h"
#include <string.h>

TEST(new_free_is_safe) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    ASSERT_NOT_NULL(e);
    hola_prompt_engines_free(e);
    hola_prompt_engines_free(NULL);
}

TEST(load_builtin_registers_task_engine) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    int n = hola_prompt_engines_load_builtin(e);
    ASSERT_TRUE(n > 0);
    hola_prompt_engines_free(e);
}

TEST(build_task_kind_renders_tool_hint) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);

    hola_tool_registry_t registry;
    hola_tool_registry_init(&registry);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_TASK;
    req.brief = "add a login page";

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, &registry, e, &req, &err);
    ASSERT_NOT_NULL(prompt);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(prompt, "hola-prompt") != NULL);
    ASSERT_TRUE(strstr(prompt, "task prompt") != NULL);

    free(prompt);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(&registry);
    hola_prompt_engines_free(e);
}

TEST(build_agent_system_kind_dispatches_to_hpl) {
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->use_hpl_prompt = true;
    cfg->skip_context_files = true;

    hola_tool_registry_t registry;
    hola_tool_registry_init(&registry);

    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_AGENT_SYSTEM;

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, &registry, NULL, &req, &err);
    ASSERT_NOT_NULL(prompt);
    ASSERT_NULL(err);

    free(prompt);
    hola_tool_registry_destroy(&registry);
    hola_agent_config_free(cfg);
}

TEST(build_image_kind_renders_engine_guidance) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_IMAGE;
    req.brief = "a cat on a skateboard";
    req.engine_name = "midjourney";

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, NULL, e, &req, &err);
    ASSERT_NOT_NULL(prompt);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(prompt, "Midjourney") != NULL);

    free(prompt);
    hola_agent_config_free(cfg);
    hola_prompt_engines_free(e);
}

TEST(build_video_kind_renders_engine_guidance) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_VIDEO;
    req.brief = "a drone shot over a canyon";
    req.engine_name = "sora";

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, NULL, e, &req, &err);
    ASSERT_NOT_NULL(prompt);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(prompt, "Sora") != NULL);

    free(prompt);
    hola_agent_config_free(cfg);
    hola_prompt_engines_free(e);
}

TEST(build_foto_kit_kind_renders_kind_and_mode) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_FOTO_KIT;
    req.brief = "a fantasy elf ranger";
    req.foto_kind = "character";
    req.foto_mode = "prompt";

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, NULL, e, &req, &err);
    ASSERT_NOT_NULL(prompt);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(prompt, "character") != NULL);
    ASSERT_TRUE(strstr(prompt, "prompt") != NULL);

    free(prompt);
    hola_agent_config_free(cfg);
    hola_prompt_engines_free(e);
}

TEST(unknown_engine_name_is_an_error) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_IMAGE;
    req.brief = "anything";
    req.engine_name = "not-a-real-engine";

    char *err = NULL;
    char *prompt = hola_prompt_engine_build(cfg, NULL, e, &req, &err);
    ASSERT_NULL(prompt);
    ASSERT_NOT_NULL(err);

    free(err);
    hola_agent_config_free(cfg);
    hola_prompt_engines_free(e);
}

TEST(directory_override_wins_over_builtin) {
    hola_prompt_engines_t *e = hola_prompt_engines_new();
    hola_prompt_engines_load_builtin(e);
    ASSERT_STREQ(hola_prompt_engines_find_media(e, "midjourney"), "image");

    system("rm -rf /tmp/test-prompt-engines-override");
    system("mkdir -p /tmp/test-prompt-engines-override/midjourney");
    FILE *f = fopen("/tmp/test-prompt-engines-override/midjourney/ENGINE.md", "w");
    ASSERT_NOT_NULL(f);
    fputs("Custom overridden guidance for Midjourney.", f);
    fclose(f);
    FILE *jf = fopen("/tmp/test-prompt-engines-override/midjourney/engine.json", "w");
    ASSERT_NOT_NULL(jf);
    fputs("{\"media\": \"image\"}", jf);
    fclose(jf);

    int n = hola_prompt_engines_load_directory(e, "/tmp/test-prompt-engines-override");
    ASSERT_EQ(n, 1);
    ASSERT_STREQ(hola_prompt_engines_find_guidance(e, "midjourney"),
                 "Custom overridden guidance for Midjourney.");

    system("rm -rf /tmp/test-prompt-engines-override");
    hola_prompt_engines_free(e);
}

TEST(user_message_wraps_image_brief_with_engine_name) {
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_IMAGE;
    req.brief = "a cat on a skateboard";

    char *msg = hola_prompt_engine_build_user_message(&req, "midjourney");
    ASSERT_NOT_NULL(msg);
    ASSERT_TRUE(strstr(msg, "midjourney") != NULL);
    ASSERT_TRUE(strstr(msg, "a cat on a skateboard") != NULL);
    free(msg);
}

TEST(user_message_wraps_foto_kit_fields) {
    hola_prompt_request_t req = {0};
    req.kind = HOLA_PROMPT_KIND_FOTO_KIT;
    req.brief = "a fantasy elf ranger";
    req.foto_kind = "character";
    req.foto_mode = "prompt";

    char *msg = hola_prompt_engine_build_user_message(&req, "hola-foto");
    ASSERT_NOT_NULL(msg);
    ASSERT_TRUE(strstr(msg, "character") != NULL);
    ASSERT_TRUE(strstr(msg, "a fantasy elf ranger") != NULL);
    free(msg);
}

TEST(is_hola_foto_model_id_recognizes_known_prefixes) {
    ASSERT_TRUE(hola_prompt_engine_is_hola_foto_model_id("photo-create-flagship"));
    ASSERT_TRUE(hola_prompt_engine_is_hola_foto_model_id("photo-edit-flagship"));
    ASSERT_TRUE(hola_prompt_engine_is_hola_foto_model_id("video-from-text-flagship"));
    ASSERT_FALSE(hola_prompt_engine_is_hola_foto_model_id("midjourney"));
    ASSERT_FALSE(hola_prompt_engine_is_hola_foto_model_id(NULL));
}

TEST(hola_foto_model_media_infers_from_prefix) {
    ASSERT_STREQ(hola_prompt_engine_hola_foto_model_media("video-from-text-flagship"), "video");
    ASSERT_STREQ(hola_prompt_engine_hola_foto_model_media("photo-create-flagship"), "image");
}

int main(void) {
    RUN_TEST(new_free_is_safe);
    RUN_TEST(load_builtin_registers_task_engine);
    RUN_TEST(build_task_kind_renders_tool_hint);
    RUN_TEST(build_agent_system_kind_dispatches_to_hpl);
    RUN_TEST(build_image_kind_renders_engine_guidance);
    RUN_TEST(build_video_kind_renders_engine_guidance);
    RUN_TEST(build_foto_kit_kind_renders_kind_and_mode);
    RUN_TEST(unknown_engine_name_is_an_error);
    RUN_TEST(directory_override_wins_over_builtin);
    RUN_TEST(user_message_wraps_image_brief_with_engine_name);
    RUN_TEST(user_message_wraps_foto_kit_fields);
    RUN_TEST(is_hola_foto_model_id_recognizes_known_prefixes);
    RUN_TEST(hola_foto_model_media_infers_from_prefix);
    return REPORT();
}
