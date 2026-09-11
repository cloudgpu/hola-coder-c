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

#ifndef HOLA_CODER_TOOL_ROUTER_H
#define HOLA_CODER_TOOL_ROUTER_H

#include <stdbool.h>
#include "cJSON.h"

typedef struct hola_tool_router hola_tool_router_t;

hola_tool_router_t *hola_tool_router_open(const char *profile_name, const char *project_root, bool quiet);
void hola_tool_router_close(hola_tool_router_t *router);
char **hola_tool_router_select(const char *request, const cJSON *catalog, void *router);
char *hola_tool_router_prompt(const char *request, const cJSON *catalog);
char **hola_tool_router_parse(const char *reply, const cJSON *catalog, unsigned *invented);

#endif
