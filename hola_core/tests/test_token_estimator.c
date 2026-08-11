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

#include "hola/token_estimator.h"
#include "hola/message.h"
#include "hola/agent_config.h"
#include "hola/profile.h"
#include "test_framework.h"
#include <stdlib.h>

TEST(basic_estimate) {
    ASSERT_EQ(hola_estimate_tokens(NULL), 0);
    ASSERT_EQ(hola_estimate_tokens(""), 0);

    ASSERT_EQ(hola_estimate_tokens("1234"), 1);
    ASSERT_EQ(hola_estimate_tokens("12345"), 2);
}

TEST(message_tokens) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "hello world");
    unsigned t = hola_estimate_message_tokens(m);
    ASSERT_TRUE(t >= 10);
    hola_message_free(m);
}

TEST(chain) {
    hola_message_t *m1 = hola_message_new(HOLA_ROLE_USER, "aaaa");
    hola_message_t *m2 = hola_message_new(HOLA_ROLE_ASSISTANT, "bbbbcccc");
    m1->next = m2; m2->prev = m1;
    unsigned tot = hola_estimate_chain_tokens(m1);
    ASSERT_TRUE(tot >= 20);
    hola_message_chain_free(m1);
}

TEST(threshold) {
    unsigned th = hola_compression_threshold(128000, 0.5f, 4000);
    ASSERT_EQ(th, 64000);
    th = hola_compression_threshold(30000, 0.5f, 16000);
    ASSERT_EQ(th, 16000);
    th = hola_compression_threshold(40960, 0.5f, 64000);
    ASSERT_EQ(th, 32768);
    th = hola_compression_threshold(1000, 0.9f, 4000);
    ASSERT_EQ(th, 800);
}

static void clear_efficiency_env(void) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_REQUIRE_COMPLETING_ACTION");
    unsetenv("HOLA_COMPRESSION_THRESHOLD_PERCENT");
    unsetenv("HOLA_COMPRESSION_MINIMUM_TOKENS");
    unsetenv("HOLA_COMMAND_MAX_OUTPUT_BYTES");
    unsetenv("HOLA_DYNAMIC_TOOL_FILTERING");
    unsetenv("HOLA_STABLE_TOOL_SELECTION");
    unsetenv("HOLA_MAX_VISIBLE_TOOLS");
    unsetenv("HOLA_MAX_DISCOVERY_TURNS");
    unsetenv("HOLA_ALLOW_ALL_RELEVANT_TOOLS");
}

TEST(token_efficient_agent_defaults) {
    clear_efficiency_env();
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_TRUE(cfg->command_timeout_ms >= 30u * 60u * 1000u);
    ASSERT_TRUE(cfg->stream_read_timeout >= 300u);
    ASSERT_NOT_NULL(cfg);

    ASSERT_TRUE(cfg->compression_threshold_percent > 0.79f);
    ASSERT_TRUE(cfg->compression_threshold_percent < 0.81f);
    ASSERT_EQ(cfg->compression_minimum_tokens, 16000);
    ASSERT_EQ(cfg->command_max_output_bytes, 48 * 1024);
    ASSERT_TRUE(cfg->convergence_policy.dynamic_tool_filtering);

    ASSERT_TRUE(cfg->convergence_policy.stable_tool_selection);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 24);
    ASSERT_EQ(cfg->convergence_policy.max_discovery_turns, 2);
    ASSERT_FALSE(cfg->convergence_policy.allow_all_tools_when_relevant);
    ASSERT_TRUE(cfg->convergence_policy.require_completing_action);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(token_efficient_legacy_escape_hatch) {
    clear_efficiency_env();
    setenv("HOLA_TOKEN_EFFICIENT", "0", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_TRUE(cfg->compression_threshold_percent > 0.49f);
    ASSERT_TRUE(cfg->compression_threshold_percent < 0.51f);
    ASSERT_EQ(cfg->compression_minimum_tokens, 64000);
    ASSERT_EQ(cfg->command_max_output_bytes, 128 * 1024);
    ASSERT_FALSE(cfg->convergence_policy.dynamic_tool_filtering);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 0);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(token_efficient_overrides) {
    clear_efficiency_env();
    setenv("HOLA_COMPRESSION_THRESHOLD_PERCENT", "0.20", 1);
    setenv("HOLA_COMPRESSION_MINIMUM_TOKENS", "9000", 1);
    setenv("HOLA_COMMAND_MAX_OUTPUT_BYTES", "32768", 1);
    setenv("HOLA_MAX_VISIBLE_TOOLS", "12", 1);
    setenv("HOLA_STABLE_TOOL_SELECTION", "1", 1);
    setenv("HOLA_REQUIRE_COMPLETING_ACTION", "0", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_TRUE(cfg->compression_threshold_percent > 0.19f);
    ASSERT_TRUE(cfg->compression_threshold_percent < 0.21f);
    ASSERT_EQ(cfg->compression_minimum_tokens, 9000);
    ASSERT_EQ(cfg->command_max_output_bytes, 32768);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 12);
    ASSERT_TRUE(cfg->convergence_policy.stable_tool_selection);
    ASSERT_FALSE(cfg->convergence_policy.require_completing_action);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(profile_without_convergence_preserves_token_defaults) {
    clear_efficiency_env();
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_TRUE(cfg->convergence_policy.dynamic_tool_filtering);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 24);

    hola_profile_t p = {0};
    p.tool_call_parser = HOLA_TOOL_CALL_PARSER_OPENAI;
    p.convergence_policy = hola_convergence_policy_default();
    p.has_convergence_policy = false;
    hola_profile_apply_to_config_ex(&p, cfg, false);

    ASSERT_TRUE(cfg->convergence_policy.dynamic_tool_filtering);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 24);
    ASSERT_EQ(cfg->convergence_policy.max_discovery_turns, 2);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(profile_explicit_convergence_overrides_token_defaults) {
    clear_efficiency_env();
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);

    hola_profile_t p = {0};
    p.tool_call_parser = HOLA_TOOL_CALL_PARSER_OPENAI;
    p.convergence_policy = hola_convergence_policy_default();
    p.convergence_policy.dynamic_tool_filtering = false;
    p.convergence_policy.max_visible_tools = 7;
    p.has_convergence_policy = true;
    hola_profile_apply_to_config_ex(&p, cfg, false);

    ASSERT_FALSE(cfg->convergence_policy.dynamic_tool_filtering);
    ASSERT_EQ(cfg->convergence_policy.max_visible_tools, 7);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(profile_cannot_override_explicit_completion_env) {
    clear_efficiency_env();
    setenv("HOLA_REQUIRE_COMPLETING_ACTION", "0", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_NOT_NULL(cfg);
    ASSERT_FALSE(cfg->convergence_policy.require_completing_action);

    hola_profile_t p = {0};
    p.tool_call_parser = HOLA_TOOL_CALL_PARSER_OPENAI;
    p.convergence_policy = hola_convergence_policy_default();
    p.convergence_policy.require_completing_action = true;
    p.has_convergence_policy = true;
    hola_profile_apply_to_config_ex(&p, cfg, false);

    ASSERT_FALSE(cfg->convergence_policy.require_completing_action);
    hola_agent_config_free(cfg);
    clear_efficiency_env();
}

TEST(prompt_candidate_requires_real_savings) {
    unsigned base = 0, cand = 0;
    ASSERT_TRUE(hola_prompt_candidate_saves_enough(
        "1234567890123456789012345678901234567890",
        "12345678901234567890", 10, &base, &cand));
    ASSERT_TRUE(base > cand);
    ASSERT_FALSE(hola_prompt_candidate_saves_enough(
        "12345678901234567890",
        "123456789012345678901234567890", 10, NULL, NULL));
    ASSERT_FALSE(hola_prompt_candidate_saves_enough(
        "12345678901234567890",
        "12345678901234567890", 10, NULL, NULL));
}

int main(void) {
    RUN_TEST(basic_estimate);
    RUN_TEST(message_tokens);
    RUN_TEST(chain);
    RUN_TEST(threshold);
    RUN_TEST(token_efficient_agent_defaults);
    RUN_TEST(token_efficient_legacy_escape_hatch);
    RUN_TEST(token_efficient_overrides);
    RUN_TEST(profile_without_convergence_preserves_token_defaults);
    RUN_TEST(profile_explicit_convergence_overrides_token_defaults);
    RUN_TEST(profile_cannot_override_explicit_completion_env);
    RUN_TEST(prompt_candidate_requires_real_savings);
    return REPORT();
}
