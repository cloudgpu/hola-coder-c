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

#ifndef HOLA_HPL_FRAME_H
#define HOLA_HPL_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include "task_planner.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_HPL_FRAME_TRAIL_MAX 16
#define HOLA_HPL_FRAME_DEFAULT_TOKENS 800
#define HOLA_HPL_FRAME_OUTCOME_MAX 80
#define HOLA_HPL_FRAME_CHANGED_MAX 10

typedef struct hola_hpl_frame hola_hpl_frame_t;

hola_hpl_frame_t *hola_hpl_frame_new(void);
void hola_hpl_frame_free(hola_hpl_frame_t *frame);

void hola_hpl_frame_reset(hola_hpl_frame_t *frame);

void hola_hpl_frame_record(hola_hpl_frame_t *frame,
                           const char *tool,
                           const char *arguments_json,
                           bool ok,
                           const char *result_text,
                           bool changed,
                           bool shell);

void hola_hpl_frame_outcome(const char *result_text, char *out, size_t cap);

unsigned hola_hpl_frame_total(const hola_hpl_frame_t *frame);

char *hola_hpl_frame_render(const hola_hpl_frame_t *frame,
                            const char *goal,
                            const char *now,
                            const hola_task_plan_t *plan,
                            const char *const *plan_tools,
                            const char *const *history_tools,
                            unsigned max_tokens);

#ifdef __cplusplus
}
#endif

#endif
