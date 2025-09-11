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

#include "host_crypto.h"

#include "../third_party/tweetnacl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

int hola_host_random(void *buf, size_t n) {
#ifdef _WIN32
    return BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0 ? 0 : -1;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return -1;
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    return got == n ? 0 : -1;
#endif
}

void randombytes(unsigned char *x, unsigned long long n) {
    if (hola_host_random(x, (size_t)n) != 0) abort();
}

int hola_host_keypair_generate(hola_host_keypair_t *kp) {
    if (!kp) return -1;
    return crypto_box_keypair(kp->pub, kp->sec) == 0 ? 0 : -1;
}

int hola_host_keypair_from_secret(hola_host_keypair_t *kp, const uint8_t sec[HOLA_HOST_KEY_LEN]) {
    if (!kp || !sec) return -1;
    memcpy(kp->sec, sec, HOLA_HOST_KEY_LEN);
    return crypto_scalarmult_base(kp->pub, kp->sec) == 0 ? 0 : -1;
}

int hola_host_shared_key(uint8_t out[HOLA_HOST_KEY_LEN], const uint8_t sec[HOLA_HOST_KEY_LEN],
                         const uint8_t peer_pub[HOLA_HOST_KEY_LEN]) {
    uint8_t raw[HOLA_HOST_KEY_LEN];
    if (crypto_scalarmult(raw, sec, peer_pub) != 0) return -1;
    uint8_t acc = 0;
    for (int i = 0; i < HOLA_HOST_KEY_LEN; i++) acc |= raw[i];
    memset(raw, 0, sizeof raw);
    if (acc == 0) return -1;
    return crypto_box_beforenm(out, peer_pub, sec) == 0 ? 0 : -1;
}

size_t hola_host_sealed_len(size_t n) { return HOLA_HOST_NONCE_LEN + HOLA_HOST_MAC_LEN + n; }

int hola_host_seal_with_nonce(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t nonce[HOLA_HOST_NONCE_LEN],
                              const uint8_t *pt, size_t n, uint8_t **out, size_t *out_len) {
    if (!key || !nonce || (!pt && n) || !out || !out_len) return -1;
    size_t padded = crypto_box_ZEROBYTES + n;
    uint8_t *m = calloc(1, padded), *c = calloc(1, padded);
    uint8_t *res = malloc(hola_host_sealed_len(n));
    if (!m || !c || !res) { free(m); free(c); free(res); return -1; }
    if (n) memcpy(m + crypto_box_ZEROBYTES, pt, n);
    if (crypto_box_afternm(c, m, padded, nonce, key) != 0) { free(m); free(c); free(res); return -1; }
    memcpy(res, nonce, HOLA_HOST_NONCE_LEN);
    memcpy(res + HOLA_HOST_NONCE_LEN, c + crypto_box_BOXZEROBYTES, padded - crypto_box_BOXZEROBYTES);
    free(m);
    free(c);
    *out = res;
    *out_len = hola_host_sealed_len(n);
    return 0;
}

int hola_host_seal(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t *pt, size_t n, uint8_t **out,
                   size_t *out_len) {
    uint8_t nonce[HOLA_HOST_NONCE_LEN];
    if (hola_host_random(nonce, sizeof nonce) != 0) return -1;
    return hola_host_seal_with_nonce(key, nonce, pt, n, out, out_len);
}

int hola_host_open(const uint8_t key[HOLA_HOST_KEY_LEN], const uint8_t *in, size_t in_len, uint8_t **out,
                   size_t *out_len) {
    if (!key || !in || !out || !out_len || in_len < HOLA_HOST_NONCE_LEN + HOLA_HOST_MAC_LEN) return -1;
    size_t body = in_len - HOLA_HOST_NONCE_LEN;
    size_t padded = crypto_box_BOXZEROBYTES + body;
    uint8_t *c = calloc(1, padded), *m = calloc(1, padded + 1);
    if (!c || !m) { free(c); free(m); return -1; }
    memcpy(c + crypto_box_BOXZEROBYTES, in + HOLA_HOST_NONCE_LEN, body);
    if (crypto_box_open_afternm(m, c, padded, in, key) != 0) { free(c); free(m); return -1; }
    size_t n = padded - crypto_box_ZEROBYTES;
    memmove(m, m + crypto_box_ZEROBYTES, n);
    m[n] = '\0';
    free(c);
    *out = m;
    *out_len = n;
    return 0;
}
