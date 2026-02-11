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
#include "hola/user_input.h"

#include <stdlib.h>
#include <string.h>

static const char *g_seen_questions;
static void *g_seen_userdata;
static int g_calls;

static int answering_handler(const char *questions_json, char **answers_json, void *userdata) {
    g_seen_questions = questions_json;
    g_seen_userdata = userdata;
    g_calls++;
    *answers_json = strdup("{\"answers\":{\"q1\":{\"answers\":[\"A\"]}}}");
    return 0;
}

static int failing_handler(const char *questions_json, char **answers_json, void *userdata) {
    (void)questions_json; (void)answers_json; (void)userdata;
    g_calls++;
    return -1;
}

TEST(no_handler_returns_minus_one) {
    hola_user_input_set_handler(NULL, NULL);
    char *answers = NULL;
    ASSERT_EQ(hola_user_input_ask("[]", &answers), -1);
    ASSERT_NULL(answers);
}

TEST(handler_answers_are_returned) {
    static int marker;
    g_calls = 0;
    hola_user_input_set_handler(answering_handler, &marker);
    char *answers = NULL;
    ASSERT_EQ(hola_user_input_ask("[{\"id\":\"q1\"}]", &answers), 0);
    ASSERT_NOT_NULL(answers);
    ASSERT_STREQ(answers, "{\"answers\":{\"q1\":{\"answers\":[\"A\"]}}}");
    ASSERT_STREQ(g_seen_questions, "[{\"id\":\"q1\"}]");
    ASSERT_TRUE(g_seen_userdata == &marker);
    ASSERT_EQ(g_calls, 1);
    free(answers);
    hola_user_input_set_handler(NULL, NULL);
}

TEST(handler_failure_propagates) {
    g_calls = 0;
    hola_user_input_set_handler(failing_handler, NULL);
    char *answers = NULL;
    ASSERT_EQ(hola_user_input_ask("[]", &answers), -1);
    ASSERT_NULL(answers);
    ASSERT_EQ(g_calls, 1);
    hola_user_input_set_handler(NULL, NULL);
}

TEST(null_arguments_are_rejected) {
    hola_user_input_set_handler(answering_handler, NULL);
    char *answers = NULL;
    ASSERT_EQ(hola_user_input_ask(NULL, &answers), -1);
    ASSERT_EQ(hola_user_input_ask("[]", NULL), -1);
    hola_user_input_set_handler(NULL, NULL);
}

int main(void) {
    RUN_TEST(no_handler_returns_minus_one);
    RUN_TEST(handler_answers_are_returned);
    RUN_TEST(handler_failure_propagates);
    RUN_TEST(null_arguments_are_rejected);
    return REPORT();
}
