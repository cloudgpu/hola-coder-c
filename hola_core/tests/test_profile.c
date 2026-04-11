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
#include "hola/profile.h"
#include "hola/agent_config.h"
#include "hola/codex_auth.h"
#include "hola/claude_auth.h"
#include "hola/env.h"
#include "hola/str.h"
#include "hola/strbuf.h"
#include "hola/strbuf.h"
#include "hola/json_utils.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fputs(content, f);
    fclose(f);
    return 0;
}

static char *make_temp_project(void) {
    char *dir = strdup("/tmp/hola-test-profile-XXXXXX");
    if (!mkdtemp(dir)) { free(dir); return NULL; }
    char hola_dir[4096];
    snprintf(hola_dir, sizeof(hola_dir), "%s/.hola", dir);
    mkdir(hola_dir, 0755);
    return dir;
}

static void cleanup_temp_project(char *dir) {
    if (!dir) return;
    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
    system(cmd);
    free(dir);
}

static char *make_temp_codex_home(void) {
    char *dir = strdup("/tmp/hola-test-codex-XXXXXX");
    if (!mkdtemp(dir)) { free(dir); return NULL; }
    char path[4096];
    snprintf(path, sizeof(path), "%s/auth.json", dir);
    write_file(path, "{\"OPENAI_API_KEY\":\"test-key\"}");
    snprintf(path, sizeof(path), "%s/config.toml", dir);
    write_file(path, "model = \"config-model\"\n");
    return dir;
}

static char *make_temp_claude_home(void) {
    char *dir = strdup("/tmp/hola-test-claude-XXXXXX");
    if (!mkdtemp(dir)) { free(dir); return NULL; }
    char path[4096];
    snprintf(path, sizeof(path), "%s/settings.json", dir);
    write_file(path, "{\"model\":\"settings-sonnet\"}");
    return dir;
}

static char *make_temp_claude_oauth_home(void) {
    char *dir = make_temp_claude_home();
    if (!dir) return NULL;
    char path[4096];
    snprintf(path, sizeof(path), "%s/.credentials.json", dir);
    write_file(path,
        "{\"claudeAiOauth\":{"
        "\"accessToken\":\"test-oauth-token\","
        "\"refreshToken\":\"test-refresh-token\","
        "\"expiresAt\":4102444800000,"
        "\"scopes\":[\"user:inference\"],"
        "\"subscriptionType\":\"pro\""
        "}}");
    return dir;
}

TEST(profile_loads_basic_fields) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"basic\": {"
        "      \"model\": \"test-model\","
        "      \"provider_name\": \"test-provider\","
        "      \"base_url\": \"http://localhost:11434/v1\","
        "      \"api_key\": \"secret\","
        "      \"max_tokens\": 4096,"
        "      \"temperature\": 0.3,"
        "      \"stream_read_timeout\": 600,"
        "      \"use_hpl_prompt\": true"
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("basic", dir, &prof), 0);
    ASSERT_STREQ(prof.model, "test-model");
    ASSERT_STREQ(prof.provider_name, "test-provider");
    ASSERT_STREQ(prof.base_url, "http://localhost:11434/v1");
    ASSERT_STREQ(prof.api_key, "secret");
    ASSERT_EQ(prof.max_tokens, 4096);
    ASSERT_TRUE(prof.has_max_tokens);
    ASSERT_EQ((int)(prof.temperature * 10), 3);
    ASSERT_TRUE(prof.has_temperature);
    ASSERT_EQ(prof.stream_read_timeout, 600);
    ASSERT_TRUE(prof.has_stream_read_timeout);
    ASSERT_TRUE(prof.use_hpl_prompt);
    ASSERT_TRUE(prof.has_use_hpl_prompt);

    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->stream_read_timeout, 300);
    hola_profile_apply_to_config(&prof, cfg);
    ASSERT_EQ(cfg->stream_read_timeout, 600);
    ASSERT_TRUE(cfg->use_hpl_prompt);
    hola_agent_config_free(cfg);

    ASSERT_EQ(prof.convergence_policy.mode, HOLA_CONVERGENCE_LIGHT);
    ASSERT_EQ(prof.convergence_policy.max_visible_tools, 0);

    hola_profile_free(&prof);
    cleanup_temp_project(dir);
}

TEST(profile_loads_convergence_strict) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"strict-local\": {"
        "      \"model\": \"qwen3:8b\","
        "      \"convergence\": {"
        "        \"mode\": \"strict\","
        "        \"max_visible_tools\": 8,"
        "        \"max_discovery_turns\": 3,"
        "        \"max_consecutive_readonly_turns\": 4,"
        "        \"max_convergence_nudges\": 2,"
        "        \"max_schema_repair_attempts\": 2,"
        "        \"max_unrelated_paths\": 3,"
        "        \"phase_enforcement\": true,"
        "        \"dynamic_tool_filtering\": true,"
        "        \"stable_tool_selection\": true,"
        "        \"auto_schema_repair\": true,"
        "        \"project_grounding\": false,"
        "        \"include_project_manifest\": true,"
        "        \"restrict_unrelated_paths\": true,"
        "        \"prefer_task_effect_tools\": false,"
        "        \"allow_all_tools_when_relevant\": false,"
        "        \"require_completing_action\": false"
        "      }"
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("strict-local", dir, &prof), 0);
    ASSERT_STREQ(prof.model, "qwen3:8b");

    hola_convergence_policy_t *p = &prof.convergence_policy;
    ASSERT_EQ(p->mode, HOLA_CONVERGENCE_STRICT);
    ASSERT_EQ(p->max_visible_tools, 8);
    ASSERT_EQ(p->max_discovery_turns, 3);
    ASSERT_EQ(p->max_consecutive_readonly_turns, 4);
    ASSERT_EQ(p->max_convergence_nudges, 2);
    ASSERT_EQ(p->max_schema_repair_attempts, 2);
    ASSERT_EQ(p->max_unrelated_paths, 3);
    ASSERT_TRUE(p->phase_enforcement);
    ASSERT_TRUE(p->dynamic_tool_filtering);
    ASSERT_TRUE(p->stable_tool_selection);
    ASSERT_TRUE(p->auto_schema_repair);
    ASSERT_FALSE(p->project_grounding);
    ASSERT_TRUE(p->include_project_manifest);
    ASSERT_TRUE(p->restrict_unrelated_paths);
    ASSERT_FALSE(p->prefer_task_effect_tools);
    ASSERT_FALSE(p->allow_all_tools_when_relevant);

    ASSERT_FALSE(p->require_completing_action);

    hola_profile_free(&prof);
    cleanup_temp_project(dir);
}

TEST(profile_applies_convergence_to_config) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"apply-test\": {"
        "      \"model\": \"m\","
        "      \"enabled_toolsets\": [\"fs\", \"git\"],"
        "      \"convergence\": {"
        "        \"mode\": \"balanced\","
        "        \"max_visible_tools\": 12"
        "      }"
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("apply-test", dir, &prof), 0);

    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    hola_profile_apply_to_config(&prof, cfg);

    ASSERT_STREQ(cfg->model, "m");
    ASSERT_EQ(cfg->convergence_policy.mode, HOLA_CONVERGENCE_BALANCED);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 12);
    ASSERT_NOT_NULL(cfg->enabled_toolsets);
    ASSERT_STREQ(cfg->enabled_toolsets[0], "fs");
    ASSERT_STREQ(cfg->enabled_toolsets[1], "git");
    ASSERT_NULL(cfg->enabled_toolsets[2]);

    hola_agent_config_free(cfg);
    hola_profile_free(&prof);
    cleanup_temp_project(dir);
}

TEST(profile_default_selects_named_profile) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"default\": \"fallback\","
        "  \"profiles\": {"
        "    \"fallback\": {"
        "      \"model\": \"fallback-model\""
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load(NULL, dir, &prof), 0);
    ASSERT_STREQ(prof.model, "fallback-model");

    hola_profile_free(&prof);
    cleanup_temp_project(dir);
}

TEST(profile_missing_returns_error) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json = "{\"profiles\":{}}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("nonexistent", dir, &prof), -1);

    cleanup_temp_project(dir);
}

TEST(codex_profile_model_selector_persists_last_model) {
    char *old_codex_home = getenv("CODEX_HOME") ? strdup(getenv("CODEX_HOME")) : NULL;
    char *dir = make_temp_codex_home();
    ASSERT_NOT_NULL(dir);
    setenv("CODEX_HOME", dir, 1);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("codex:test-model", NULL, &prof), 0);
    ASSERT_STREQ(prof.name, "codex");
    ASSERT_STREQ(prof.provider_name, "codex");
    ASSERT_STREQ(prof.api_mode, "codex");
    ASSERT_STREQ(prof.model, "test-model");
    hola_profile_free(&prof);

    char *last = hola_codex_last_model_load();
    ASSERT_STREQ(last, "test-model");
    free(last);

    ASSERT_EQ(hola_profile_load("codex", NULL, &prof), 0);
    ASSERT_STREQ(prof.model, "test-model");
    hola_profile_free(&prof);

    if (old_codex_home) {
        setenv("CODEX_HOME", old_codex_home, 1);
        free(old_codex_home);
    } else {
        unsetenv("CODEX_HOME");
    }
    cleanup_temp_project(dir);
}

TEST(codex_profile_without_last_model_uses_config_model) {
    char *old_codex_home = getenv("CODEX_HOME") ? strdup(getenv("CODEX_HOME")) : NULL;
    char *dir = make_temp_codex_home();
    ASSERT_NOT_NULL(dir);
    setenv("CODEX_HOME", dir, 1);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("codex", NULL, &prof), 0);
    ASSERT_STREQ(prof.model, "config-model");
    hola_profile_free(&prof);

    if (old_codex_home) {
        setenv("CODEX_HOME", old_codex_home, 1);
        free(old_codex_home);
    } else {
        unsetenv("CODEX_HOME");
    }
    cleanup_temp_project(dir);
}

TEST(claude_profile_model_selector_persists_last_model) {
    char *old_claude_home = getenv("CLAUDE_CONFIG_DIR") ? strdup(getenv("CLAUDE_CONFIG_DIR")) : NULL;
    char *old_key = getenv("ANTHROPIC_API_KEY") ? strdup(getenv("ANTHROPIC_API_KEY")) : NULL;
    char *dir = make_temp_claude_home();
    ASSERT_NOT_NULL(dir);
    setenv("CLAUDE_CONFIG_DIR", dir, 1);
    setenv("ANTHROPIC_API_KEY", "test-key", 1);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("claude:opus", NULL, &prof), 0);
    ASSERT_STREQ(prof.name, "claude");
    ASSERT_STREQ(prof.provider_name, "anthropic");
    ASSERT_STREQ(prof.api_mode, "anthropic");
    ASSERT_STREQ(prof.model, "opus");
    hola_profile_free(&prof);

    char *last = hola_claude_last_model_load();
    ASSERT_STREQ(last, "opus");
    free(last);

    ASSERT_EQ(hola_profile_load("claude", NULL, &prof), 0);
    ASSERT_STREQ(prof.model, "opus");
    hola_profile_free(&prof);

    if (old_claude_home) { setenv("CLAUDE_CONFIG_DIR", old_claude_home, 1); free(old_claude_home); }
    else unsetenv("CLAUDE_CONFIG_DIR");
    if (old_key) { setenv("ANTHROPIC_API_KEY", old_key, 1); free(old_key); }
    else unsetenv("ANTHROPIC_API_KEY");
    cleanup_temp_project(dir);
}

TEST(claude_profile_without_last_model_uses_settings_model) {
    char *old_claude_home = getenv("CLAUDE_CONFIG_DIR") ? strdup(getenv("CLAUDE_CONFIG_DIR")) : NULL;
    char *old_key = getenv("ANTHROPIC_API_KEY") ? strdup(getenv("ANTHROPIC_API_KEY")) : NULL;
    char *dir = make_temp_claude_home();
    ASSERT_NOT_NULL(dir);
    setenv("CLAUDE_CONFIG_DIR", dir, 1);
    setenv("ANTHROPIC_API_KEY", "test-key", 1);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("claude", NULL, &prof), 0);
    ASSERT_STREQ(prof.model, "settings-sonnet");
    hola_profile_free(&prof);

    if (old_claude_home) { setenv("CLAUDE_CONFIG_DIR", old_claude_home, 1); free(old_claude_home); }
    else unsetenv("CLAUDE_CONFIG_DIR");
    if (old_key) { setenv("ANTHROPIC_API_KEY", old_key, 1); free(old_key); }
    else unsetenv("ANTHROPIC_API_KEY");
    cleanup_temp_project(dir);
}

TEST(claude_profile_uses_claude_code_oauth_credentials) {
    char *old_claude_home = getenv("CLAUDE_CONFIG_DIR") ? strdup(getenv("CLAUDE_CONFIG_DIR")) : NULL;
    char *old_key = getenv("ANTHROPIC_API_KEY") ? strdup(getenv("ANTHROPIC_API_KEY")) : NULL;
    char *old_auth = getenv("ANTHROPIC_AUTH_TOKEN") ? strdup(getenv("ANTHROPIC_AUTH_TOKEN")) : NULL;
    char *dir = make_temp_claude_oauth_home();
    ASSERT_NOT_NULL(dir);
    setenv("CLAUDE_CONFIG_DIR", dir, 1);
    unsetenv("ANTHROPIC_API_KEY");
    unsetenv("ANTHROPIC_AUTH_TOKEN");

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("claude", NULL, &prof), 0);
    ASSERT_STREQ(prof.model, "settings-sonnet");
    ASSERT_STREQ(prof.api_key, "auth-token:test-oauth-token");
    hola_profile_free(&prof);

    if (old_claude_home) { setenv("CLAUDE_CONFIG_DIR", old_claude_home, 1); free(old_claude_home); }
    else unsetenv("CLAUDE_CONFIG_DIR");
    if (old_key) { setenv("ANTHROPIC_API_KEY", old_key, 1); free(old_key); }
    else unsetenv("ANTHROPIC_API_KEY");
    if (old_auth) { setenv("ANTHROPIC_AUTH_TOKEN", old_auth, 1); free(old_auth); }
    else unsetenv("ANTHROPIC_AUTH_TOKEN");
    cleanup_temp_project(dir);
}

TEST(profile_loads_tool_call_parser) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"json-parser\": {"
        "      \"model\": \"qwen3:14b\","
        "      \"tool_call_parser\": \"json\""
        "    },"
        "    \"xml-parser\": {"
        "      \"model\": \"ornith:35b\","
        "      \"tool_call_parser\": \"xml\""
        "    },"
        "    \"qwen-parser\": {"
        "      \"model\": \"qwen3:8b\","
        "      \"tool_call_parser\": \"qwen\""
        "    },"
        "    \"default-parser\": {"
        "      \"model\": \"glm-5.2:cloud\""
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("json-parser", dir, &prof), 0);
    ASSERT_EQ(prof.tool_call_parser, HOLA_TOOL_CALL_PARSER_JSON);
    hola_profile_free(&prof);

    ASSERT_EQ(hola_profile_load("xml-parser", dir, &prof), 0);
    ASSERT_EQ(prof.tool_call_parser, HOLA_TOOL_CALL_PARSER_XML);
    hola_profile_free(&prof);

    ASSERT_EQ(hola_profile_load("qwen-parser", dir, &prof), 0);
    ASSERT_EQ(prof.tool_call_parser, HOLA_TOOL_CALL_PARSER_QWEN);
    hola_profile_free(&prof);

    ASSERT_EQ(hola_profile_load("default-parser", dir, &prof), 0);
    ASSERT_EQ(prof.tool_call_parser, HOLA_TOOL_CALL_PARSER_OPENAI);
    hola_profile_free(&prof);

    cleanup_temp_project(dir);
}

TEST(profile_applies_tool_call_parser_to_config) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"p\": {"
        "      \"model\": \"m\","
        "      \"tool_call_parser\": \"json\""
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("p", dir, &prof), 0);

    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_EQ(cfg->tool_call_parser, HOLA_TOOL_CALL_PARSER_OPENAI);
    hola_profile_apply_to_config(&prof, cfg);
    ASSERT_EQ(cfg->tool_call_parser, HOLA_TOOL_CALL_PARSER_JSON);

    hola_agent_config_free(cfg);
    hola_profile_free(&prof);
    cleanup_temp_project(dir);
}

TEST(profile_request_token_budget_and_context_length_apply) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{ \"profiles\": {"
        "  \"capped\": { \"model\": \"m\", \"request_token_budget\": 8000, \"context_length\": 200000 },"
        "  \"bad\":    { \"model\": \"m\", \"request_token_budget\": 5 },"
        "  \"plain\":  { \"model\": \"m\" } } }";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("capped", dir, &prof), 0);
    ASSERT_EQ(prof.request_token_budget, 8000);
    ASSERT_EQ(prof.context_length, 200000);
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_EQ(cfg->request_token_budget, 0);
    hola_profile_apply_to_config(&prof, cfg);
    ASSERT_EQ(cfg->request_token_budget, 8000);
    ASSERT_EQ(cfg->context_length, 200000);
    hola_agent_config_free(cfg);
    hola_profile_free(&prof);

    ASSERT_EQ(hola_profile_load("bad", dir, &prof), 0);
    ASSERT_EQ(prof.request_token_budget, 0);
    hola_profile_free(&prof);
    ASSERT_EQ(hola_profile_load("plain", dir, &prof), 0);
    ASSERT_EQ(prof.request_token_budget, 0);
    hola_profile_free(&prof);

    cleanup_temp_project(dir);
}

TEST(profile_loads_and_applies_disable_thinking) {
    char *dir = make_temp_project();
    ASSERT_NOT_NULL(dir);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", dir);
    const char *json =
        "{"
        "  \"profiles\": {"
        "    \"thinker\": {"
        "      \"model\": \"ornith:35b\","
        "      \"disable_thinking\": true,"
        "      \"tool_call_parser\": \"xml\""
        "    },"
        "    \"nonthinker\": {"
        "      \"model\": \"glm-5.2:cloud\""
        "    }"
        "  }"
        "}";
    ASSERT_EQ(write_file(path, json), 0);

    hola_profile_t prof = {0};
    ASSERT_EQ(hola_profile_load("thinker", dir, &prof), 0);
    ASSERT_TRUE(prof.has_disable_thinking);
    ASSERT_TRUE(prof.disable_thinking);

    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_FALSE(cfg->disable_thinking);
    hola_profile_apply_to_config(&prof, cfg);
    ASSERT_TRUE(cfg->disable_thinking);
    hola_agent_config_free(cfg);
    hola_profile_free(&prof);

    ASSERT_EQ(hola_profile_load("nonthinker", dir, &prof), 0);
    ASSERT_FALSE(prof.has_disable_thinking);
    ASSERT_FALSE(prof.disable_thinking);
    hola_profile_free(&prof);

    cleanup_temp_project(dir);
}

TEST(env_flag_grammar) {
    const char *name = "HOLA_TEST_ENV_GRAMMAR";
    const char *yes[] = { "1", "true", "TRUE", "yes", "Yes", "y", "on", "ON" };
    const char *no[]  = { "0", "false", "FALSE", "no", "NO", "n", "off", "Off" };
    const char *other[] = { "", "maybe", "2", "t", "f", "nope", "onn" };
    for (size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) {
        setenv(name, yes[i], 1);
        ASSERT_TRUE(hola_env_bool(name, false));
        ASSERT_TRUE(hola_env_bool(name, true));
    }
    for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
        setenv(name, no[i], 1);
        ASSERT_FALSE(hola_env_bool(name, true));
        ASSERT_FALSE(hola_env_bool(name, false));
    }
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        setenv(name, other[i], 1);
        ASSERT_TRUE(hola_env_bool(name, true));
        ASSERT_FALSE(hola_env_bool(name, false));
    }
    unsetenv(name);
    ASSERT_TRUE(hola_env_bool(name, true));
    ASSERT_FALSE(hola_env_bool(name, false));

    ASSERT_EQ(hola_env_uint_range(name, 7, 1000, 4000), 7);
    setenv(name, "1500", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 1000, 4000), 1500);
    setenv(name, "0", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 1000, 4000), 0);
    setenv(name, "999", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 1000, 4000), 7);
    setenv(name, "4001", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 1000, 4000), 7);

    setenv(name, "0", 1);
    ASSERT_EQ(hola_env_uint_positive(name, 1800), 1800);
    setenv(name, "45", 1);
    ASSERT_EQ(hola_env_uint_positive(name, 1800), 45);
    setenv(name, "x", 1);
    ASSERT_EQ(hola_env_uint_positive(name, 1800), 1800);
    setenv(name, "12x", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 0, 4000), 7);
    setenv(name, "", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 0, 4000), 7);
    setenv(name, "-1", 1);
    ASSERT_EQ(hola_env_uint_range(name, 7, 0, 4000), 7);
    unsetenv(name);
}

TEST(str_array_dup_copies_and_frees) {
    const char *src[] = { "alpha", "beta", NULL };
    char **d = hola_str_array_dup(src);
    ASSERT_NOT_NULL(d);
    ASSERT_STREQ(d[0], "alpha");
    ASSERT_STREQ(d[1], "beta");
    ASSERT_NULL(d[2]);
    ASSERT_TRUE(d[0] != src[0]);
    hola_str_array_free(d);
    ASSERT_NULL(hola_str_array_dup(NULL));
    hola_str_array_free(NULL);
    const char *empty[] = { NULL };
    d = hola_str_array_dup(empty);
    ASSERT_NOT_NULL(d);
    ASSERT_NULL(d[0]);
    hola_str_array_free(d);
}

TEST(str_trim_in_place) {
    char buf[] = "  \t model-x \r\n";
    ASSERT_STREQ(hola_str_trim(buf), "model-x");
    char blank[] = " \t ";
    ASSERT_STREQ(hola_str_trim(blank), "");
    ASSERT_NULL(hola_str_trim(NULL));
}

TEST(json_string_dup_reads_only_strings) {
    cJSON *obj = cJSON_Parse("{\"name\":\"v1\",\"empty\":\"\",\"n\":5}");
    ASSERT_NOT_NULL(obj);
    char *v = hola_json_string_dup(obj, "name");
    ASSERT_STREQ(v, "v1");
    free(v);
    v = hola_json_string_dup(obj, "empty");
    ASSERT_STREQ(v, "");
    free(v);
    ASSERT_NULL(hola_json_string_dup(obj, "n"));
    ASSERT_NULL(hola_json_string_dup(obj, "missing"));
    ASSERT_NULL(hola_json_string_dup(NULL, "name"));
    cJSON_Delete(obj);
}

TEST(strbuf_add_addn_addf) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    ASSERT_EQ(hola_sb_add(&sb, "ab"), 0);
    ASSERT_EQ(hola_sb_addn(&sb, "cdef", 2), 0);
    ASSERT_EQ(hola_sb_add(&sb, NULL), 0);
    ASSERT_EQ(hola_sb_addf(&sb, "-%d-%s-", 7, "x"), 0);
    ASSERT_EQ(sb.len, (size_t)9);
    ASSERT_STREQ(sb.data, "abcd-7-x-");
    hola_sb_free(&sb);
    ASSERT_NULL(sb.data);
    ASSERT_EQ(sb.len, (size_t)0);
}

TEST(strbuf_growth_and_take) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    for (int i = 0; i < 300; i++) ASSERT_EQ(hola_sb_addf(&sb, "%03d", i % 1000), 0);
    ASSERT_EQ(sb.len, (size_t)900);
    ASSERT_TRUE(sb.cap > 900);
    ASSERT_TRUE(sb.data[899] == '9');
    char big[1500];
    memset(big, 'z', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    ASSERT_EQ(hola_sb_add(&sb, big), 0);
    ASSERT_EQ(hola_sb_addn(&sb, big, 10), 0);
    ASSERT_EQ(sb.len, (size_t)(900 + 1499 + 10));
    char *out = hola_sb_take(&sb);
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(strlen(out), (size_t)(900 + 1499 + 10));
    ASSERT_TRUE(out[0] == '0');
    ASSERT_TRUE(out[8] == '2');
    ASSERT_TRUE(out[900] == 'z');
    free(out);

    ASSERT_NULL(sb.data);
    ASSERT_EQ(sb.len, (size_t)0);
    ASSERT_EQ(hola_sb_add(&sb, "again"), 0);
    char *again = hola_sb_take(&sb);
    ASSERT_STREQ(again, "again");
    free(again);
}

TEST(strbuf_take_empty_is_empty_string) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    char *out = hola_sb_take(&sb);
    ASSERT_NOT_NULL(out);
    ASSERT_STREQ(out, "");
    free(out);

    ASSERT_EQ(hola_sb_addn(&sb, "", 0), 0);
    ASSERT_EQ(hola_sb_add(&sb, NULL), 0);
    out = hola_sb_take(&sb);
    ASSERT_STREQ(out, "");
    free(out);
}

int main(void) {
    RUN_TEST(json_string_dup_reads_only_strings);
    RUN_TEST(str_array_dup_copies_and_frees);
    RUN_TEST(str_trim_in_place);
    RUN_TEST(strbuf_add_addn_addf);
    RUN_TEST(strbuf_growth_and_take);
    RUN_TEST(strbuf_take_empty_is_empty_string);
    RUN_TEST(env_flag_grammar);
    RUN_TEST(profile_request_token_budget_and_context_length_apply);
    RUN_TEST(profile_loads_and_applies_disable_thinking);
    RUN_TEST(profile_loads_basic_fields);
    RUN_TEST(profile_loads_convergence_strict);
    RUN_TEST(profile_applies_convergence_to_config);
    RUN_TEST(profile_default_selects_named_profile);
    RUN_TEST(profile_missing_returns_error);
    RUN_TEST(codex_profile_model_selector_persists_last_model);
    RUN_TEST(codex_profile_without_last_model_uses_config_model);
    RUN_TEST(claude_profile_model_selector_persists_last_model);
    RUN_TEST(claude_profile_without_last_model_uses_settings_model);
    RUN_TEST(claude_profile_uses_claude_code_oauth_credentials);
    RUN_TEST(profile_loads_tool_call_parser);
    RUN_TEST(profile_applies_tool_call_parser_to_config);
    return REPORT();
}
