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

#ifndef HOLA_HOST_TIMELINE_MAP_H
#define HOLA_HOST_TIMELINE_MAP_H

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_host_map hola_host_map_t;

hola_host_map_t *hola_host_map_new(void);
void hola_host_map_free(hola_host_map_t *m);

int hola_host_map_notification(hola_host_map_t *m, const cJSON *notification, cJSON *out);

#ifdef __cplusplus
}
#endif
#endif
