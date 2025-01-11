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

#ifndef HOLA_FILE_EDITOR_H
#define HOLA_FILE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_file_editor_result {
    bool success;
    char *path;
    char *snapshot_id;
    char *diff;
    char *error;
    size_t bytes_written;
} hola_file_editor_result_t;

hola_file_editor_result_t *hola_file_editor_read(const char *path, size_t max_bytes);

hola_file_editor_result_t *hola_file_editor_write(const char *path,
                                                  const char *content,
                                                  const char *task_id);

hola_file_editor_result_t *hola_file_editor_edit(const char *path,
                                                 const char *old_string,
                                                 const char *new_string,
                                                 const char *task_id);

hola_file_editor_result_t *hola_file_editor_apply_patch(const char *path,
                                                        const char *patch_text,
                                                        const char *task_id);

void hola_file_editor_result_free(hola_file_editor_result_t *res);

#ifdef __cplusplus
}
#endif

#endif
