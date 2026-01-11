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

#ifndef HOLA_TOOL_CARD_H
#define HOLA_TOOL_CARD_H

#include "prompt_theme.h"
#include "cJSON.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    hola_theme_t theme;
    int width;
} hola_card_options_t;

char *hola_card_open(const hola_card_options_t *o, const char *kind, const char *title);

const char *hola_card_bar(const hola_card_options_t *o, char *buf, size_t n);

char *hola_card_close(const hola_card_options_t *o, bool ok, const char *time_text, const char *detail);

char *hola_card_args_line(const hola_card_options_t *o, const cJSON *args, int max_len);

char *hola_card_result_preview(const char *content, int max_lines, int width);

const char *hola_card_kind(const char *tool_name, bool is_shell, bool is_edit, bool is_explore);

char *hola_card_title(const char *tool_name, const cJSON *args);

#ifdef __cplusplus
}
#endif
#endif
