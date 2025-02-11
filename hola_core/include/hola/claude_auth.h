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

#ifndef HOLA_CLAUDE_AUTH_H
#define HOLA_CLAUDE_AUTH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *api_key;
    char *model;
    char *base_url;
    bool uses_auth_token;
    bool has_auth;
} hola_claude_auth_t;

int hola_claude_auth_load(hola_claude_auth_t *out);
bool hola_claude_auth_available(void);

const char *const *hola_claude_known_models(void);
char *hola_claude_last_model_load(void);
int hola_claude_last_model_save(const char *model);

void hola_claude_auth_free(hola_claude_auth_t *auth);

#ifdef __cplusplus
}
#endif

#endif
