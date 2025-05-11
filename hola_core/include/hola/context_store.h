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

#ifndef HOLA_CONTEXT_STORE_H
#define HOLA_CONTEXT_STORE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_context_store hola_context_store_t;

hola_context_store_t *hola_context_store_open(const char *project_root);
void hola_context_store_close(hola_context_store_t *store);

char *hola_context_store_add(hola_context_store_t *store,
                             const char *kind,
                             const char *source,
                             const char *scope,
                             const char *content);

char *hola_context_store_search(hola_context_store_t *store,
                                const char *query,
                                const char *scope,
                                unsigned limit,
                                size_t excerpt_bytes);

char *hola_context_store_get(hola_context_store_t *store,
                             const char *id,
                             size_t max_bytes);

#ifdef __cplusplus
}
#endif

#endif
