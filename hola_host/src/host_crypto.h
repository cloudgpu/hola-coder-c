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

#ifndef HOLA_HOST_CRYPTO_H
#define HOLA_HOST_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_HOST_KEY_LEN 32
#define HOLA_HOST_NONCE_LEN 24
#define HOLA_HOST_MAC_LEN 16

typedef struct {
    uint8_t pub[HOLA_HOST_KEY_LEN];
    uint8_t sec[HOLA_HOST_KEY_LEN];
} hola_host_keypair_t;

int hola_host_random(void *buf, size_t n);

int hola_host_keypair_generate(hola_host_keypair_t *kp);

int hola_host_keypair_from_secret(hola_host_keypair_t *kp, const uint8_t sec[HOLA_HOST_KEY_LEN]);

int hola_host_shared_key(uint8_t out[HOLA_HOST_KEY_LEN], const uint8_t sec[HOLA_HOST_KEY_LEN],
                         const uint8_t peer_pub[HOLA_HOST_KEY_LEN]);

size_t hola_host_sealed_len(size_t n);

int hola_host_seal(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t *pt, size_t n, uint8_t **out,
                   size_t *out_len);

int hola_host_seal_with_nonce(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t nonce[HOLA_HOST_NONCE_LEN],
                              const uint8_t *pt, size_t n, uint8_t **out, size_t *out_len);

int hola_host_open(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t *in, size_t in_len, uint8_t **out,
                   size_t *out_len);

#ifdef __cplusplus
}
#endif
#endif
