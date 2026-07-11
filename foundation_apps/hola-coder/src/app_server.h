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

#ifndef HOLA_CODER_APP_SERVER_H
#define HOLA_CODER_APP_SERVER_H

#include "hola/agent_config.h"
#include "hola/provider.h"
#include "hola/session_db.h"
#include "hola/skills.h"
#include "hola/tool_registry.h"

#include <stdio.h>

int hola_app_server_run_io(const hola_agent_config_t *config,
                           hola_tool_registry_t *registry,
                           hola_provider_t *provider,
                           hola_session_db_t *db,
                           const hola_skills_t *skills,
                           const char *active_profile,
                           FILE *in, FILE *out);

void hola_app_server_print_startup_config(FILE *out);

int hola_app_server_run(const hola_agent_config_t *config,
                        hola_tool_registry_t *registry,
                        hola_provider_t *provider,
                        hola_session_db_t *db,
                        const hola_skills_t *skills,
                        const char *active_profile);

#endif
