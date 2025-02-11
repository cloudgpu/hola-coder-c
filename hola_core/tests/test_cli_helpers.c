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

#include "hola/cli_helpers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FAIL_IF(cond, ...) do { \
    if (cond) { \
        fprintf(stderr, "FAIL: " __VA_ARGS__); \
        fprintf(stderr, "\n"); \
        return 1; \
    } \
} while (0)

static int test_clean_plain_command(void) {
    char *out = hola_cli_clean_suggest_result("wpctl set-volume @DEFAULT_SINK@ +5%");
    FAIL_IF(!out, "expected non-NULL for plain command");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "plain command changed: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_fenced_code(void) {
    char *out = hola_cli_clean_suggest_result("```bash\nwpctl set-volume @DEFAULT_SINK@ +5%\n```");
    FAIL_IF(!out, "expected non-NULL for fenced code");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "fenced code extracted incorrectly: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_fenced_with_language_header_only(void) {

    char *out = hola_cli_clean_suggest_result("bash");
    FAIL_IF(out, "bare shell name 'bash' should be rejected");
    return 0;
}

static int test_clean_function_wrapper_double_quote(void) {
    char *out = hola_cli_clean_suggest_result("bash(\"wpctl set-volume @DEFAULT_SINK@ +5%\")");
    FAIL_IF(!out, "expected non-NULL for double-quoted wrapper");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "double-quoted wrapper stripped incorrectly: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_function_wrapper_single_quote(void) {
    char *out = hola_cli_clean_suggest_result("bash('wpctl set-volume @DEFAULT_SINK@ +5%')");
    FAIL_IF(!out, "expected non-NULL for single-quoted wrapper");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "single-quoted wrapper stripped incorrectly: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_xml_tags(void) {
    char *out = hola_cli_clean_suggest_result(
        "<|tool_call><function name=\"bash\"><parameters>"
        "<query>ngrok tcp 5900</query></parameters></function>"
        "<|end▁of▁thinking｜>");
    FAIL_IF(!out, "expected non-NULL for XML tool call");
    FAIL_IF(strcmp(out, "ngrok tcp 5900") != 0,
            "XML tool call extracted incorrectly: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_think_block(void) {
    char *out = hola_cli_clean_suggest_result(
        "<think>I need to raise the volume.</think>\n"
        "wpctl set-volume @DEFAULT_SINK@ +5%");
    FAIL_IF(!out, "expected non-NULL after think block");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "think block stripped incorrectly: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_rejects_bare_shell_names(void) {
    static const char *names[] = {"bash", "sh", "zsh", "shell", "powershell", NULL};
    for (size_t i = 0; names[i]; i++) {
        char *out = hola_cli_clean_suggest_result(names[i]);
        FAIL_IF(out, "bare name '%s' should be rejected", names[i]);
    }
    return 0;
}

static int test_clean_keeps_first_line(void) {
    char *out = hola_cli_clean_suggest_result("wpctl set-volume @DEFAULT_SINK@ +5%\n# extra comment");
    FAIL_IF(!out, "expected non-NULL for multi-line output");
    FAIL_IF(strcmp(out, "wpctl set-volume @DEFAULT_SINK@ +5%") != 0,
            "first line not kept: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_skips_language_tag_line(void) {
    char *out = hola_cli_clean_suggest_result("bash\npactl set-sink-volume @DEFAULT_SINK@ +5%");
    FAIL_IF(!out, "expected non-NULL after language tag line");
    FAIL_IF(strcmp(out, "pactl set-sink-volume @DEFAULT_SINK@ +5%") != 0,
            "language tag line not skipped: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_extracts_command_assignment(void) {
    char *out = hola_cli_clean_suggest_result("command=\"pactl set-sink-volume @DEFAULT_SINK@ +5%\"");
    FAIL_IF(!out, "expected non-NULL for command= assignment");
    FAIL_IF(strcmp(out, "pactl set-sink-volume @DEFAULT_SINK@ +5%") != 0,
            "command= assignment not extracted: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_clean_extracts_json_command_field(void) {
    char *out = hola_cli_clean_suggest_result(
        "{\"name\":\"run_command\",\"arguments\":{\"command\":\"pactl set-sink-volume @DEFAULT_SINK@ +5%\"}}");
    FAIL_IF(!out, "expected non-NULL for JSON command field");
    FAIL_IF(strcmp(out, "pactl set-sink-volume @DEFAULT_SINK@ +5%") != 0,
            "JSON command field not extracted: %s", out ? out : "(null)");
    free(out);
    return 0;
}

static int test_command_exists_true(void) {

    FAIL_IF(!hola_cli_command_exists("/bin/sh"), "/bin/sh should exist");
    return 0;
}

static int test_command_exists_false(void) {
    FAIL_IF(hola_cli_command_exists("definitely_not_a_real_command_12345"),
            "fake command should not exist");
    return 0;
}

static int test_command_exists_rejects_garbage_token(void) {

    FAIL_IF(hola_cli_command_exists("foo; rm -rf /"),
            "command with semicolon should be rejected");
    return 0;
}

int main(void) {
    struct {
        const char *name;
        int (*fn)(void);
    } tests[] = {
        {"clean_plain_command", test_clean_plain_command},
        {"clean_fenced_code", test_clean_fenced_code},
        {"clean_fenced_with_language_header_only", test_clean_fenced_with_language_header_only},
        {"clean_function_wrapper_double_quote", test_clean_function_wrapper_double_quote},
        {"clean_function_wrapper_single_quote", test_clean_function_wrapper_single_quote},
        {"clean_xml_tags", test_clean_xml_tags},
        {"clean_think_block", test_clean_think_block},
        {"clean_rejects_bare_shell_names", test_clean_rejects_bare_shell_names},
        {"clean_keeps_first_line", test_clean_keeps_first_line},
        {"clean_skips_language_tag_line", test_clean_skips_language_tag_line},
        {"clean_extracts_command_assignment", test_clean_extracts_command_assignment},
        {"clean_extracts_json_command_field", test_clean_extracts_json_command_field},
        {"command_exists_true", test_command_exists_true},
        {"command_exists_false", test_command_exists_false},
        {"command_exists_rejects_garbage_token", test_command_exists_rejects_garbage_token},
    };

    size_t n = sizeof(tests) / sizeof(tests[0]);
    int failed = 0;
    for (size_t i = 0; i < n; i++) {
        int rc = tests[i].fn();
        if (rc == 0) {
            printf("PASS %s\n", tests[i].name);
        } else {
            fprintf(stderr, "FAIL %s\n", tests[i].name);
            failed++;
        }
    }

    if (failed) {
        fprintf(stderr, "%d test(s) failed\n", failed);
        return 1;
    }
    printf("All cli_helpers tests passed.\n");
    return 0;
}
