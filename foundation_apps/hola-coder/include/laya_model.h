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

#ifndef HOLA_CODER_LAYA_MODEL_H
#define HOLA_CODER_LAYA_MODEL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *url;
    const char *relative_path;
} laya_model_file_t;

int laya_model_dir(char *out, size_t out_size);

int laya_model_ensure_file(const char *url,
                           const char *relative_path,
                           char *out_path,
                           size_t out_path_size,
                           char *error,
                           size_t error_size);

int laya_model_prepare(const laya_model_file_t *files,
                       size_t file_count,
                       char *error,
                       size_t error_size);

int laya_model_prepare_mirrored(const laya_model_file_t *files,
                                size_t file_count,
                                const char *mirror_base,
                                char *error,
                                size_t error_size);

int laya_model_cached(const laya_model_file_t *files, size_t file_count);

int laya_model_cached_in(const char *root,
                         const laya_model_file_t *files,
                         size_t file_count);

#ifdef __cplusplus
}
#endif

#endif
