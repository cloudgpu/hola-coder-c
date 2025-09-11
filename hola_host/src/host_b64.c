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

#include "host_b64.h"

#include <stdlib.h>
#include <string.h>

static const char STD[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char URL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

size_t hola_host_b64_encoded_len(size_t n) { return (n + 2) / 3 * 4; }

static char *encode(const uint8_t *d, size_t n, const char *alpha, int pad) {
    size_t cap = hola_host_b64_encoded_len(n) + 1;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t o = 0, i = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (uint32_t)d[i + 1] << 8 | d[i + 2];
        out[o++] = alpha[v >> 18 & 63];
        out[o++] = alpha[v >> 12 & 63];
        out[o++] = alpha[v >> 6 & 63];
        out[o++] = alpha[v & 63];
    }
    if (i < n) {
        uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0);
        out[o++] = alpha[v >> 18 & 63];
        out[o++] = alpha[v >> 12 & 63];
        if (i + 1 < n) out[o++] = alpha[v >> 6 & 63];
        else if (pad) out[o++] = '=';
        if (pad) out[o++] = '=';
    }
    out[o] = '\0';
    return out;
}

char *hola_host_b64_encode(const uint8_t *d, size_t n) { return encode(d, n, STD, 1); }
char *hola_host_b64url_encode(const uint8_t *d, size_t n) { return encode(d, n, URL, 0); }

static int val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static uint8_t *decode(const char *s, size_t *out_len, int strict) {
    if (!s || !out_len) return NULL;
    size_t len = strlen(s);
    while (!strict && len && (s[len - 1] == ' ' || s[len - 1] == '\n' || s[len - 1] == '\r')) len--;
    size_t data = len, pad = 0;
    while (data && s[data - 1] == '=') { data--; pad++; }
    if (pad > 2) return NULL;
    if (strict) {
        if (len % 4 != 0) return NULL;
    } else if (pad && (len % 4) != 0) {
        return NULL;
    }
    if (data % 4 == 1) return NULL;
    uint8_t *out = malloc(data / 4 * 3 + 3);
    if (!out) return NULL;
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < data; i++) {
        unsigned char c = (unsigned char)s[i];
        if (strict && (c == '-' || c == '_')) { free(out); return NULL; }
        int v = val(c);
        if (v < 0) { free(out); return NULL; }
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)(acc >> bits & 0xff);
        }
    }
    if (strict && bits && (acc & ((1u << bits) - 1))) { free(out); return NULL; }
    *out_len = o;
    return out;
}

uint8_t *hola_host_b64_decode_strict(const char *s, size_t *out_len) { return decode(s, out_len, 1); }
uint8_t *hola_host_b64_decode(const char *s, size_t *out_len) { return decode(s, out_len, 0); }
