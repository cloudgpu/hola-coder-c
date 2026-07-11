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

#include "hola/rate_limit.h"
#include "hola/hola_dir.h"
#include "hola/fs.h"
#include "hola/hpl_compiler.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef _WIN32
#include <sys/file.h>
#endif

#define WINDOW_MS 60000ULL
#define MAX_SLOTS 4096u

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

void hola_rate_limit_key(const char *base_url, const char *api_key, char *out) {
    size_t n = strlen(base_url ? base_url : "") + strlen(api_key ? api_key : "") + 2;
    char *text = malloc(n);
    char hex[65] = {0};
    if (text) {
        snprintf(text, n, "%s\n%s", base_url ? base_url : "", api_key ? api_key : "");
        hola_hpl_sha256_hex(text, hex);
        free(text);
    }
    snprintf(out, 17, "%.16s", hex);
}

unsigned hola_rate_limit_take(const char *key, unsigned per_minute) {
    if (!per_minute || !key || !*key) return 0;
    if (per_minute > MAX_SLOTS) per_minute = MAX_SLOTS;
    const char *home = hola_home_dir();
    if (!home || !*home) return 0;

    char dir[1024], path[1100];
    snprintf(dir, sizeof(dir), "%s/rate", home);
    if (hola_fs_mkdir_p(dir, 0700) != 0 && !hola_fs_is_dir(dir)) return 0;
    snprintf(path, sizeof(path), "%s/%s", dir, key);

    FILE *f = fopen(path, "a+");
    if (!f) return 0;
#ifndef _WIN32
    if (flock(fileno(f), LOCK_EX) != 0) { fclose(f); return 0; }
#endif

    uint64_t *sent = malloc(sizeof(*sent) * (per_minute + 1));
    unsigned count = 0;
    uint64_t now = now_ms();
    if (sent) {
        rewind(f);
        unsigned long long t;
        while (fscanf(f, "%llu", &t) == 1) {
            if (now - (uint64_t)t >= WINDOW_MS || (uint64_t)t > now) continue;
            if (count == per_minute) {
                memmove(sent, sent + 1, sizeof(*sent) * (per_minute - 1));
                count--;
            }
            sent[count++] = (uint64_t)t;
        }
    }

    unsigned wait = 0;
    if (sent && count >= per_minute) {
        wait = (unsigned)(sent[count - per_minute] + WINDOW_MS - now) + 1;
    } else if (sent) {
        sent[count++] = now;

        fflush(f);
        if (ftruncate(fileno(f), 0) == 0) {
            for (unsigned i = 0; i < count; i++) fprintf(f, "%llu\n", (unsigned long long)sent[i]);
            fflush(f);
        }
    }
    free(sent);
#ifndef _WIN32
    flock(fileno(f), LOCK_UN);
#endif
    fclose(f);
    return wait;
}
