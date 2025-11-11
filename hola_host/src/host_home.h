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

#ifndef HOLA_HOST_HOME_H
#define HOLA_HOST_HOME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int hola_host_home_for_host_dir(const char *host_dir, char *out, size_t cap);

char *hola_host_home_sanitize_zshrc(const char *src, const char *hola_home);

char *hola_host_home_filter_gitconfig(const char *src);

char **hola_host_home_sandbox_env(const char *hola_home);
void hola_host_home_env_free(char **env);

#ifdef __cplusplus
}
#endif
#endif
