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

#include "laya_default_model.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static void anchor_to_self(const char *argv0) {
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = '\0'; laya_default_model_set_anchor(buf); return; }
    if (!argv0) return;
    if (strchr(argv0, '/')) { laya_default_model_set_anchor(argv0); return; }
    const char *path = getenv("PATH");
    while (path && *path) {
        const char *end = strchr(path, ':');
        size_t len = end ? (size_t)(end - path) : strlen(path);
        if (len && len + strlen(argv0) + 2 < sizeof(buf)) {
            snprintf(buf, sizeof(buf), "%.*s/%s", (int)len, path, argv0);
            if (access(buf, X_OK) == 0) { laya_default_model_set_anchor(buf); return; }
        }
        path = end ? end + 1 : NULL;
    }
}

int main(int argc, char **argv) {
    anchor_to_self(argv[0]);
    if (argc > 1 && strcmp(argv[1], "--check") == 0)
        return laya_default_model_cached() ? 0 : 1;

    if (laya_default_model_cached()) {
        puts("Laya model already installed.");
        return 0;
    }

    char dir[4096], error[512] = {0};
    fputs("Installing the local Laya decision model (~800 MB, one time)...\n", stderr);
    if (laya_default_model_prepare(dir, sizeof(dir), error, sizeof(error)) != 0) {
        fprintf(stderr, "hola-laya-setup: %s\n", error[0] ? error : "download failed");
        return 1;
    }
    printf("Laya model installed in %s\n", dir);
    return 0;
}
