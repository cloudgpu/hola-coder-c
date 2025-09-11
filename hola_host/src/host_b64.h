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

#ifndef HOLA_HOST_B64_H
#define HOLA_HOST_B64_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t hola_host_b64_encoded_len(size_t n);

char *hola_host_b64_encode(const uint8_t *data, size_t n);

char *hola_host_b64url_encode(const uint8_t *data, size_t n);

uint8_t *hola_host_b64_decode_strict(const char *s, size_t *out_len);

uint8_t *hola_host_b64_decode(const char *s, size_t *out_len);

#ifdef __cplusplus
}
#endif
#endif
