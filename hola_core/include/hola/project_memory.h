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

#ifndef HOLA_PROJECT_MEMORY_H
#define HOLA_PROJECT_MEMORY_H

#include "agent_config.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_project_memory {
    char *root;
    char *config_path;
    char *project_md_path;

    char *model;
    float temperature;
    bool temperature_set;
    char **enabled_toolsets;
    char **disabled_toolsets;
    bool auto_plan;
    bool allow_sudo;
    bool allow_network;
    bool require_approval_for_writes;
    bool require_approval_for_medium_risk;
    bool require_approval_for_high_risk;
    bool block_dangerous;

    char *verify_command;

    char *project_md;
} hola_project_memory_t;

int hola_project_memory_load(const char *project_root,
                             hola_project_memory_t *out);

void hola_project_memory_apply_to_config(const hola_project_memory_t *mem,
                                         hola_agent_config_t *cfg);

char *hola_project_memory_active_plan_text(const char *project_root,
                                             const char *session_id);

void hola_project_memory_free(hola_project_memory_t *mem);

#ifdef __cplusplus
}
#endif

#endif
