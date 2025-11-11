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

#ifndef HOLA_HOST_POLICY_H
#define HOLA_HOST_POLICY_H

#include "host_session.h"
#include "host_store.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_HOST_OUTSIDE_SHARED_MSG \
    "That folder is outside the folders this computer shares. On that computer run: hola-coder host allow <folder>"

typedef struct hola_host_policy hola_host_policy_t;

hola_host_policy_t *hola_host_policy_open(const char *host_dir, const char *hola_home);
void hola_host_policy_free(hola_host_policy_t *p);
const char *hola_host_policy_home(const hola_host_policy_t *p);

int hola_host_policy_add(hola_host_policy_t *p, const char *dir);
int hola_host_policy_remove(hola_host_policy_t *p, const char *dir);

int hola_host_policy_allows(hola_host_policy_t *p, const char *path);

int hola_host_policy_check(hola_host_policy_t *p, hola_host_store_t *store, const char *path);

int hola_host_policy_for_each_root(hola_host_policy_t *p, int (*fn)(void *ctx, const char *root), void *ctx);

hola_host_policy_t *hola_host_session_policy(hola_host_session_t *s);

int hola_host_session_path_allowed(hola_host_session_t *s, const char *path);

#ifdef __cplusplus
}
#endif
#endif
