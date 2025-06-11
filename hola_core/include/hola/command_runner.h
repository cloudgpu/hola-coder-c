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

#ifndef HOLA_COMMAND_RUNNER_H
#define HOLA_COMMAND_RUNNER_H

#include "hola/command_safety.h"
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*hola_command_approval_cb_t)(const char *command,
                                            hola_command_risk_t risk,
                                            const char *reason,
                                            void *userdata);

typedef struct hola_command_options {
    const char *cwd;
    char **env;
    unsigned timeout_ms;
    size_t max_output_bytes;
    bool capture_stderr;
    hola_command_risk_t risk;
    bool block_dangerous;
    bool require_approval;
    hola_command_approval_cb_t on_approval_required;
    void *approval_userdata;
} hola_command_options_t;

typedef struct hola_command_result {
    int exit_code;
    char *output;
    size_t output_len;
    bool truncated;
    bool timed_out;
    bool killed;
    bool blocked;
    hola_command_risk_t risk;
    char *blocked_reason;
    unsigned runtime_ms;
} hola_command_result_t;

static inline hola_command_options_t hola_command_options_default(void) {
    hola_command_options_t o = {0};
    o.timeout_ms = 30u * 60u * 1000u;
    o.max_output_bytes = 128 * 1024;
    o.capture_stderr = true;
    o.risk = HOLA_RISK_LOW;
    o.block_dangerous = true;
    o.require_approval = false;
    o.on_approval_required = NULL;
    o.approval_userdata = NULL;
    return o;
}

void hola_command_result_free(hola_command_result_t *r);

hola_command_result_t *hola_command_run(const char *command,
                                        const hola_command_options_t *options);

bool hola_command_exists(const char *cmd);

char *hola_command_first_token(const char *cmdline);

#ifdef __cplusplus
}
#endif

#endif
