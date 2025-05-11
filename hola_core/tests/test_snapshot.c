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
#include "hola/hola_dir.h"
#include "hola/snapshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>

static char tmpdir[PATH_MAX];
static char orig_cwd[PATH_MAX];

static int setup(void) {
    if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) return -1;
    strcpy(tmpdir, "/tmp/hola-test-snap-XXXXXX");
    if (!mkdtemp(tmpdir)) return -1;

    char real[PATH_MAX];
    if (realpath(tmpdir, real)) {
        strcpy(tmpdir, real);
    }
    if (chdir(tmpdir) != 0) return -1;

    mkdir(".git", 0755);
    hola_dir_ensure(tmpdir);
    return 0;
}

static void teardown(void) {
    if (chdir(orig_cwd) != 0)
        fprintf(stderr, "warning: failed to restore cwd during snapshot teardown\n");
    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
    int rc = system(cmd);
    if (rc == -1)
        fprintf(stderr, "warning: failed to remove snapshot test directory\n");
}

TEST(take_and_list) {
    FILE *f = fopen("hello.txt", "w");
    ASSERT_NOT_NULL(f);
    fputs("hello world\n", f);
    fclose(f);

    hola_snapshot_options_t opt = {0};
    opt.project_root = tmpdir;
    opt.action = "test";
    opt.diff = "dummy diff";
    const char *files[1] = {"hello.txt"};
    char *id = hola_snapshot_take(&opt, files, 1);
    ASSERT_NOT_NULL(id);
    ASSERT_TRUE(strlen(id) > 0);

    char *list = hola_snapshot_list(tmpdir);
    ASSERT_NOT_NULL(list);
    ASSERT_TRUE(strstr(list, id) != NULL);
    free(list);
    free(id);
}

TEST(rollback_restores_content) {
    FILE *f = fopen("data.txt", "w");
    fputs("version one\n", f);
    fclose(f);

    hola_snapshot_options_t opt = {0};
    opt.project_root = tmpdir;
    opt.action = "rollback_test";
    const char *files[1] = {"data.txt"};
    char *id = hola_snapshot_take(&opt, files, 1);
    ASSERT_NOT_NULL(id);

    f = fopen("data.txt", "w");
    fputs("version two\n", f);
    fclose(f);

    char *msg = hola_snapshot_rollback(tmpdir, id);
    ASSERT_NOT_NULL(msg);
    ASSERT_TRUE(strstr(msg, "restored") != NULL);
    free(msg);

    char buf[128];
    f = fopen("data.txt", "r");
    ASSERT_NOT_NULL(f);
    char *got = fgets(buf, sizeof(buf), f);
    fclose(f);
    ASSERT_NOT_NULL(got);
    ASSERT_STREQ(got, "version one\n");

    free(id);
}

int main(void) {
    if (setup() != 0) { fprintf(stderr, "setup failed\n"); return 1; }
    RUN_TEST(take_and_list);
    RUN_TEST(rollback_restores_content);
    teardown();
    return REPORT();
}
