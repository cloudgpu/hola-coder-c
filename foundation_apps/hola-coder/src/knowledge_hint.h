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

#ifndef HOLA_CODER_KNOWLEDGE_HINT_H
#define HOLA_CODER_KNOWLEDGE_HINT_H

#include <stdbool.h>

enum {
    HOLA_HINT_CODE_GRAPH = 1u << 0,
    HOLA_HINT_CONTEXT    = 1u << 1,
    HOLA_HINT_GIT        = 1u << 2,
    HOLA_HINT_SCHEDULE   = 1u << 3,
    HOLA_HINT_REFS       = 1u << 4
};

char *hola_knowledge_hint_section(unsigned features);

#endif
