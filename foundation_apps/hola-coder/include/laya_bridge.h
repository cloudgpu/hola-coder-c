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

#ifndef HOLA_CODER_LAYA_BRIDGE_H
#define HOLA_CODER_LAYA_BRIDGE_H

#include <stddef.h>

#ifdef _WIN32
#  ifdef HOLA_LAYA_BUILD
#    define HOLA_LAYA_API __declspec(dllexport)
#  else
#    define HOLA_LAYA_API __declspec(dllimport)
#  endif
#else
#  define HOLA_LAYA_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_laya_runtime hola_laya_runtime_t;

HOLA_LAYA_API hola_laya_runtime_t *hola_laya_create(const char *model_dir,
                                                     char *error,
                                                     size_t error_size);

HOLA_LAYA_API int hola_laya_predict(hola_laya_runtime_t *runtime,
                                    const char *request_json,
                                    char **result_json,
                                    char *error,
                                    size_t error_size);

HOLA_LAYA_API const char *hola_laya_backend_name(hola_laya_runtime_t *runtime);
HOLA_LAYA_API const char *hola_laya_device_name(hola_laya_runtime_t *runtime);
HOLA_LAYA_API void hola_laya_free_result(char *result_json);
HOLA_LAYA_API void hola_laya_destroy(hola_laya_runtime_t *runtime);

#ifdef __cplusplus
}
#endif

#endif
