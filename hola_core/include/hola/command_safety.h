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

#ifndef HOLA_COMMAND_SAFETY_H
#define HOLA_COMMAND_SAFETY_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum hola_command_risk {
    HOLA_RISK_SAFE = 0,
    HOLA_RISK_LOW,
    HOLA_RISK_MEDIUM,
    HOLA_RISK_HIGH,
    HOLA_RISK_DANGEROUS
} hola_command_risk_t;

hola_command_risk_t hola_command_classify(const char *command);

const char *hola_command_risk_name(hola_command_risk_t risk);

bool hola_command_risk_needs_approval(hola_command_risk_t risk);

char *hola_command_redact_secrets(const char *command);

char *hola_shell_quote(const char *arg);

#ifdef __cplusplus
}
#endif

#endif
