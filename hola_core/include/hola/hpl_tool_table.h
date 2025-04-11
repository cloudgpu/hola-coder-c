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

#ifndef HOLA_HPL_TOOL_TABLE_H
#define HOLA_HPL_TOOL_TABLE_H

#include <stddef.h>
#include "hola/hpl_types.h"
#include "hola/tool_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *name;
    char *abbrev;
    char *description;
    char *params;
} hpl_tool_row_t;

typedef struct {
    hpl_tool_row_t *rows;
    size_t count;
    char *format_guidance;
} hpl_tool_table_t;

void hpl_tool_table_init(hpl_tool_table_t *tbl);
void hpl_tool_table_free(hpl_tool_table_t *tbl);

int hpl_tool_table_build(hpl_tool_table_t *tbl,
                         const hola_tool_registry_t *registry,
                         hpl_provider_t provider,
                         const char *tool_parser_name);

char *hpl_tool_table_emit(const hpl_tool_table_t *tbl);
size_t hpl_tool_table_estimate_tokens(const hpl_tool_table_t *tbl);

#ifdef __cplusplus
}
#endif

#endif
