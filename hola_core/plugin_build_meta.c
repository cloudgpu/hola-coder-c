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

#include "hola/plugin.h"
#include "hola/build_info.h"

const char *hola_plugin_build_id(void) {
    return HOLA_BUILD_ID;
}

unsigned hola_plugin_core_abi_version(void) {
    return (unsigned)HOLA_CORE_ABI_VERSION;
}

int hola_plugin_api_version(void) {
    return HOLA_PLUGIN_API_VERSION;
}
