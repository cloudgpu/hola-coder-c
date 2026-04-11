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

#include "hola/hola.h"
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

static const char *LOCAL16G_SO = "../foundation_apps/hola-coder/plugins/local16g.so";

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(content, 1, strlen(content), f);
    fclose(f);
    return n == strlen(content) ? 0 : -1;
}

static const hola_tool_entry_t *load_tool(hola_tool_registry_t *reg,
                                          const char *name) {
    if (!hola_plugin_load(LOCAL16G_SO, reg)) return NULL;
    return hola_tool_registry_lookup(reg, name);
}

TEST(l16_read_long_line_does_not_overflow) {
    char tmp[] = "/tmp/hola_test_l16_XXXXXX";
    int fd = mkstemp(tmp);
    ASSERT_TRUE(fd >= 0);
    if (fd < 0) return;
    close(fd);

    size_t big_len = 2u * 1024u * 1024u;
    char *big = malloc(big_len + 1);
    ASSERT_NOT_NULL(big);
    if (!big) { unlink(tmp); return; }
    memset(big, 'A', big_len);
    big[big_len] = '\0';

    FILE *f = fopen(tmp, "wb");
    ASSERT_NOT_NULL(f);
    if (!f) { free(big); unlink(tmp); return; }
    fputs("short line\n", f);
    fputs(big, f);
    fputc('\n', f);
    fputs("last line\n", f);
    fclose(f);
    free(big);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_read");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    char args_str[512];
    snprintf(args_str, sizeof(args_str),
             "{\"path\":\"%s\",\"start_line\":1,\"end_line\":10,\"max_chars\":12000}",
             tmp);
    cJSON *args = cJSON_Parse(args_str);
    ASSERT_NOT_NULL(args);
    if (!args) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    hola_tool_result_t *res = e->handler("l16_read", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_NOT_NULL(res->content);
    ASSERT_TRUE(strlen(res->content) > 0);

    ASSERT_TRUE(strstr(res->content, "[max_chars reached]") != NULL);
    ASSERT_TRUE(strlen(res->content) <= (size_t)12000 + 256);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    unlink(tmp);
    hola_tool_registry_destroy(&reg);
}

TEST(l16_read_small_cap_truncates_cleanly) {
    char tmp[] = "/tmp/hola_test_l16b_XXXXXX";
    int fd = mkstemp(tmp);
    ASSERT_TRUE(fd >= 0);
    if (fd < 0) return;
    close(fd);

    char content[4096];
    size_t off = 0;
    for (int i = 0; i < 80 && off + 64 < sizeof(content); i++) {
        off += (size_t)snprintf(content + off, sizeof(content) - off,
                                "line %d with some padding text\n", i);
    }
    ASSERT_EQ(write_file(tmp, content), 0);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_read");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    char args_str[512];
    snprintf(args_str, sizeof(args_str),
             "{\"path\":\"%s\",\"start_line\":1,\"end_line\":80,\"max_chars\":600}",
             tmp);
    cJSON *args = cJSON_Parse(args_str);
    ASSERT_NOT_NULL(args);
    if (!args) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    hola_tool_result_t *res = e->handler("l16_read", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_NOT_NULL(res->content);
    ASSERT_TRUE(strlen(res->content) > 0);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    unlink(tmp);
    hola_tool_registry_destroy(&reg);
}

TEST(l16_outline_long_line_does_not_overflow) {
    char tmp[] = "/tmp/hola_test_l16c_XXXXXX";
    int fd = mkstemp(tmp);
    ASSERT_TRUE(fd >= 0);
    if (fd < 0) return;
    close(fd);

    char big[6000];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';

    char content[6200];
    snprintf(content, sizeof(content), "def %s():\n    pass\n", big);
    ASSERT_EQ(write_file(tmp, content), 0);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_outline");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    char args_str[6400];
    snprintf(args_str, sizeof(args_str), "{\"path\":\"%s\"}", tmp);
    cJSON *args = cJSON_Parse(args_str);
    ASSERT_NOT_NULL(args);
    if (!args) { hola_tool_registry_destroy(&reg); unlink(tmp); return; }

    hola_tool_result_t *res = e->handler("l16_outline", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    unlink(tmp);
    hola_tool_registry_destroy(&reg);
}

TEST(l16_outline_long_path_does_not_overflow) {
    char deep[1024];
    snprintf(deep, sizeof(deep), "/tmp");
    for (int i = 0; i < 12; i++) {
        char seg[64];
        snprintf(seg, sizeof(seg), "/hola_test_dir_%d_%s", i, "0123456789abcdef");
        strncat(deep, seg, sizeof(deep) - strlen(deep) - 1);
        mkdir(deep, 0755);
    }
    char fpath[1200];
    snprintf(fpath, sizeof(fpath), "%s/f.c", deep);
    ASSERT_EQ(write_file(fpath, "int main(void){return 0;}\n"), 0);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_outline");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); unlink(fpath); return; }

    char args_str[1400];
    snprintf(args_str, sizeof(args_str), "{\"path\":\"%s\"}", fpath);
    cJSON *args = cJSON_Parse(args_str);
    ASSERT_NOT_NULL(args);
    if (!args) { hola_tool_registry_destroy(&reg); unlink(fpath); return; }

    hola_tool_result_t *res = e->handler("l16_outline", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_NOT_NULL(res->content);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    unlink(fpath);
    rmdir(deep);
    hola_tool_registry_destroy(&reg);
}

TEST(l16_run_capped_output) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_run");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); return; }

    cJSON *args = cJSON_Parse("{\"command\":\"printf 'x%.0s' $(seq 1 50000)\","
                              "\"max_chars\":2000,\"timeout_sec\":10}");
    ASSERT_NOT_NULL(args);
    if (!args) { hola_tool_registry_destroy(&reg); return; }

    hola_tool_result_t *res = e->handler("l16_run", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_NOT_NULL(res->content);
    ASSERT_TRUE(strlen(res->content) > 0);
    ASSERT_TRUE(strstr(res->content, "truncated") != NULL);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    hola_tool_registry_destroy(&reg);
}

TEST(l16_rg_long_pattern_and_quoted_path) {
    char dir[] = "/tmp/hola-l16-rg-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(dir));
    char sub[256];
    snprintf(sub, sizeof(sub), "%s/it's a dir", dir);
    ASSERT_EQ(mkdir(sub, 0755), 0);
    char file[320];
    snprintf(file, sizeof(file), "%s/data.txt", sub);

    char pat[1200];
    memset(pat, 'a', 1100);
    pat[1100] = '\0';
    strcat(pat, "'end");
    ASSERT_EQ(write_file(file, pat), 0);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const hola_tool_entry_t *e = load_tool(&reg, "l16_rg");
    ASSERT_NOT_NULL(e);
    if (!e) { hola_tool_registry_destroy(&reg); unlink(file); return; }

    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "pattern", pat);
    cJSON_AddStringToObject(args, "path", sub);
    hola_tool_result_t *res = e->handler("l16_rg", args, "test-task", NULL);
    ASSERT_NOT_NULL(res);
    ASSERT_EQ(res->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_NOT_NULL(res->content);
    ASSERT_TRUE(strstr(res->content, "data.txt") != NULL);
    ASSERT_TRUE(strstr(res->content, "'end") != NULL);

    hola_tool_result_free(res);
    cJSON_Delete(args);
    unlink(file);
    rmdir(sub);
    rmdir(dir);
    hola_tool_registry_destroy(&reg);
}

int main(void) {

    setenv("HOLA_LOCAL16G", "1", 1);
    RUN_TEST(l16_read_long_line_does_not_overflow);
    RUN_TEST(l16_read_small_cap_truncates_cleanly);
    RUN_TEST(l16_outline_long_line_does_not_overflow);
    RUN_TEST(l16_outline_long_path_does_not_overflow);
    RUN_TEST(l16_run_capped_output);
    RUN_TEST(l16_rg_long_pattern_and_quoted_path);
    return REPORT();
}
