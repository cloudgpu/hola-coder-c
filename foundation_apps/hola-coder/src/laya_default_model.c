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
#include "laya_model.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HF_BASE "https://huggingface.co/convaiinnovations/laya/resolve/" \
                HOLA_LAYA_MODEL_REVISION "/typed-decisions/"

#define MIRROR_BASE "https://github.com/cloudgpu/hola-releases/releases/download/laya-model-" \
                    HOLA_LAYA_MODEL_REVISION_SHORT "/"

static const char *mirror_base(void) {
    const char *env = getenv("HOLA_LAYA_MODEL_BASE_URL");
    return (env && *env) ? env : MIRROR_BASE;
}

static const laya_model_file_t g_default_files[] = {
    { HF_BASE "model.safetensors", "model.safetensors" },
    { HF_BASE "rl_agent_config.json", "rl_agent_config.json" },
    { HF_BASE "encoder/config.json", "encoder/config.json" },
    { HF_BASE "tokenizer/tokenizer.json", "tokenizer/tokenizer.json" },
    { HF_BASE "tokenizer/tokenizer_config.json", "tokenizer/tokenizer_config.json" },
};

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define NFILES (sizeof(g_default_files) / sizeof(g_default_files[0]))

static char g_anchor_dir[PATH_MAX];

static int canonical_path(const char *path, char *out) {
#ifdef _WIN32
    return _fullpath(out, path, PATH_MAX) ? 0 : -1;
#else
    return realpath(path, out) ? 0 : -1;
#endif
}

void laya_default_model_set_anchor(const char *file_path) {
    char resolved[PATH_MAX];
    if (!file_path || canonical_path(file_path, resolved) != 0) return;
    char *slash = strrchr(resolved, '/');
#ifdef _WIN32
    char *back = strrchr(resolved, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    if (!slash) return;
    *slash = '\0';
    snprintf(g_anchor_dir, sizeof(g_anchor_dir), "%s", resolved);
}

static int bundled_dir(char *out, size_t out_size) {
    static const char *const rel[] = {
        "../../../share/laya/models",
        "../../../share/hola/laya/models",
        "../share/laya/models",
        "../share/hola/laya/models",
    };
    if (!g_anchor_dir[0]) return -1;
    for (size_t i = 0; i < sizeof(rel) / sizeof(rel[0]); i++) {
        char cand[PATH_MAX], real[PATH_MAX];
        if (snprintf(cand, sizeof(cand), "%s/%s", g_anchor_dir, rel[i]) >= (int)sizeof(cand))
            continue;
        if (canonical_path(cand, real) != 0) continue;
        if (laya_model_cached_in(real, g_default_files, NFILES)) {
            snprintf(out, out_size, "%s", real);
            return 0;
        }
    }
    return -1;
}

int laya_default_model_prepare(char *out_dir,
                               size_t out_dir_size,
                               char *error,
                               size_t error_size) {
    if (error && error_size) error[0] = '\0';

    char bundled[PATH_MAX];
    if (bundled_dir(bundled, sizeof(bundled)) == 0) {
        if (out_dir && out_dir_size) snprintf(out_dir, out_dir_size, "%s", bundled);
        return 0;
    }

    if (laya_model_prepare_mirrored(g_default_files, NFILES, mirror_base(),
                                    error, error_size) != 0)
        return -1;

    if (out_dir && out_dir_size) {
        if (laya_model_dir(out_dir, out_dir_size) != 0) {
            if (error && error_size)
                snprintf(error, error_size, "cannot resolve prepared Laya model directory");
            return -1;
        }
    }
    return 0;
}

int laya_default_model_cached(void) {
    char bundled[PATH_MAX];
    return bundled_dir(bundled, sizeof(bundled)) == 0 ||
           laya_model_cached(g_default_files, NFILES);
}
