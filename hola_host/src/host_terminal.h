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

#ifndef HOLA_HOST_TERMINAL_H
#define HOLA_HOST_TERMINAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_term hola_term_t;
typedef struct hola_term_mgr hola_term_mgr_t;

#define HOLA_TERM_MAX_TERMINALS 16
#define HOLA_TERM_REPLAY_BYTES (1024 * 1024)

typedef void (*hola_term_output_fn)(void *ctx, const char *term_id,
                                    const unsigned char *data, size_t len, unsigned long long end);

typedef void (*hola_term_exit_fn)(void *ctx, const char *term_id, int exit_code);

hola_term_mgr_t *hola_term_mgr_new(hola_term_output_fn out,
                                   hola_term_exit_fn on_exit,
                                   void *ctx);

void hola_term_mgr_free(hola_term_mgr_t *m);

int hola_term_create(hola_term_mgr_t *m, const char *cwd,
                     const char *const *argv, int cols, int rows,
                     char id_out[37], char *err, size_t errcap);

int hola_term_write(hola_term_mgr_t *m, const char *id,
                    const void *data, size_t len);

int hola_term_resize(hola_term_mgr_t *m, const char *id, int cols, int rows);

int hola_term_kill(hola_term_mgr_t *m, const char *id);

long hola_term_replay(hola_term_mgr_t *m, const char *id,
                      unsigned char *dst, size_t cap);

long hola_term_replay_at(hola_term_mgr_t *m, const char *id,
                         unsigned char *dst, size_t cap, unsigned long long *end);

int hola_term_count(hola_term_mgr_t *m);

#ifdef __cplusplus
}
#endif

#endif
