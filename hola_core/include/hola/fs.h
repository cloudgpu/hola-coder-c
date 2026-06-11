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

#ifndef HOLA_FS_H
#define HOLA_FS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

char *hola_read_file(const char *path, size_t max_bytes, size_t *len_out);

char *hola_read_file_prefix(const char *path, size_t max_bytes, size_t *len_out);

int hola_fs_mkdir_p(const char *path, mode_t mode);

bool hola_fs_is_file(const char *path);
bool hola_fs_is_dir(const char *path);

#ifdef __cplusplus
}
#endif

#endif
