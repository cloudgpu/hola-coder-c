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

#include "../src/tool_router.h"
#include "hola/str.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); g_failed = 1; } } while (0)

static cJSON *catalog(void) {
    return cJSON_Parse("[{\"name\":\"read_file\",\"description\":\"Read a file. Pages long files.\"},"
                       "{\"name\":\"edit_file\",\"description\":\"Edit a file in place\"},"
                       "{\"name\":\"run_command\",\"description\":\"Run a shell command!\\nSecond line.\"}]");
}

static void test_parse(void) {
    cJSON *c = catalog();
    unsigned invented = 0;
    char **p = hola_tool_router_parse("Sure: [\"read_file\", \"made_up\", \"edit_file\", 3]", c, &invented);
    CHECK(p && p[0] && strcmp(p[0], "read_file") == 0);
    CHECK(p && p[1] && strcmp(p[1], "edit_file") == 0);
    CHECK(p && !p[2]);
    CHECK(invented == 1);
    hola_str_array_free(p);
    CHECK(hola_tool_router_parse("no list here", c, &invented) == NULL);
    CHECK(hola_tool_router_parse("[\"nothing_real\"]", c, &invented) == NULL);
    CHECK(hola_tool_router_parse("[]", c, &invented) == NULL);
    CHECK(hola_tool_router_parse(NULL, c, &invented) == NULL);
    cJSON_Delete(c);
}

static void test_prompt(void) {
    cJSON *c = catalog();
    char *p = hola_tool_router_prompt("fix the failing test", c);
    CHECK(p != NULL);
    CHECK(strstr(p, "- read_file: Read a file.\n") != NULL);
    CHECK(strstr(p, "Pages long files") == NULL);
    CHECK(strstr(p, "- edit_file: Edit a file in place\n") != NULL);
    CHECK(strstr(p, "- run_command: Run a shell command!\n") != NULL);
    CHECK(strstr(p, "User request:\nfix the failing test") != NULL);
    free(p);
    cJSON_Delete(c);
}

int main(void) {
    test_parse();
    test_prompt();
    if (g_failed) return 1;
    printf("tool_router: all tests passed\n");
    return 0;
}
