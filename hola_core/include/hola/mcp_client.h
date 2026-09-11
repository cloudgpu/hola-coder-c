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

#ifndef HOLA_MCP_CLIENT_H
#define HOLA_MCP_CLIENT_H

#include "cJSON.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_mcp_server hola_mcp_server_t;

hola_mcp_server_t *hola_mcp_server_spawn(const char *command,
                                          char **args,
                                          char **env,
                                          const char *name);

hola_mcp_server_t *hola_mcp_server_connect_http(const char *url,
                                                 char **headers,
                                                 const char *name);

void hola_mcp_server_stop(hola_mcp_server_t *server);

bool hola_mcp_server_alive(const hola_mcp_server_t *server);

int hola_mcp_server_initialize(hola_mcp_server_t *server);

cJSON *hola_mcp_server_list_tools(hola_mcp_server_t *server);

cJSON *hola_mcp_server_call_tool(hola_mcp_server_t *server,
                                  const char *tool_name,
                                  const cJSON *arguments);

cJSON *hola_mcp_server_call_tool_cancellable(hola_mcp_server_t *server,
                                              const char *tool_name,
                                              const cJSON *arguments,
                                              bool (*cancelled)(void *),
                                              void *cancel_userdata);

const char *hola_mcp_server_last_error(const hola_mcp_server_t *server);

void hola_mcp_merge_config_file(cJSON *servers, const char *path);

#ifdef __cplusplus
}
#endif

#endif
