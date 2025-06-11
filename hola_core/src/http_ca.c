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

#include "hola/http_ca.h"

#ifndef HOLA_HTTP_WINHTTP
#include <stdio.h>
#include <stdlib.h>

static int file_exists(const char *path) {
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}
#endif

void hola_curl_apply_ca_bundle(CURL *curl) {
    if (!curl) return;

#ifdef HOLA_HTTP_WINHTTP

    (void)curl;
#else
    const char *candidates[] = {
        getenv("HOLA_CA_BUNDLE"),
        getenv("SSL_CERT_FILE"),
        getenv("CURL_CA_BUNDLE"),
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        if (candidates[i] && file_exists(candidates[i])) {
            curl_easy_setopt(curl, CURLOPT_CAINFO, candidates[i]);
            return;
        }
    }

#endif
}
