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
#include "hola/file_editor.h"
#include "hola/hola_dir.h"
#include "hola/fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static char tmpdir[256];
static char orig_cwd[256];

static int setup(void) {
    if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) return -1;
    strcpy(tmpdir, "/tmp/hola-test-fe-XXXXXX");
    if (!mkdtemp(tmpdir)) return -1;
    if (chdir(tmpdir) != 0) return -1;
    mkdir(".git", 0755);
    hola_dir_ensure(tmpdir);
    return 0;
}

static void teardown(void) {
    if (chdir(orig_cwd) != 0)
        fprintf(stderr, "warning: failed to restore cwd during file editor teardown\n");
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
    int rc = system(cmd);
    if (rc == -1)
        fprintf(stderr, "warning: failed to remove file editor test directory\n");
}

TEST(write_creates_file) {
    hola_file_editor_result_t *r = hola_file_editor_write("a.txt", "line one\nline two\n", "task-1");
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(r->success);
    ASSERT_NOT_NULL(r->snapshot_id);
    ASSERT_TRUE(r->bytes_written > 0);
    hola_file_editor_result_free(r);
}

TEST(read_existing_file) {
    hola_file_editor_result_t *wr = hola_file_editor_write("b.txt", "hello\n", "task-1");
    hola_file_editor_result_free(wr);
    hola_file_editor_result_t *r = hola_file_editor_read("b.txt", 0);
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(r->success);
    ASSERT_STREQ(r->diff, "hello\n");
    hola_file_editor_result_free(r);
}

TEST(edit_replaces_string) {
    hola_file_editor_result_t *wr = hola_file_editor_write("c.txt", "alpha beta gamma\n", "task-1");
    hola_file_editor_result_free(wr);
    hola_file_editor_result_t *r = hola_file_editor_edit("c.txt", "beta", "BETA", "task-1");
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(r->success);
    ASSERT_NOT_NULL(r->diff);
    hola_file_editor_result_free(r);

    hola_file_editor_result_t *rr = hola_file_editor_read("c.txt", 0);
    ASSERT_TRUE(rr->success);
    ASSERT_STREQ(rr->diff, "alpha BETA gamma\n");
    hola_file_editor_result_free(rr);
}

TEST(edit_missing_string_fails) {
    hola_file_editor_result_t *wr = hola_file_editor_write("d.txt", "alpha beta\n", "task-1");
    hola_file_editor_result_free(wr);
    hola_file_editor_result_t *r = hola_file_editor_edit("d.txt", "missing", "x", "task-1");
    ASSERT_NOT_NULL(r);
    ASSERT_FALSE(r->success);
    ASSERT_NOT_NULL(r->error);
    hola_file_editor_result_free(r);
}

TEST(apply_patch_works) {
    hola_file_editor_result_t *wr = hola_file_editor_write("e.txt", "line one\nline two\nline three\n", "task-1");
    hola_file_editor_result_free(wr);
    const char *patch =
        "--- e.txt\n"
        "+++ e.txt\n"
        "@@ -1,3 +1,3 @@\n"
        " line one\n"
        "-line two\n"
        "+line 2 edited\n"
        " line three\n";
    hola_file_editor_result_t *r = hola_file_editor_apply_patch("e.txt", patch, "task-1");
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(r->success);
    hola_file_editor_result_free(r);

    hola_file_editor_result_t *rr = hola_file_editor_read("e.txt", 0);
    ASSERT_TRUE(rr->success);
    ASSERT_STREQ(rr->diff, "line one\nline 2 edited\nline three\n");
    hola_file_editor_result_free(rr);
}

TEST(whole_file_reader) {
    FILE *f = fopen("reader.txt", "wb");
    ASSERT_NOT_NULL(f);
    fputs("0123456789", f);
    fclose(f);

    size_t len = 0;
    char *c = hola_read_file("reader.txt", 0, &len);
    ASSERT_NOT_NULL(c);
    ASSERT_STREQ(c, "0123456789");
    ASSERT_EQ(len, 10);
    free(c);

    c = hola_read_file("reader.txt", 10, NULL);
    ASSERT_NOT_NULL(c);
    free(c);
    ASSERT_TRUE(hola_read_file("reader.txt", 9, NULL) == NULL);

    c = hola_read_file_prefix("reader.txt", 4, &len);
    ASSERT_NOT_NULL(c);
    ASSERT_STREQ(c, "0123");
    ASSERT_EQ(len, 4);
    free(c);

    ASSERT_TRUE(hola_read_file("missing.txt", 0, NULL) == NULL);
    ASSERT_TRUE(hola_read_file(".", 0, NULL) == NULL);

    f = fopen("empty.txt", "wb");
    ASSERT_NOT_NULL(f);
    fclose(f);
    c = hola_read_file("empty.txt", 0, &len);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(len, 0);
    free(c);
}

int main(void) {
    if (setup() != 0) { fprintf(stderr, "setup failed\n"); return 1; }
    RUN_TEST(write_creates_file);
    RUN_TEST(read_existing_file);
    RUN_TEST(edit_replaces_string);
    RUN_TEST(edit_missing_string_fails);
    RUN_TEST(apply_patch_works);
    RUN_TEST(whole_file_reader);
    teardown();
    return REPORT();
}
