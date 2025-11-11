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

#ifndef HOLA_HOST_BACKEND_H
#define HOLA_HOST_BACKEND_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_backend hola_host_backend_t;

typedef void (*hola_host_backend_line_fn)(void *user, const char *line, size_t len);

typedef void (*hola_host_backend_exit_fn)(void *user);

struct hola_host_backend {

    int (*send_line)(hola_host_backend_t *b, const char *line, size_t len);

    void (*destroy)(hola_host_backend_t *b);
};

hola_host_backend_t *hola_host_backend_spawn(const char *const argv[], const char *cwd, const char *const env[],
                                             hola_host_backend_line_fn on_line, hola_host_backend_exit_fn on_exit,
                                             void *user);

hola_host_backend_t *hola_host_backend_spawn_env(const char *const argv[], const char *cwd, const char *const env[],
                                                 int replace_env, hola_host_backend_line_fn on_line,
                                                 hola_host_backend_exit_fn on_exit, void *user);

#ifdef __cplusplus
}
#endif
#endif
