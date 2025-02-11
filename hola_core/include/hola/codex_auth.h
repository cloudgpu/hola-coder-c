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

#ifndef HOLA_CODEX_AUTH_H
#define HOLA_CODEX_AUTH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *access_token;
    char *refresh_token;
    char *account_id;
    char *model;
    char *base_url;
    bool has_auth;
    bool token_refreshed;
} hola_codex_auth_t;

int hola_codex_auth_load(hola_codex_auth_t *out);

const char *const *hola_codex_known_models(void);

char *hola_codex_last_model_load(void);
int hola_codex_last_model_save(const char *model);

bool hola_codex_auth_available(void);

bool hola_codex_token_is_expired(const char *jwt, int skew_seconds);

int hola_codex_token_refresh(hola_codex_auth_t *auth);

void hola_codex_auth_free(hola_codex_auth_t *auth);

#ifdef __cplusplus
}
#endif

#endif
