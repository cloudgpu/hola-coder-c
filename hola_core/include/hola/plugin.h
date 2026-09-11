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

#ifndef HOLA_PLUGIN_H
#define HOLA_PLUGIN_H

#include "tool_registry.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HOLA_PLUGIN_API_VERSION 3

const char *hola_plugin_build_id(void);
unsigned hola_plugin_core_abi_version(void);
int hola_plugin_api_version(void);

typedef struct hola_plugin hola_plugin_t;

typedef struct hola_plugin_desc {
    const char *name;
    const char *version;
    const char *description;
    int api_version;
} hola_plugin_desc_t;

hola_plugin_t *hola_plugin_load(const char *path, hola_tool_registry_t *reg);

void hola_plugin_unload(hola_plugin_t *plugin);

int hola_plugins_load_directory(const char *dir, hola_tool_registry_t *reg);

int hola_plugins_load_directory_except(const char *dir, hola_tool_registry_t *reg, const char *skip_dir);

bool hola_plugins_directory_compatible(const char *dir);

const char *hola_plugin_last_error(void);

size_t hola_plugins_loaded_count(void);

hola_plugin_desc_t **hola_plugins_get_loaded_descs(size_t *out_count);
void hola_plugins_free_descs(hola_plugin_desc_t **descs, size_t count);

#ifdef __cplusplus
}
#endif

#endif
