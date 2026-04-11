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

#ifndef HOLA_STRBUF_H
#define HOLA_STRBUF_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    bool failed;
} hola_sb_t;

void hola_sb_init(hola_sb_t *sb);

int hola_sb_add(hola_sb_t *sb, const char *s);

int hola_sb_addn(hola_sb_t *sb, const char *s, size_t n);

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
int hola_sb_addf(hola_sb_t *sb, const char *fmt, ...);

char *hola_sb_take(hola_sb_t *sb);

void hola_sb_free(hola_sb_t *sb);

#ifdef __cplusplus
}
#endif

#endif
