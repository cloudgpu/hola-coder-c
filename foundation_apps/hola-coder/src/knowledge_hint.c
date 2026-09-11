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

#include "knowledge_hint.h"

#include <stdlib.h>
#include <string.h>

static const char HINT_HEAD[] = "\n\n## Your tools and knowledge\n";

static const char HINT_CODE_GRAPH[] =
    "- Code graph of this project (kept up to date on disk): project_search finds symbols, files and docs ranked; "
    "file_outline lists a file's symbols with line numbers; includes shows what a file includes and what includes it. "
    "Start every code lookup here, then read only the lines you need with read_file. "
    "search_code is the fallback when project_search returns nothing; do not list directories or read "
    "whole files to discover structure.\n";

static const char HINT_CONTEXT[] =
    "- Earlier work in this project: context_search finds archived messages and tool results from past sessions; "
    "context_get fetches one by id.\n";

static const char HINT_GIT[] =
    "- Repository state: git_status, git_diff and git_log read it directly; use them rather than running git through "
    "run_command to look around.\n";

static const char HINT_SCHEDULE[] =
    "- Waiting on something slow (a long compile, a deploy, an external job): schedule_next_check sets when you look "
    "again, instead of checking in a loop.\n";

static const char HINT_REFS[] =
    "- A file attached to the chat can become a reference image for CloudGPU studio generations with cloudgpu_refs.\n";

static const char HINT_IMAGES[] =
    "- Images: read_file on a png, jpeg, gif or webp shows the picture to a vision model.";

char *hola_knowledge_hint_section(unsigned features) {
    const char *parts[] = {
        HINT_HEAD,
        features & HOLA_HINT_CODE_GRAPH ? HINT_CODE_GRAPH : "",
        features & HOLA_HINT_CONTEXT ? HINT_CONTEXT : "",
        features & HOLA_HINT_GIT ? HINT_GIT : "",
        features & HOLA_HINT_SCHEDULE ? HINT_SCHEDULE : "",
        features & HOLA_HINT_REFS ? HINT_REFS : "",
        HINT_IMAGES,
    };
    size_t count = sizeof(parts) / sizeof(parts[0]), n = 1;
    for (size_t i = 0; i < count; i++) n += strlen(parts[i]);
    char *out = malloc(n);
    if (!out) return NULL;
    out[0] = '\0';
    for (size_t i = 0; i < count; i++) strcat(out, parts[i]);
    return out;
}
