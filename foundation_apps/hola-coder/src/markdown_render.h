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

#ifndef HOLA_MARKDOWN_RENDER_H
#define HOLA_MARKDOWN_RENDER_H

#include "prompt_theme.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    hola_theme_t theme;
    int width;
    bool hyperlinks;
    bool label;
} hola_md_options_t;

typedef struct hola_md hola_md_t;

hola_md_t *hola_md_new(const hola_md_options_t *options);
void hola_md_free(hola_md_t *m);

char *hola_md_feed(hola_md_t *m, const char *text, size_t len);

char *hola_md_finish(hola_md_t *m);

unsigned hola_md_words(const hola_md_t *m);

bool hola_md_looks_structured(const char *text);

bool hola_md_detect_hyperlinks(const char *override, const char *term, const char *term_program, const char *vte_version,
                               bool kitty_window, bool wt_session);

#ifdef __cplusplus
}
#endif
#endif
