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

static bool approve_all(const char *command,
                        hola_command_risk_t risk,
                        const char *reason,
                        void *userdata) {
    (void)command; (void)risk; (void)reason;
    int *count = (int *)userdata;
    if (count) (*count)++;
    return true;
}

static bool deny_all(const char *command,
                     hola_command_risk_t risk,
                     const char *reason,
                     void *userdata) {
    (void)command; (void)risk; (void)reason;
    int *count = (int *)userdata;
    if (count) (*count)++;
    return false;
}

TEST(callback_approves_runs_command) {
    int called = 0;
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_HIGH;
    opt.on_approval_required = approve_all;
    opt.approval_userdata = &called;

    hola_command_result_t *res = hola_command_run("echo ok", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(called, 1);
    ASSERT_FALSE(res->blocked);
    ASSERT_EQ(res->exit_code, 0);
    ASSERT_TRUE(strstr(res->output, "ok") != NULL);
    hola_command_result_free(res);
}

TEST(callback_denies_blocks_command) {
    int called = 0;
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_MEDIUM;
    opt.on_approval_required = deny_all;
    opt.approval_userdata = &called;

    hola_command_result_t *res = hola_command_run("echo nope", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(called, 1);
    ASSERT_TRUE(res->blocked);
    ASSERT_EQ(res->exit_code, -1);
    ASSERT_STREQ(res->blocked_reason, "approval denied by callback");
    hola_command_result_free(res);
}

TEST(require_approval_without_callback_blocks) {
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_HIGH;
    opt.require_approval = true;

    hola_command_result_t *res = hola_command_run("echo nope", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_TRUE(res->blocked);
    ASSERT_EQ(res->exit_code, -1);
    ASSERT_TRUE(strstr(res->blocked_reason, "no callback was provided") != NULL);
    hola_command_result_free(res);
}

TEST(low_risk_does_not_invoke_callback) {
    int called = 0;
    hola_command_options_t opt = hola_command_options_default();
    opt.risk = HOLA_RISK_LOW;
    opt.on_approval_required = approve_all;
    opt.approval_userdata = &called;

    hola_command_result_t *res = hola_command_run("echo low", &opt);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(called, 0);
    ASSERT_FALSE(res->blocked);
    hola_command_result_free(res);
}

int main(void) {
    RUN_TEST(callback_approves_runs_command);
    RUN_TEST(callback_denies_blocks_command);
    RUN_TEST(require_approval_without_callback_blocks);
    RUN_TEST(low_risk_does_not_invoke_callback);
    return REPORT();
}
