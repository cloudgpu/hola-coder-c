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

#ifndef HOLA_ENV_H
#define HOLA_ENV_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool hola_env_bool(const char *name, bool fallback);

const char *hola_env_get(const char *name);
void hola_env_set_default(const char *name, const char *value);

unsigned hola_env_uint_range(const char *name, unsigned fallback,
                             unsigned lo, unsigned hi);

unsigned hola_env_uint_positive(const char *name, unsigned fallback);

#ifdef __cplusplus
}
#endif

#endif
