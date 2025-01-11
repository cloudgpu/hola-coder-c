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

#ifndef HOLA_PATH_SAFETY_H
#define HOLA_PATH_SAFETY_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int hola_path_find_project_root(const char *start_path, char *out, size_t out_size);

int hola_path_normalize(const char *path, char *out, size_t out_size);

bool hola_path_within_root(const char *path, const char *root);

bool hola_path_is_binary(const char *path);

bool hola_path_is_safe(const char *path, const char *root,
                       char *err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
