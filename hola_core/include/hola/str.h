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

#ifndef HOLA_STR_H
#define HOLA_STR_H

#ifdef __cplusplus
extern "C" {
#endif

char **hola_str_array_dup(const char *const *src);

void hola_str_array_free(char **arr);

int hola_str_array_contains(const char *const *arr, const char *s);
int hola_str_array_add(char ***arr, const char *s);
void hola_str_array_remove(char **arr, const char *s);

char *hola_str_trim(char *s);

#ifdef __cplusplus
}
#endif

#endif
