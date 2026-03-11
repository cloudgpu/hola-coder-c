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
#include "hola/provider_capabilities.h"

TEST(known_openai_models) {
    hola_provider_capabilities_t caps;
    hola_provider_capabilities_by_model("openai", "gpt-4o", &caps);
    ASSERT_EQ(caps.context_length, 128000);
    ASSERT_TRUE(caps.supports_tools);
    ASSERT_TRUE(caps.supports_streaming);
    ASSERT_TRUE(caps.supports_vision);

    hola_provider_capabilities_by_model("openai", "gpt-4o-mini", &caps);
    ASSERT_EQ(caps.context_length, 128000);
    ASSERT_EQ(caps.max_output_tokens, 16384);
}

TEST(known_claude_model) {
    hola_provider_capabilities_t caps;
    hola_provider_capabilities_by_model("openai", "claude-3-5-sonnet", &caps);
    ASSERT_EQ(caps.context_length, 200000);
    ASSERT_TRUE(caps.supports_tools);
}

TEST(local_defaults) {
    hola_provider_capabilities_t caps;
    hola_provider_capabilities_by_model("bitnet", "local", &caps);
    ASSERT_EQ(caps.context_length, 4096);
    ASSERT_FALSE(caps.supports_streaming);
}

TEST(unknown_model_safe_defaults) {
    hola_provider_capabilities_t caps;
    hola_provider_capabilities_by_model("openai", "some-unknown-model", &caps);
    ASSERT_EQ(caps.context_length, 128000);
    ASSERT_TRUE(caps.supports_tools);
    ASSERT_TRUE(caps.supports_streaming);
    ASSERT_FALSE(caps.supports_vision);
}

TEST(vision_models_for_deepseek_and_muse) {
    hola_provider_capabilities_t caps;
    hola_provider_capabilities_by_model("qwencloud", "deepseek-v4.1-flash", &caps);
    ASSERT_TRUE(caps.supports_vision);
    ASSERT_EQ(caps.context_length, 1048576);
    hola_provider_capabilities_by_model("meta", "muse-spark-1.3-contributor", &caps);
    ASSERT_TRUE(caps.supports_vision);
    ASSERT_TRUE(caps.supports_tools);
}

int main(void) {
    RUN_TEST(known_openai_models);
    RUN_TEST(known_claude_model);
    RUN_TEST(local_defaults);
    RUN_TEST(unknown_model_safe_defaults);
    RUN_TEST(vision_models_for_deepseek_and_muse);
    return REPORT();
}
