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

#ifndef HOLA_HOST_SANDBOX_H
#define HOLA_HOST_SANDBOX_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int hola_host_home_prepare(const char *hola_dir, const char *real_home, char *home_out, size_t cap);

int hola_host_roots_add(const char *hola_dir, const char *dir);

int hola_host_roots_remove(const char *hola_dir, const char *dir);

int hola_host_roots_list(const char *hola_dir, int (*fn)(void *ctx, const char *root), void *ctx);

int hola_host_dir_is_project_candidate(const char *real, const char *home);

#ifdef __cplusplus
}
#endif
#endif
