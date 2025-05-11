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
#include "hola/command_runner.h"
#include <stdlib.h>
#include <string.h>

TEST(echo_works) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_SAFE;
    hola_command_result_t *res = hola_command_run("echo hello world", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->exit_code, 0);
    ASSERT_TRUE(res->output != NULL);
    ASSERT_TRUE(strstr(res->output, "hello world") != NULL);
    ASSERT_FALSE(res->blocked);
    ASSERT_FALSE(res->timed_out);
    hola_command_result_free(res);
}

TEST(captures_exit_code) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_SAFE;
    hola_command_result_t *res = hola_command_run("exit 42", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->exit_code, 42);
    hola_command_result_free(res);
}

TEST(blocks_dangerous) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_DANGEROUS;
    opt.block_dangerous = true;
    hola_command_result_t *res = hola_command_run("rm -rf /", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(res->blocked);
    ASSERT_EQ(res->exit_code, -1);
    hola_command_result_free(res);
}

TEST(times_out) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_SAFE;
    opt.timeout_ms = 200;
    hola_command_result_t *res = hola_command_run("sleep 10", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(res->timed_out);
    hola_command_result_free(res);
}

TEST(default_timeout_supports_long_jobs) {
    hola_command_options_t opt = hola_command_options_default();
    ASSERT_TRUE(opt.timeout_ms >= 30u * 60u * 1000u);
}

TEST(truncates_output) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_SAFE;
    opt.max_output_bytes = 16;
    hola_command_result_t *res = hola_command_run("seq 1 1000", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(res->truncated);
    ASSERT_TRUE(res->output_len <= 32);
    hola_command_result_free(res);
}

TEST(cwd_support) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_SAFE;
    opt.cwd = "/tmp";
    hola_command_result_t *res = hola_command_run("pwd", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->exit_code, 0);
    ASSERT_TRUE(strstr(res->output, "/tmp") != NULL);
    hola_command_result_free(res);
}

TEST(command_exists_finds_common_commands) {
    ASSERT_TRUE(hola_command_exists("sh"));
    ASSERT_TRUE(hola_command_exists("echo"));
}

TEST(command_exists_rejects_missing_command) {
    ASSERT_FALSE(hola_command_exists("hola_definitely_missing_command_12345"));
}

TEST(command_exists_skips_complex_tokens) {

    ASSERT_TRUE(hola_command_exists("echo && rm"));
    ASSERT_TRUE(hola_command_exists("$(foo)"));
}

TEST(first_token_extracts_command) {
    char *tok;

    tok = hola_command_first_token("wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-");
    ASSERT_NOT_NULL(tok);
    ASSERT_STREQ(tok, "wpctl");
    free(tok);

    tok = hola_command_first_token("  sudo peq -p  ");
    ASSERT_NOT_NULL(tok);
    ASSERT_STREQ(tok, "peq");
    free(tok);

    tok = hola_command_first_token("env FOO=bar baz");
    ASSERT_NOT_NULL(tok);
    ASSERT_STREQ(tok, "baz");
    free(tok);

    tok = hola_command_first_token("FOO=bar baz");
    ASSERT_NOT_NULL(tok);
    ASSERT_STREQ(tok, "baz");
    free(tok);
}

TEST(first_token_returns_null_for_shell_keywords) {
    ASSERT_NULL(hola_command_first_token("if true; then echo hi; fi"));
    ASSERT_NULL(hola_command_first_token("for x in a b; do echo $x; done"));
}

int main(void) {
    RUN_TEST(echo_works);
    RUN_TEST(captures_exit_code);
    RUN_TEST(blocks_dangerous);
    RUN_TEST(times_out);
    RUN_TEST(default_timeout_supports_long_jobs);
    RUN_TEST(truncates_output);
    RUN_TEST(cwd_support);
    RUN_TEST(command_exists_finds_common_commands);
    RUN_TEST(command_exists_rejects_missing_command);
    RUN_TEST(command_exists_skips_complex_tokens);
    RUN_TEST(first_token_extracts_command);
    RUN_TEST(first_token_returns_null_for_shell_keywords);
    return REPORT();
}
