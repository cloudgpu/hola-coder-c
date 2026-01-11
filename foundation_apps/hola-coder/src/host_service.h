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

#ifndef HOLA_CODER_HOST_SERVICE_H
#define HOLA_CODER_HOST_SERVICE_H

#include <stddef.h>

int hola_host_service_render(char *out, size_t cap, const char *exe, const char *home_dir, const char *plugin_dir, int macos);

int hola_host_service_install(const char *exe, const char *plugin_dir, char *msg, size_t msgcap);

int hola_host_service_uninstall(char *msg, size_t msgcap);

int hola_host_service_installed(void);

int hola_host_service_control(int start, char *msg, size_t msgcap);

#endif
