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

#ifndef HOLA_CLI_HELPERS_H
#define HOLA_CLI_HELPERS_H

#ifdef __cplusplus
extern "C" {
#endif

char *hola_cli_read_file(const char *path);

int hola_cli_tee_output(const char *path);

char *hola_cli_clean_suggest_result(const char *raw);

int hola_cli_command_exists(const char *cmd);

int hola_cli_color_enabled(void);

int hola_cli_stdout_color_enabled(void);

const char *hola_cli_colorize(const char *sgr_code, const char *text);

#define HOLA_SGR_DIM     "2"
#define HOLA_SGR_RED     "31"
#define HOLA_SGR_GREEN   "32"
#define HOLA_SGR_YELLOW  "33"
#define HOLA_SGR_CYAN    "36"
#define HOLA_SGR_MAGENTA "35"
#define HOLA_SGR_BLUE    "34"

#ifdef __cplusplus
}
#endif

#endif
