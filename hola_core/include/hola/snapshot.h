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

#ifndef HOLA_SNAPSHOT_H
#define HOLA_SNAPSHOT_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_snapshot_options {
    const char *project_root;
    const char *task_id;
    const char *action;
    const char *diff;
    size_t max_file_bytes;
    bool skip_binary;
} hola_snapshot_options_t;

char *hola_snapshot_take(const hola_snapshot_options_t *opt,
                         const char *const *files,
                         size_t file_count);

char *hola_snapshot_rollback(const char *project_root, const char *snapshot_id);

char *hola_snapshot_list(const char *project_root);

#ifdef __cplusplus
}
#endif

#endif
