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

#ifndef HOLA_VTTERM_H
#define HOLA_VTTERM_H

#include <stddef.h>
#include <stdbool.h>

char *vtterm_collapse_cr(const char *s);

typedef struct vtterm vtterm;

vtterm *vtterm_new(int cols, int rows);
void    vtterm_free(vtterm *vt);

void    vtterm_feed(vtterm *vt, const char *buf, size_t len);

bool    vtterm_saw_altscreen(const vtterm *vt);

char   *vtterm_render(const vtterm *vt, bool with_color);

#endif
