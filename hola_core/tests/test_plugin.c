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

#include "hola/plugin.h"
#include "hola/tool_registry.h"
#include "test_framework.h"

#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
#include <sys/stat.h>

TEST(load_minimal) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    const char *cand_paths[] = {
        "bin/test_minimal_plugin.so",
        "bin-asan/test_minimal_plugin.so",
        "../bin/test_minimal_plugin.so",
        "../bin-asan/test_minimal_plugin.so",
        NULL,
    };
    hola_plugin_t *p = NULL;
    for (int i = 0; cand_paths[i]; i++) {
        p = hola_plugin_load(cand_paths[i], &reg);
        if (p) break;
    }
    ASSERT_NOT_NULL(p);

    size_t n = 0;
    hola_plugin_desc_t **descs = hola_plugins_get_loaded_descs(&n);
    ASSERT_EQ(n, 1);
    ASSERT_STREQ(descs[0]->name, "test-minimal");

    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "ping");
    ASSERT_NOT_NULL(e);
    ASSERT_STREQ(e->toolset, "test");

    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "ping", NULL, "t", NULL, &err);
    ASSERT_NOT_NULL(res);
    ASSERT_STREQ(res->content, "pong");
    hola_tool_result_free(res);
    free(err);

    hola_plugins_free_descs(descs, n);
    hola_plugin_unload(p);
    hola_tool_registry_destroy(&reg);
}

TEST(load_directory_and_shell_tools) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    const char *cand_paths[] = {
        "../foundation_apps/hola-zsh/plugins/shell-tools",
        "../../foundation_apps/hola-zsh/plugins/shell-tools",
        "foundation_apps/hola-zsh/plugins/shell-tools",
        NULL
    };

    int loaded = 0;
    for (int i = 0; cand_paths[i]; i++) {
        loaded = hola_plugins_load_directory(cand_paths[i], &reg);
        if (loaded > 0) break;
    }

    if (loaded > 0) {
        const hola_tool_entry_t *ctx = hola_tool_registry_lookup(&reg, "get_shell_context");
        const hola_tool_entry_t *fix = hola_tool_registry_lookup(&reg, "suggest_fix");
        ASSERT_TRUE(ctx != NULL || fix != NULL);
    }

    size_t cnt = hola_plugins_loaded_count();
    (void)cnt;

    hola_tool_registry_destroy(&reg);
}

TEST(rejects_v1_plugin) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    const char *cand_paths[] = {
        "bin/test_v1_plugin.so",
        "bin-asan/test_v1_plugin.so",
        "../bin/test_v1_plugin.so",
        "../bin-asan/test_v1_plugin.so",
        NULL,
    };

    bool found_rejection = false;
    for (int i = 0; cand_paths[i]; i++) {
        hola_plugin_t *p = hola_plugin_load(cand_paths[i], &reg);
        if (p) {
            hola_plugin_unload(p);
            break;
        }
        const char *e = hola_plugin_last_error();
        if (e && strstr(e, "incompatible api_version")) {
            ASSERT_TRUE(strstr(e, "expected 3") != NULL);
            found_rejection = true;
            break;
        }
    }
    ASSERT_TRUE(found_rejection);

    ASSERT_NULL(hola_tool_registry_lookup(&reg, "old_ping"));

    hola_tool_registry_destroy(&reg);
}

TEST(accepts_v3_plugin) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    size_t before = hola_plugins_loaded_count();

    const char *cand_paths[] = {
        "bin/test_minimal_plugin.so",
        "bin-asan/test_minimal_plugin.so",
        "../bin/test_minimal_plugin.so",
        "../bin-asan/test_minimal_plugin.so",
        NULL,
    };
    hola_plugin_t *p = NULL;
    for (int i = 0; cand_paths[i]; i++) {
        p = hola_plugin_load(cand_paths[i], &reg);
        if (p) break;
    }
    ASSERT_NOT_NULL(p);
    ASSERT_EQ(hola_plugins_loaded_count(), before + 1);

    hola_plugin_unload(p);
    hola_tool_registry_destroy(&reg);
}

TEST(rejects_stale_build_plugin_before_registration) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    const char *cand_paths[] = {
        "bin/test_stale_build_plugin.so",
        "bin-asan/test_stale_build_plugin.so",
        "../bin/test_stale_build_plugin.so",
        "../bin-asan/test_stale_build_plugin.so",
        NULL,
    };

    bool found_rejection = false;
    for (int i = 0; cand_paths[i]; i++) {
        hola_plugin_t *p = hola_plugin_load(cand_paths[i], &reg);
        if (p) {
            hola_plugin_unload(p);
            break;
        }
        const char *e = hola_plugin_last_error();
        if (e && strstr(e, "build ID") && strstr(e, "does not match")) {
            found_rejection = true;
            break;
        }
    }
    ASSERT_TRUE(found_rejection);

    ASSERT_NULL(hola_tool_registry_lookup(&reg, "ping"));
    hola_tool_registry_destroy(&reg);
}

static const char *first_existing(const char *const *paths) {
    for (int i = 0; paths[i]; i++) {
        if (access(paths[i], R_OK) == 0) return paths[i];
    }
    return NULL;
}

static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return -1;
    FILE *out = fopen(to, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(in);
    fclose(out);
    return 0;
}

TEST(directory_compatible_and_except) {
    const char *good_paths[] = {"bin/test_minimal_plugin.so", "bin-asan/test_minimal_plugin.so",
                                "../bin/test_minimal_plugin.so", "../bin-asan/test_minimal_plugin.so", NULL};
    const char *stale_paths[] = {"bin/test_stale_build_plugin.so", "bin-asan/test_stale_build_plugin.so",
                                 "../bin/test_stale_build_plugin.so", "../bin-asan/test_stale_build_plugin.so", NULL};
    const char *good = first_existing(good_paths);
    const char *stale = first_existing(stale_paths);
    ASSERT_NOT_NULL(good);
    ASSERT_NOT_NULL(stale);

    char root[] = "/tmp/hola-plugin-dirs-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    char own[512], user[512], stale_dir[512], path[600];
    snprintf(own, sizeof(own), "%s/own", root);
    snprintf(user, sizeof(user), "%s/user", root);
    snprintf(stale_dir, sizeof(stale_dir), "%s/stale", root);
    ASSERT_EQ(mkdir(own, 0700), 0);
    ASSERT_EQ(mkdir(user, 0700), 0);
    ASSERT_EQ(mkdir(stale_dir, 0700), 0);
    snprintf(path, sizeof(path), "%s/ping.so", own);
    ASSERT_EQ(copy_file(good, path), 0);
    snprintf(path, sizeof(path), "%s/ping.so", user);
    ASSERT_EQ(copy_file(stale, path), 0);
    snprintf(path, sizeof(path), "%s/ping.so", stale_dir);
    ASSERT_EQ(copy_file(stale, path), 0);

    ASSERT_TRUE(hola_plugins_directory_compatible(own));
    ASSERT_TRUE(!hola_plugins_directory_compatible(stale_dir));
    ASSERT_TRUE(hola_plugins_directory_compatible("/no/such/plugin/dir"));

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_EQ(hola_plugins_load_directory_except(user, &reg, own), 0);
    ASSERT_NULL(hola_tool_registry_lookup(&reg, "ping"));
    hola_tool_registry_destroy(&reg);

    snprintf(path, sizeof(path), "%s/ping.so", own); unlink(path);
    snprintf(path, sizeof(path), "%s/ping.so", user); unlink(path);
    snprintf(path, sizeof(path), "%s/ping.so", stale_dir); unlink(path);
    rmdir(own); rmdir(user); rmdir(stale_dir); rmdir(root);
}

TEST(last_error) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_plugin_t *bad = hola_plugin_load("/no/such/path/ever.so", &reg);
    ASSERT_NULL(bad);
    const char *e = hola_plugin_last_error();
    ASSERT_TRUE(e != NULL);
    ASSERT_TRUE(strlen(e) > 0);

    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(load_minimal);
    RUN_TEST(rejects_v1_plugin);
    RUN_TEST(accepts_v3_plugin);
    RUN_TEST(load_directory_and_shell_tools);
    RUN_TEST(rejects_stale_build_plugin_before_registration);
    RUN_TEST(directory_compatible_and_except);
    RUN_TEST(last_error);
    return REPORT();
}
