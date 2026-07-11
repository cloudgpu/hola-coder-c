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

#ifndef HOLA_JSON_UTILS_H
#define HOLA_JSON_UTILS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HOLA_UTF_FLOOR,
    HOLA_UTF_CEIL
} hola_utf_edge_t;

size_t hola_utf8_sanitize(const char *s, size_t len, size_t pos, hola_utf_edge_t edge);

char *hola_utf8_valid_dup(const char *s);

struct cJSON;
char *hola_json_string_dup(const struct cJSON *obj, const char *key);

char *hola_json_repair(const char *raw);

#ifdef __cplusplus
}
#endif

#endif
