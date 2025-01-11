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

#ifndef HOLA_PROVIDER_CAPABILITIES_H
#define HOLA_PROVIDER_CAPABILITIES_H

#include "provider.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hola_provider_capabilities {
    unsigned context_length;
    unsigned max_output_tokens;
    bool supports_tools;
    bool supports_streaming;
    bool supports_vision;
} hola_provider_capabilities_t;

void hola_provider_capabilities(hola_provider_t *provider,
                                hola_provider_capabilities_t *caps);

void hola_provider_capabilities_by_model(const char *provider_name,
                                         const char *model,
                                         hola_provider_capabilities_t *caps);

#ifdef __cplusplus
}
#endif

#endif
