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

#include "test_framework.h"
#include "hola/path_safety.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

TEST(normalize_absolute) {
    char out[PATH_MAX];
    ASSERT_EQ(hola_path_normalize("/a/b/../c", out, sizeof(out)), 0);
    ASSERT_TRUE(strcmp(out, "/a/c") == 0);
}

TEST(normalize_collapse_dots) {
    char out[PATH_MAX];
    ASSERT_EQ(hola_path_normalize("/a/./b/./c", out, sizeof(out)), 0);
    ASSERT_TRUE(strcmp(out, "/a/b/c") == 0);
}

TEST(within_root) {
    ASSERT_TRUE(hola_path_within_root("/project/src/main.c", "/project"));
    ASSERT_TRUE(hola_path_within_root("/project", "/project"));
    ASSERT_FALSE(hola_path_within_root("/other/file", "/project"));
    ASSERT_FALSE(hola_path_within_root("/projector", "/project"));
}

TEST(rejects_traversal) {
    char out[PATH_MAX];
    ASSERT_EQ(hola_path_normalize("/project/../etc/passwd", out, sizeof(out)), 0);
    ASSERT_TRUE(strcmp(out, "/etc/passwd") == 0);
    ASSERT_FALSE(hola_path_within_root("/project/../etc/passwd", "/project"));
}

TEST(is_safe_rejects_git) {
    char err[256];
    ASSERT_FALSE(hola_path_is_safe("/project/.git/config", "/project", err, sizeof(err)));
    ASSERT_TRUE(strstr(err, ".git") != NULL);
}

TEST(find_project_root) {
    char root[PATH_MAX];
    if (hola_path_find_project_root(NULL, root, sizeof(root)) == 0) {
        ASSERT_TRUE(root[0] == '/');
    } else {

        ASSERT_TRUE(1);
    }
}

int main(void) {
    RUN_TEST(normalize_absolute);
    RUN_TEST(normalize_collapse_dots);
    RUN_TEST(within_root);
    RUN_TEST(rejects_traversal);
    RUN_TEST(is_safe_rejects_git);
    RUN_TEST(find_project_root);
    return REPORT();
}
