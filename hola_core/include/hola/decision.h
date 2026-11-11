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

#ifndef HOLA_DECISION_H
#define HOLA_DECISION_H

#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*hola_decider_fn)(const char *request_json,
                               char **result_json,
                               void *userdata);

void hola_decision_set_provider(hola_decider_fn fn, void *userdata);

typedef const char *(*hola_decision_status_fn)(void);
void hola_decision_set_status(hola_decision_status_fn fn);

void hola_decision_claim(hola_decider_fn fn, void *userdata, hola_decision_status_fn status);
const char *hola_decision_status(void);

int hola_decision_available(void);

int hola_decision_ask(const char *request_json, char **result_json);

cJSON *hola_decision_question(const cJSON *state, const char *name,
                              const char *type, const char *instructions,
                              const char *const *criteria);

#ifdef __cplusplus
}
#endif

#endif
