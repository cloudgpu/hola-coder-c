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
#include "hola/fs.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <errno.h>

static char tmpdir[PATH_MAX];
static char orig_cwd[PATH_MAX];

static int setup(void) {
    if (getcwd(orig_cwd, sizeof(orig_cwd)) == NULL) return -1;
    strcpy(tmpdir, "/tmp/hola-test-dir-XXXXXX");
    if (!mkdtemp(tmpdir)) return -1;

    char real[PATH_MAX];
    if (realpath(tmpdir, real)) {
        strcpy(tmpdir, real);
    }
    if (chdir(tmpdir) != 0) return -1;
    mkdir(".git", 0755);
    return 0;
}

static void teardown(void) {
    if (chdir(orig_cwd) != 0)
        fprintf(stderr, "warning: failed to restore cwd during hola dir teardown\n");
    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmpdir);
    int rc = system(cmd);
    if (rc == -1)
        fprintf(stderr, "warning: failed to remove hola dir test directory\n");
}

static bool dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

TEST(home_dir_prefers_userprofile_when_only_it_has_dot_hola) {
    char base[] = "/tmp/hola-home-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(base));
    char home[512], prof[512], cmd[1200];
    snprintf(home, sizeof(home), "%s/posixhome", base);
    snprintf(prof, sizeof(prof), "%s/userprofile", base);
    snprintf(cmd, sizeof(cmd), "mkdir -p %s %s/.hola", home, prof);
    ASSERT_EQ(system(cmd), 0);

    const char *prof_p = prof;
    const char *home_p = home;
    char *old_home = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    char *old_up = getenv("USERPROFILE") ? strdup(getenv("USERPROFILE")) : NULL;

    setenv("HOME", home, 1);
    setenv("USERPROFILE", prof, 1);
    ASSERT_STREQ(hola_home_dir(), prof_p);

    snprintf(cmd, sizeof(cmd), "mkdir -p %s/.hola", home);
    ASSERT_EQ(system(cmd), 0);
    ASSERT_STREQ(hola_home_dir(), home_p);

    unsetenv("USERPROFILE");
    ASSERT_STREQ(hola_home_dir(), home_p);

    unsetenv("HOME");
    setenv("USERPROFILE", prof, 1);
    ASSERT_STREQ(hola_home_dir(), prof_p);

    if (old_home) { setenv("HOME", old_home, 1); free(old_home); } else unsetenv("HOME");
    if (old_up) { setenv("USERPROFILE", old_up, 1); free(old_up); } else unsetenv("USERPROFILE");
    snprintf(cmd, sizeof(cmd), "rm -rf %s", base);
    ASSERT_EQ(system(cmd), 0);
}

TEST(find_root_finds_git) {
    char *root = hola_dir_find_project_root(tmpdir);
    ASSERT_NOT_NULL(root);
    ASSERT_TRUE(strcmp(root, tmpdir) == 0);
    free(root);
}

TEST(ensure_creates_dirs) {
    ASSERT_EQ(hola_dir_ensure(tmpdir), 0);
    ASSERT_TRUE(dir_exists(hola_dir_get_snapshots_path()));
    ASSERT_TRUE(dir_exists(hola_dir_get_tasks_path()));
    ASSERT_TRUE(dir_exists(hola_dir_get_config_path()));
}

TEST(gitignore_updated) {
    hola_dir_ensure(tmpdir);
    FILE *f = fopen(".gitignore", "r");
    ASSERT_NOT_NULL(f);
    char buf[256];
    bool found = false;
    while (fgets(buf, sizeof(buf), f)) {
        if (strstr(buf, ".hola/snapshots/")) { found = true; break; }
    }
    fclose(f);
    ASSERT_TRUE(found);
}

TEST(gitignore_covers_knowledge_index_once) {
    hola_dir_ensure(tmpdir);
    hola_dir_ensure(tmpdir);
    FILE *f = fopen(".gitignore", "r");
    ASSERT_NOT_NULL(f);
    char buf[256];
    int snap = 0, know = 0;
    while (fgets(buf, sizeof(buf), f)) {
        if (strncmp(buf, ".hola/snapshots/", 16) == 0) snap++;
        if (strncmp(buf, ".hola/knowledge/", 16) == 0) know++;
    }
    fclose(f);
    ASSERT_EQ(snap, 1);
    ASSERT_EQ(know, 1);
}

TEST(no_gitignore_in_a_repo_subfolder) {
    char sub[PATH_MAX + 8], gi[PATH_MAX + 32];
    snprintf(sub, sizeof(sub), "%s/sub", tmpdir);
    ASSERT_EQ(mkdir(sub, 0755), 0);
    ASSERT_EQ(hola_dir_ensure(sub), 0);
    snprintf(gi, sizeof(gi), "%s/.gitignore", sub);
    ASSERT_TRUE(access(gi, F_OK) != 0);
}

TEST(scratch_dirs_are_never_a_project_root) {
    ASSERT_TRUE(hola_dir_is_scratch("/tmp"));
    ASSERT_TRUE(hola_dir_is_scratch("/var/tmp"));
    ASSERT_TRUE(hola_dir_is_scratch("/dev/shm"));
    ASSERT_FALSE(hola_dir_is_scratch("/tmp/project"));
    ASSERT_FALSE(hola_dir_is_scratch("/home/user/tmp"));
    ASSERT_FALSE(hola_dir_is_scratch(NULL));

    char dir[] = "/tmp/hola-scratch-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(dir));
    char *root = hola_dir_find_project_root(dir);
    ASSERT_TRUE(root == NULL || strcmp(root, "/tmp") != 0);
    free(root);

    char marker[300];
    snprintf(marker, sizeof(marker), "%s/.git", dir);
    ASSERT_EQ(mkdir(marker, 0755), 0);
    root = hola_dir_find_project_root(dir);
    ASSERT_NOT_NULL(root);
    ASSERT_TRUE(strstr(root, "hola-scratch-") != NULL);
    free(root);
    rmdir(marker);
    rmdir(dir);
}

TEST(fs_mkdir_p_rejects_empty_and_null) {
    errno = 0;
    ASSERT_EQ(hola_fs_mkdir_p("", 0755), -1);
    ASSERT_EQ(errno, EINVAL);
    errno = 0;
    ASSERT_EQ(hola_fs_mkdir_p(NULL, 0755), -1);
    ASSERT_EQ(errno, EINVAL);
}

TEST(fs_mkdir_p_nested_trailing_slash_and_existing) {
    ASSERT_EQ(hola_fs_mkdir_p("fsmk/a/b/c", 0755), 0);
    ASSERT_TRUE(dir_exists("fsmk/a/b/c"));
    ASSERT_EQ(hola_fs_mkdir_p("fsmk/d/e/", 0755), 0);
    ASSERT_TRUE(dir_exists("fsmk/d/e"));
    ASSERT_EQ(hola_fs_mkdir_p("fsmk/a/b/c", 0755), 0);
    ASSERT_EQ(hola_fs_mkdir_p("fsmk/a/b/c/", 0755), 0);
    ASSERT_EQ(hola_fs_mkdir_p("fsmk//x//y", 0755), 0);
    ASSERT_TRUE(dir_exists("fsmk/x/y"));
    ASSERT_EQ(hola_fs_mkdir_p("/", 0755), 0);
}

TEST(fs_mkdir_p_fails_when_component_is_file) {
    FILE *f = fopen("fsmk-file", "w");
    ASSERT_NOT_NULL(f);
    fclose(f);
    ASSERT_EQ(hola_fs_mkdir_p("fsmk-file/sub", 0755), -1);
    ASSERT_TRUE(hola_fs_is_file("fsmk-file"));
    ASSERT_FALSE(hola_fs_is_dir("fsmk-file"));
}

TEST(fs_mkdir_p_long_path) {

    char path[PATH_MAX];
    size_t n = 0;
    n += (size_t)snprintf(path + n, sizeof(path) - n, "fslong");
    for (int i = 0; i < 12; i++) {
        char comp[202];
        memset(comp, 'a' + i, 200);
        comp[200] = '\0';
        n += (size_t)snprintf(path + n, sizeof(path) - n, "/%s", comp);
    }
    ASSERT_TRUE(n < PATH_MAX);
    ASSERT_EQ(hola_fs_mkdir_p(path, 0755), 0);
    ASSERT_TRUE(dir_exists(path));

    char huge[PATH_MAX + 64];
    memset(huge, 'z', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = '\0';
    ASSERT_EQ(hola_fs_mkdir_p(huge, 0755), -1);
}

TEST(fs_mkdir_p_respects_mode) {
    ASSERT_EQ(hola_fs_mkdir_p("fsmode/private", 0700), 0);
    struct stat st;
    ASSERT_EQ(stat("fsmode/private", &st), 0);
    ASSERT_EQ((int)(st.st_mode & 0777), 0700);
}

int main(void) {
    if (setup() != 0) { fprintf(stderr, "setup failed\n"); return 1; }
    RUN_TEST(scratch_dirs_are_never_a_project_root);
    RUN_TEST(home_dir_prefers_userprofile_when_only_it_has_dot_hola);
    RUN_TEST(find_root_finds_git);
    RUN_TEST(ensure_creates_dirs);
    RUN_TEST(gitignore_updated);
    RUN_TEST(gitignore_covers_knowledge_index_once);
    RUN_TEST(no_gitignore_in_a_repo_subfolder);
    RUN_TEST(fs_mkdir_p_rejects_empty_and_null);
    RUN_TEST(fs_mkdir_p_nested_trailing_slash_and_existing);
    RUN_TEST(fs_mkdir_p_fails_when_component_is_file);
    RUN_TEST(fs_mkdir_p_long_path);
    RUN_TEST(fs_mkdir_p_respects_mode);
    teardown();
    return REPORT();
}
