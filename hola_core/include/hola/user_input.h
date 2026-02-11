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

#ifndef HOLA_USER_INPUT_H
#define HOLA_USER_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*hola_user_input_fn)(const char *questions_json,
                                  char **answers_json,
                                  void *userdata);

void hola_user_input_set_handler(hola_user_input_fn fn, void *userdata);

int hola_user_input_available(void);

int hola_user_input_ask(const char *questions_json, char **answers_json);

#ifdef __cplusplus
}
#endif

#endif
