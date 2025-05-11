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

#ifndef HOLA_BUILD_INFO_H
#define HOLA_BUILD_INFO_H

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HOLA_CORE_ABI_VERSION
#define HOLA_CORE_ABI_VERSION 1
#endif

#ifndef HOLA_BUILD_ID
#define HOLA_BUILD_ID "dev-unversioned"
#endif

const char *hola_core_build_id(void);
unsigned hola_core_abi_version(void);

#ifdef __cplusplus
}
#endif

#endif
