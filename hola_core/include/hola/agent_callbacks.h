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

#ifndef HOLA_AGENT_CALLBACKS_H
#define HOLA_AGENT_CALLBACKS_H

#include <stdbool.h>
#include "command_safety.h"
#include "tool.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_agent_callbacks {

    void (*on_stream_delta)(const char *text, void *userdata);
    void (*on_reasoning_delta)(const char *text, void *userdata);
    void (*on_tool_gen)(const char *tool_name, void *userdata);

    void (*on_tool_start)(const char *tool_name, const char *args_json, void *userdata);
    void (*on_tool_finish)(const char *tool_name, const hola_tool_result_t *result, void *userdata);

    void (*on_command_risk_detected)(const char *command,
                                      hola_command_risk_t risk,
                                      const char *risk_name,
                                      void *userdata);

    bool (*on_approval_required)(const char *command,
                                  hola_command_risk_t risk,
                                  const char *risk_name,
                                  void *userdata);

    void (*on_turn_start)(unsigned turn_number, void *userdata);
    void (*on_api_call)(void *userdata);
    void (*on_compression)(const char *summary, void *userdata);

    void (*on_fallback)(const char *new_provider, const char *new_model, void *userdata);

    void (*on_empty_response)(void *userdata);

    void (*on_rate_wait)(unsigned seconds, bool rate_limited, void *userdata);
} hola_agent_callbacks_t;

#ifdef __cplusplus
}
#endif

#endif
