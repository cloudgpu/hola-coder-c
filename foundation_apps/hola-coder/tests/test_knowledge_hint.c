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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static size_t word_count(const char *s) {
    size_t n = 0;
    int in = 0;
    for (; *s; s++) {
        int sp = *s == ' ' || *s == '\n' || *s == '\t';
        if (!sp && !in) n++;
        in = !sp;
    }
    return n;
}

int main(void) {
    const unsigned all = HOLA_HINT_CODE_GRAPH | HOLA_HINT_CONTEXT | HOLA_HINT_GIT | HOLA_HINT_SCHEDULE | HOLA_HINT_REFS;
    char *with = hola_knowledge_hint_section(all);
    char *without = hola_knowledge_hint_section(all & ~HOLA_HINT_CONTEXT);
    CHECK(with != NULL && without != NULL);
    if (!with || !without) { free(with); free(without); return 1; }

    const char *prefix = "\n\n## Your tools and knowledge\n- Code graph of this project";
    CHECK(strncmp(with, prefix, strlen(prefix)) == 0);
    CHECK(strstr(with, "project_search finds symbols, files and docs ranked") != NULL);
    CHECK(strstr(with, "file_outline lists a file's symbols with line numbers") != NULL);
    CHECK(strstr(with, "includes shows what a file includes and what includes it") != NULL);
    CHECK(strstr(with, "context_search finds archived messages") != NULL);
    CHECK(strstr(with, "context_get fetches one by id") != NULL);
    CHECK(strstr(with, "read_file on a png, jpeg, gif or webp shows the picture to a vision model") != NULL);
    CHECK(strstr(with, "git_status, git_diff and git_log") != NULL);
    CHECK(strstr(with, "schedule_next_check") != NULL);
    CHECK(strstr(with, "cloudgpu_refs") != NULL);

    char *git_only = hola_knowledge_hint_section(HOLA_HINT_GIT);
    CHECK(git_only != NULL && strstr(git_only, "project_search") == NULL && strstr(git_only, "schedule_next_check") == NULL);
    CHECK(git_only != NULL && strstr(git_only, "git_status") != NULL);
    free(git_only);

    CHECK(strstr(without, "context_search") == NULL);
    CHECK(strstr(without, "project_search finds symbols") != NULL);
    CHECK(strstr(without, "vision model") != NULL);

    char *again = hola_knowledge_hint_section(all);
    CHECK(again != NULL && strcmp(again, with) == 0);
    free(again);

    CHECK(strpbrk(with, "0123456789/\\") == NULL);
    CHECK(strstr(with, "HOLA_") == NULL && strstr(with, "build") == NULL);

    CHECK(word_count(with) <= 240);

    printf("test_knowledge_hint: %d checks, %d failures (%zu words)\n", checks, failures, word_count(with));
    free(with);
    free(without);
    return failures ? 1 : 0;
}
