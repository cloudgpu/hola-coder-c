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

#ifndef HOLA_CODER_LAYA_DEFAULT_MODEL_H
#define HOLA_CODER_LAYA_DEFAULT_MODEL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_LAYA_MODEL_REPOSITORY "convaiinnovations/laya"
#define HOLA_LAYA_MODEL_REVISION "1c5edc17a7acd8701df6fc341c0d179f1c62c982"

#define HOLA_LAYA_MODEL_REVISION_SHORT "1c5edc17a7ac"
#define HOLA_LAYA_MODEL_VARIANT "typed-decisions"

int laya_default_model_prepare(char *out_dir,
                               size_t out_dir_size,
                               char *error,
                               size_t error_size);

int laya_default_model_cached(void);

void laya_default_model_set_anchor(const char *file_path);

#ifdef __cplusplus
}
#endif

#endif
