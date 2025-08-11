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

#ifndef HOLA_HOLA_DIR_H
#define HOLA_HOLA_DIR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

const char *hola_home_dir(void);

char *hola_dir_find_project_root(const char *start_dir);

bool hola_dir_is_scratch(const char *path);

int hola_dir_ensure(const char *root);

const char *hola_dir_get_snapshots_path(void);
const char *hola_dir_get_tasks_path(void);
const char *hola_dir_get_config_path(void);
const char *hola_dir_get_project_md_path(void);

#ifdef __cplusplus
}
#endif

#endif
