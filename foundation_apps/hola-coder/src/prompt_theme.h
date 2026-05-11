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

#ifndef HOLA_PROMPT_THEME_H
#define HOLA_PROMPT_THEME_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { HOLA_DEPTH_NONE = 0, HOLA_DEPTH_16, HOLA_DEPTH_256, HOLA_DEPTH_TRUE } hola_depth_t;

typedef enum {
    HOLA_COLOR_BRAND, HOLA_COLOR_PATH, HOLA_COLOR_GIT, HOLA_COLOR_DIM, HOLA_COLOR_FRAME, HOLA_COLOR_ERR, HOLA_COLOR_HI,
    HOLA_COLOR_METER, HOLA_COLOR_METER_OFF, HOLA_COLOR_W1, HOLA_COLOR_W2, HOLA_COLOR_W3,
    HOLA_COLOR_CODE_BG, HOLA_COLOR_INLINE_BG, HOLA_COLOR_COUNT
} hola_color_t;

typedef struct {
    hola_depth_t depth;
    bool light;
    int width;
} hola_theme_t;

hola_theme_t hola_theme_detect(bool color_enabled, const char *colorterm, const char *term,
                               const char *hola_theme, const char *colorfgbg, int width);

typedef struct {
    const char *version;
    const char *model;
    const char *profile;
    const char *api;
    const char *host;
    const char *project;
    const char *session;
    const char *session_note;
} hola_banner_info_t;

size_t hola_theme_banner(const hola_theme_t *t, const hola_banner_info_t *b, char *out, size_t cap);

typedef struct {
    const char *project;
    const char *branch;
    bool dirty;
    const char *model;
    unsigned ctx_used;
    unsigned ctx_budget;
    long last_turn_ms;
    int last_tool_calls;
    unsigned long sess_in;
    unsigned long sess_out;
    unsigned long sess_workers;
    unsigned long sess_cached;
    bool cache_reported;
    unsigned long last_in;
    unsigned long last_cached;
    const char *last_status;
    const char *note;
} hola_prompt_info_t;

size_t hola_theme_prompt(const hola_theme_t *t, const hola_prompt_info_t *p, char *out, size_t cap);

size_t hola_theme_prompt_line(const hola_theme_t *t, bool failed, char *out, size_t cap);

size_t hola_theme_sgr(const hola_theme_t *t, hola_color_t role, bool bold, char *out, size_t cap);

size_t hola_theme_bar(const hola_theme_t *t, char *out, size_t cap);

void hola_theme_fmt_duration_ms(unsigned long ms, char *out, size_t n);

#ifdef __cplusplus
}
#endif
#endif
