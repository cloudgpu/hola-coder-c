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
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>

static hola_tool_result_t *dummy_handler(const char *name, const cJSON *args,
                                         const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("ok");
}

TEST(coder_tools_metadata) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    const hola_tool_entry_t *e;

    e = hola_tool_registry_lookup(&reg, "read_file");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_FALSE(e->metadata.counts_as_progress);

    e = hola_tool_registry_lookup(&reg, "write_file");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_PROJECT_WRITE);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_TRUE(e->metadata.counts_as_completion);
    ASSERT_TRUE(e->metadata.requires_verification);

    e = hola_tool_registry_lookup(&reg, "create_plan");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_PLAN_WRITE);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "run_command");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_SHELL_EXEC);
    ASSERT_TRUE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    e = hola_tool_registry_lookup(&reg, "job_status");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_TRUE(e->metadata.counts_as_progress);

    e = hola_tool_registry_lookup(&reg, "job_stop");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_SHELL_EXEC);

    hola_tool_registry_destroy(&reg);
}

TEST(git_plugin_metadata) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/git.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    const hola_tool_entry_t *e;

    e = hola_tool_registry_lookup(&reg, "git_status");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);

    e = hola_tool_registry_lookup(&reg, "git_diff");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);

    e = hola_tool_registry_lookup(&reg, "git_log");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    hola_tool_registry_destroy(&reg);
}

static bool would_count_as_mutation(hola_tool_registry_t *reg, const char *name) {
    const hola_tool_entry_t *e = hola_tool_registry_lookup(reg, name);
    return e && e->metadata.effect == HOLA_TOOL_EFFECT_PROJECT_WRITE;
}

TEST(grep_alias_works) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    const hola_tool_entry_t *grep = hola_tool_registry_lookup(&reg, "grep");
    ASSERT_NOT_NULL(grep);
    ASSERT_EQ(grep->metadata.effect, HOLA_TOOL_EFFECT_READ);

    const hola_tool_entry_t *search = hola_tool_registry_lookup(&reg, "search_code");
    ASSERT_NOT_NULL(search);
    ASSERT_EQ(search->handler, grep->handler);

    hola_tool_registry_destroy(&reg);
}

TEST(mutation_counter_uses_project_write_metadata) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *p = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t sch = { .name = "x", .description = "x", .parameters = p };

    hola_tool_registry_register(&reg, "custom_project_write", "test", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        dummy_handler, NULL, false, "🔧", 0);
    hola_tool_registry_register(&reg, "custom_skill_write", "test", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SKILL_WRITE, HOLA_TOOL_RISK_LOW, true, true, false),
        dummy_handler, NULL, false, "🔧", 0);
    hola_tool_registry_register(&reg, "custom_plan_write", "test", &sch,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PLAN_WRITE, HOLA_TOOL_RISK_LOW, true, false, false),
        dummy_handler, NULL, false, "🔧", 0);

    ASSERT_TRUE(would_count_as_mutation(&reg, "custom_project_write"));
    ASSERT_FALSE(would_count_as_mutation(&reg, "custom_skill_write"));
    ASSERT_FALSE(would_count_as_mutation(&reg, "custom_plan_write"));

    cJSON_Delete(p);
    hola_tool_registry_destroy(&reg);
}

TEST(edit_file_on_directory_gives_clear_error) {
    setenv("HOLA_CONFINE_TO_PROJECT_ROOT", "0", 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    system("rm -rf /tmp/test-edit-directory-target");
    system("mkdir -p /tmp/test-edit-directory-target");

    cJSON *args = cJSON_Parse(
        "{\"path\":\"/tmp/test-edit-directory-target\","
        "\"old_string\":\"\",\"new_string\":\"x\"}");
    char *err = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(&reg, "edit_file", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_ERROR);

    ASSERT_TRUE(strstr(result->content, "directory") != NULL);
    ASSERT_TRUE(strstr(result->content, "failed to write file") == NULL);

    hola_tool_result_free(result);
    free(err);
    cJSON_Delete(args);
    system("rm -rf /tmp/test-edit-directory-target");
    hola_tool_registry_destroy(&reg);
    unsetenv("HOLA_CONFINE_TO_PROJECT_ROOT");
}

TEST(write_file_on_directory_suggests_create_new_file) {
    setenv("HOLA_CONFINE_TO_PROJECT_ROOT", "0", 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    system("rm -rf /tmp/test-write-directory-target");
    system("mkdir -p /tmp/test-write-directory-target");

    cJSON *args = cJSON_Parse(
        "{\"path\":\"/tmp/test-write-directory-target\",\"content\":\"x\"}");
    char *err = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(&reg, "write_file", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_ERROR);

    ASSERT_TRUE(strstr(result->content, "directory") != NULL);
    ASSERT_TRUE(strstr(result->content, "write_file") != NULL);
    ASSERT_TRUE(strstr(result->content, "mkdir") != NULL);

    hola_tool_result_free(result);
    free(err);
    cJSON_Delete(args);
    system("rm -rf /tmp/test-write-directory-target");
    hola_tool_registry_destroy(&reg);
    unsetenv("HOLA_CONFINE_TO_PROJECT_ROOT");
}

TEST(write_file_omits_large_diff_from_tool_result) {
    setenv("HOLA_CONFINE_TO_PROJECT_ROOT", "0", 1);
    setenv("HOLA_PROJECT_ROOT", "/tmp/test-write-compact-result", 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    system("rm -rf /tmp/test-write-compact-result");
    system("mkdir -p /tmp/test-write-compact-result");

    char content[4097];
    memset(content, 'x', sizeof(content) - 1);
    content[sizeof(content) - 1] = '\0';
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "path", "/tmp/test-write-compact-result/large.txt");
    cJSON_AddStringToObject(args, "content", content);

    char *err = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(&reg, "write_file", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(result->content, "Diff omitted") != NULL);
    ASSERT_TRUE(strlen(result->content) < 512);

    hola_tool_result_free(result);
    free(err);
    cJSON_Delete(args);
    system("rm -rf /tmp/test-write-compact-result");
    hola_tool_registry_destroy(&reg);
    unsetenv("HOLA_PROJECT_ROOT");
    unsetenv("HOLA_CONFINE_TO_PROJECT_ROOT");
}

TEST(list_dir_hides_hola_internal_state) {
    setenv("HOLA_CONFINE_TO_PROJECT_ROOT", "0", 1);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    system("rm -rf /tmp/test-list-dir-hola-internal");
    system("mkdir -p /tmp/test-list-dir-hola-internal/.hola");
    system("touch /tmp/test-list-dir-hola-internal/hola-coder.db");
    system("touch /tmp/test-list-dir-hola-internal/hola-coder.db-shm");
    system("touch /tmp/test-list-dir-hola-internal/hola-coder.db-wal");
    system("touch /tmp/test-list-dir-hola-internal/index.html");

    cJSON *args = cJSON_Parse("{\"path\":\"/tmp/test-list-dir-hola-internal\"}");
    char *err = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(&reg, "list_dir", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(result->content, "index.html") != NULL);
    ASSERT_TRUE(strstr(result->content, ".hola") == NULL);
    ASSERT_TRUE(strstr(result->content, "hola-coder.db") == NULL);

    hola_tool_result_free(result);
    free(err);
    cJSON_Delete(args);
    system("rm -rf /tmp/test-list-dir-hola-internal");
    hola_tool_registry_destroy(&reg);
    unsetenv("HOLA_CONFINE_TO_PROJECT_ROOT");
}

TEST(read_file_line_range_returns_slice_and_small_file_complete) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    system("rm -rf /tmp/test-read-range && mkdir -p /tmp/test-read-range");
    FILE *f = fopen("/tmp/test-read-range/f.txt", "w");
    for (int i = 1; i <= 10; i++) fprintf(f, "line%d\n", i);
    fclose(f);

    char *err = NULL;

    cJSON *a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\",\"offset\":4,\"limit\":3}");
    hola_tool_result_t *r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "lines 4-6;") != NULL);
    ASSERT_TRUE(strstr(r->content, "line4\nline5\nline6\n") != NULL);
    ASSERT_TRUE(strstr(r->content, "line3") == NULL);
    ASSERT_TRUE(strstr(r->content, "line7") == NULL);
    ASSERT_TRUE(strstr(r->content, "read_file offset=7") != NULL);
    hola_tool_result_free(r); cJSON_Delete(a);

    a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\",\"offset\":9}");
    r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(strstr(r->content, "lines 9-10;") != NULL);
    ASSERT_TRUE(strstr(r->content, "=== end of file ===") != NULL);
    hola_tool_result_free(r); cJSON_Delete(a);

    a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\",\"offset\":1,\"byte_offset\":0}");
    r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "line1\n") != NULL);
    hola_tool_result_free(r); cJSON_Delete(a);
    a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\",\"offset\":4,\"limit\":3,\"byte_offset\":0}");
    r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "lines 4-6;") != NULL);
    hola_tool_result_free(r); cJSON_Delete(a);

    a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\",\"offset\":4,\"byte_offset\":10}");
    r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(r->status != HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "not both") != NULL);
    hola_tool_result_free(r); cJSON_Delete(a);

    a = cJSON_Parse("{\"path\":\"/tmp/test-read-range/f.txt\"}");
    r = hola_tool_registry_dispatch(&reg, "read_file", a, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(strstr(r->content, "(59 bytes) ===") != NULL || strstr(r->content, "bytes) ===") != NULL);
    ASSERT_TRUE(strstr(r->content, "line1\n") != NULL);
    ASSERT_TRUE(strstr(r->content, "line10") != NULL);
    ASSERT_TRUE(strstr(r->content, "lines ") == NULL);
    hola_tool_result_free(r); cJSON_Delete(a);

    free(err);
    system("rm -rf /tmp/test-read-range");
    hola_tool_registry_destroy(&reg);
}

TEST(read_file_pages_long_lines_without_losing_bytes) {
    unsetenv("HOLA_TOOL_RESULT_INLINE_BYTES");
    char path[] = "/tmp/hola-page-XXXXXX";
    int fd = mkstemp(path);
    ASSERT_TRUE(fd >= 0);
    FILE *f = fdopen(fd, "w");
    for (size_t i = 0; i < 150000; i++) fputc('x', f);
    fclose(f);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    size_t cursor = 0, recovered = 0;
    bool eof = false;
    for (unsigned page = 0; page < 30 && !eof; page++) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", path);
        if (page) cJSON_AddNumberToObject(args, "byte_offset", cursor);
        char *err = NULL;
        hola_tool_result_t *r = hola_tool_registry_dispatch(&reg, "read_file", args, NULL, NULL, &err);
        ASSERT_NOT_NULL(r);
        ASSERT_NULL(err);
        if (!r) { free(err); cJSON_Delete(args); break; }
        ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
        ASSERT_TRUE(strlen(r->content) <= hola_tool_result_inline_limit());
        const char *body = strchr(r->content, '\n');
        ASSERT_NOT_NULL(body);
        size_t count = body ? strspn(body + 1, "x") : 0;
        ASSERT_TRUE(count > 0);
        recovered += count;
        eof = strstr(r->content, "=== end of file ===") != NULL;
        if (!eof) {
            const char *more = strstr(r->content, "read_file byte_offset=");
            ASSERT_NOT_NULL(more);
            size_t next = 0;
            if (more) sscanf(more, "read_file byte_offset=%zu", &next);
            ASSERT_EQ(next, cursor + count);
            cursor = next;
        }
        hola_tool_result_free(r); free(err); cJSON_Delete(args);
    }
    ASSERT_TRUE(eof);
    ASSERT_EQ(recovered, 150000);
    unlink(path);
    hola_tool_registry_destroy(&reg);
}

TEST(read_file_page_respects_inline_ceiling_and_utf8) {
    setenv("HOLA_TOOL_RESULT_INLINE_BYTES", "1024", 1);
    char path[] = "/tmp/hola-utf8-page-XXXXXX";
    int fd = mkstemp(path);
    FILE *f = fdopen(fd, "w");
    for (int i = 0; i < 300; i++) fputs("\xe2\x82\xac", f);
    fclose(f);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "path", path);
    cJSON_AddNumberToObject(args, "max_bytes", 1000000);
    char *err = NULL;
    hola_tool_result_t *r = hola_tool_registry_dispatch(&reg, "read_file", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(r);
    ASSERT_TRUE(strlen(r->content) <= 1024);
    ASSERT_TRUE(strstr(r->content, "=== end of file ===") == NULL);
    const char *more = strstr(r->content, "read_file byte_offset=");
    ASSERT_NOT_NULL(more);
    size_t next = 0;
    if (more) sscanf(more, "read_file byte_offset=%zu", &next);
    ASSERT_TRUE(next > 0 && next < 900);
    ASSERT_EQ(next % 3, 0);
    hola_tool_result_free(r); cJSON_Delete(args); free(err);
    unlink(path);
    hola_tool_registry_destroy(&reg);
    unsetenv("HOLA_TOOL_RESULT_INLINE_BYTES");
}

TEST(search_code_supports_alternation_and_reports_search_failures) {
    char path[] = "/tmp/hola-search-XXXXXX.c";
    int fd = mkstemps(path, 2);
    FILE *f = fdopen(fd, "w");
    fputs("alpha\nbeta\n", f);
    fclose(f);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    const char *patterns[] = { "alpha|beta", "a_long_pattern_without_any_matches_01234567890123456789", "[" };
    for (size_t i = 0; i < 3; i++) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", path);
        cJSON_AddStringToObject(args, "pattern", patterns[i]);
        char *err = NULL;
        hola_tool_result_t *r = hola_tool_registry_dispatch(&reg, "search_code", args, NULL, NULL, &err);
        ASSERT_NOT_NULL(r);
        if (i == 0) {
            ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
            ASSERT_TRUE(strstr(r->content, "alpha") != NULL);
            ASSERT_TRUE(strstr(r->content, "beta") != NULL);
            ASSERT_TRUE(strstr(r->content, "exit 0") != NULL);
        } else if (i == 1) {
            ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
            ASSERT_TRUE(strstr(r->content, "(no matches)") != NULL);
            ASSERT_TRUE(strstr(r->content, "exit 1") != NULL);
        } else {
            ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
        }
        hola_tool_result_free(r); free(err); cJSON_Delete(args);
    }
    unlink(path);
    hola_tool_registry_destroy(&reg);
}

TEST(search_code_finds_frontend_source_files) {
    char dir[] = "/tmp/hola-frontend-search-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(dir));
    char jsx[512], tsx[512], css[512], vue[512], plain[512];
    snprintf(jsx, sizeof(jsx), "%s/App.jsx", dir);
    snprintf(tsx, sizeof(tsx), "%s/ChartPanel.tsx", dir);
    snprintf(css, sizeof(css), "%s/App.css", dir);
    snprintf(vue, sizeof(vue), "%s/Signal.vue", dir);
    snprintf(plain, sizeof(plain), "%s/Makefile", dir);
    FILE *f = fopen(jsx, "w");
    ASSERT_NOT_NULL(f);
    fputs("const chartCandles = []\n", f);
    fclose(f);
    f = fopen(tsx, "w");
    ASSERT_NOT_NULL(f);
    fputs("const ema20Series = []\n", f);
    fclose(f);
    f = fopen(css, "w");
    ASSERT_NOT_NULL(f);
    fputs(".chart-container { height: 280px; }\n", f);
    fclose(f);
    f = fopen(vue, "w");
    ASSERT_NOT_NULL(f);
    fputs("const chartSignal = true\n", f);
    fclose(f);
    f = fopen(plain, "w");
    ASSERT_NOT_NULL(f);
    fputs("chart-build: dashboard\n", f);
    fclose(f);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    const char *paths[] = { jsx, dir, dir, dir, dir };
    const char *patterns[] = { "chartCandles", "ema20Series", "chart-container",
                               "chartSignal", "chart-build" };
    for (size_t i = 0; i < 5; i++) {
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", paths[i]);
        cJSON_AddStringToObject(args, "pattern", patterns[i]);
        char *err = NULL;
        hola_tool_result_t *r = hola_tool_registry_dispatch(&reg, "search_code", args,
                                                              NULL, NULL, &err);
        ASSERT_NOT_NULL(r);
        ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
        ASSERT_TRUE(strstr(r->content, patterns[i]) != NULL);
        ASSERT_TRUE(strstr(r->content, "exit 0") != NULL);
        hola_tool_result_free(r);
        free(err);
        cJSON_Delete(args);
    }
    hola_tool_registry_destroy(&reg);
    unlink(jsx); unlink(tsx); unlink(css); unlink(vue); unlink(plain); rmdir(dir);
}

TEST(long_command_yields_and_is_monitored_without_restart) {
    setenv("HOLA_JOB_DIR", "/tmp/test-hola-managed-jobs", 1);
    system("rm -rf /tmp/test-hola-managed-jobs");
    system("mkdir -p /tmp/test-hola-managed-jobs");

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    int rc = hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg) ? 0 : -1;
    ASSERT_EQ(rc, 0);

    cJSON *args = cJSON_Parse(
        "{\"command\":\"printf 'phase1\\n'; sleep 1; printf 'phase2\\n'\","
        "\"timeout_ms\":100,\"hard_timeout_ms\":5000}");
    char *err = NULL;
    hola_tool_result_t *first = hola_tool_registry_dispatch(
        &reg, "run_command", args, NULL, NULL, &err);
    ASSERT_NOT_NULL(first);
    ASSERT_EQ(first->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(first->content, "STILL RUNNING") != NULL);
    ASSERT_TRUE(strstr(first->content, "was NOT killed") != NULL);
    ASSERT_TRUE(strstr(first->content, "timed out after") == NULL);

    const char *tag = strstr(first->content, "job_id: ");
    ASSERT_NOT_NULL(tag);
    char job_id[128] = {0};
    if (tag) sscanf(tag, "job_id: %127[^,]", job_id);
    ASSERT_TRUE(strncmp(job_id, "job-", 4) == 0);

    cJSON *poll = cJSON_CreateObject();
    cJSON_AddStringToObject(poll, "job_id", job_id);
    cJSON_AddNumberToObject(poll, "wait_ms", 2500);
    hola_tool_result_t *done = hola_tool_registry_dispatch(
        &reg, "job_status", poll, NULL, NULL, &err);
    ASSERT_NOT_NULL(done);
    ASSERT_EQ(done->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(done->content, "state: completed") != NULL);
    ASSERT_TRUE(strstr(done->content, "phase2") != NULL);
    ASSERT_TRUE(strstr(done->content, "exit: 0") != NULL);

    hola_tool_result_free(first);
    hola_tool_result_free(done);
    free(err);
    cJSON_Delete(args);
    cJSON_Delete(poll);
    hola_tool_registry_destroy(&reg);
    system("rm -rf /tmp/test-hola-managed-jobs");
    unsetenv("HOLA_JOB_DIR");
}

typedef struct {
    hola_tool_registry_t *reg;
    hola_agent_t *agent;
    char job_id[128];
    hola_tool_result_t *result;
} interrupted_job_probe_t;

static void *poll_job_until_interrupted(void *userdata) {
    interrupted_job_probe_t *probe = userdata;
    cJSON *args = cJSON_CreateObject();
    cJSON_AddStringToObject(args, "job_id", probe->job_id);
    cJSON_AddNumberToObject(args, "wait_ms", 5000);
    char *err = NULL;
    probe->result = hola_tool_registry_dispatch(
        probe->reg, "job_status", args, NULL, probe->agent, &err);
    free(err);
    cJSON_Delete(args);
    return NULL;
}

TEST(managed_job_poll_stops_on_agent_interrupt) {
    setenv("HOLA_JOB_DIR", "/tmp/test-hola-cancel-jobs", 1);
    system("rm -rf /tmp/test-hola-cancel-jobs");
    system("mkdir -p /tmp/test-hola-cancel-jobs");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_t *plugin = hola_plugin_load(
        "../foundation_apps/hola-coder/plugins/coder_tools.so", &reg);
    ASSERT_NOT_NULL(plugin);
    if (!plugin) { hola_tool_registry_destroy(&reg); unsetenv("HOLA_JOB_DIR"); return; }
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_provider_t provider = { .provider_name = "mock", .model = "mock" };
    hola_agent_t *agent = hola_agent_create(cfg, &reg, &provider, NULL);
    ASSERT_NOT_NULL(agent);

    cJSON *args = cJSON_Parse("{\"command\":\"sleep 5\",\"wait_ms\":0,\"hard_timeout_ms\":10000}");
    char *err = NULL;
    hola_tool_result_t *start = hola_tool_registry_dispatch(
        &reg, "run_command", args, NULL, agent, &err);
    ASSERT_NOT_NULL(start);
    if (!start) {
        cJSON_Delete(args);
        free(err);
        hola_agent_destroy(agent);
        hola_agent_config_free(cfg);
        hola_tool_registry_destroy(&reg);
        unsetenv("HOLA_JOB_DIR");
        return;
    }
    const char *tag = strstr(start->content, "job_id: ");
    ASSERT_NOT_NULL(tag);
    interrupted_job_probe_t probe = { .reg = &reg, .agent = agent };
    if (tag) sscanf(tag, "job_id: %127[^,]", probe.job_id);
    ASSERT_TRUE(probe.job_id[0] != '\0');

    pthread_t thread;
    struct timespec begin, end;
    clock_gettime(CLOCK_MONOTONIC, &begin);
    ASSERT_EQ(pthread_create(&thread, NULL, poll_job_until_interrupted, &probe), 0);
    usleep(150000);
    hola_agent_interrupt(agent);
    pthread_join(thread, NULL);
    clock_gettime(CLOCK_MONOTONIC, &end);
    ASSERT_NOT_NULL(probe.result);
    ASSERT_EQ(probe.result->status, HOLA_TOOL_STATUS_ERROR);
    ASSERT_TRUE(strstr(probe.result->content, "Interrupted") != NULL);
    long elapsed_ms = (end.tv_sec - begin.tv_sec) * 1000 +
                      (end.tv_nsec - begin.tv_nsec) / 1000000;
    ASSERT_TRUE(elapsed_ms < 1000);

    cJSON *stop = cJSON_CreateObject();
    cJSON_AddStringToObject(stop, "job_id", probe.job_id);
    hola_tool_result_t *stopped = hola_tool_registry_dispatch(
        &reg, "job_stop", stop, NULL, NULL, &err);
    hola_tool_result_free(stopped);
    cJSON_Delete(stop);
    hola_tool_result_free(probe.result);
    hola_tool_result_free(start);
    cJSON_Delete(args);
    free(err);
    hola_agent_destroy(agent);
    hola_agent_config_free(cfg);
    hola_tool_registry_destroy(&reg);
    system("rm -rf /tmp/test-hola-cancel-jobs");
    unsetenv("HOLA_JOB_DIR");
}

TEST(required_tool_parameters_have_descriptions) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));

    size_t n = 0;
    hola_tool_entry_t **snap = hola_tool_registry_snapshot(&reg, &n);
    ASSERT_NOT_NULL(snap);
    ASSERT_TRUE(n > 0);
    for (size_t i = 0; i < n; i++) {
        const cJSON *params = snap[i]->schema ? snap[i]->schema->parameters : NULL;
        if (!params) continue;
        const cJSON *props = cJSON_GetObjectItemCaseSensitive(params, "properties");
        const cJSON *req = cJSON_GetObjectItemCaseSensitive(params, "required");
        const cJSON *r;
        cJSON_ArrayForEach(r, req) {
            if (!cJSON_IsString(r)) continue;
            const cJSON *prop = cJSON_GetObjectItemCaseSensitive(props, r->valuestring);
            const cJSON *d = prop ? cJSON_GetObjectItemCaseSensitive(prop, "description") : NULL;
            if (!cJSON_IsString(d) || !d->valuestring || !*d->valuestring)
                fprintf(stderr, "missing description: %s.%s\n", snap[i]->name, r->valuestring);
            ASSERT_TRUE(cJSON_IsString(d) && d->valuestring && *d->valuestring);
        }
    }
    hola_tool_registry_snapshot_free(snap);
    hola_tool_registry_destroy(&reg);
}

#define PAGING_PLUGIN "../foundation_apps/hola-coder/plugins/coder_tools.so"

static void paging_setup(const char *dir) {
    unsetenv("HOLA_COMMAND_PAGE_BYTES");
    unsetenv("HOLA_COMMAND_MAX_OUTPUT_BYTES");
    setenv("HOLA_JOB_DIR", dir, 1);
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s'", dir, dir);
    ASSERT_EQ(system(cmd), 0);
}

static void paging_teardown(const char *dir) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    ASSERT_EQ(system(cmd), 0);
    unsetenv("HOLA_JOB_DIR");
}

static hola_tool_result_t *paging_call(hola_tool_registry_t *reg, const char *tool, const char *json) {
    cJSON *args = cJSON_Parse(json);
    char *err = NULL;
    hola_tool_result_t *r = hola_tool_registry_dispatch(reg, tool, args, NULL, NULL, &err);
    free(err);
    cJSON_Delete(args);
    return r;
}

static char *paging_job_id(const char *content) {
    const char *tag = strstr(content, "job_id: ");
    if (!tag) return NULL;
    char *id = calloc(128, 1);
    if (id) sscanf(tag, "job_id: %127[^,]", id);
    return id;
}

static char *paging_body(const char *content) {
    const char *p = strstr(content, "[job_id: ");
    if (!p) return NULL;
    p = strchr(p, '\n');
    if (!p) return NULL;
    p++;
    if (strncmp(p, "[showing the last page", 22) == 0) {
        p = strchr(p, '\n');
        if (!p) return strdup("");
        p++;
    }
    const char *end = content + strlen(content);
    const char *markers[] = { "[output continues:", "[STILL RUNNING:", "[HARD TIMEOUT:" };
    for (size_t i = 0; i < 3; i++) {
        const char *m = strstr(p, markers[i]);
        if (m && m < end) end = m;
    }
    size_t n = (size_t)(end - p);
    char *out = malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, p, n);
    out[n] = '\0';
    return out;
}

static unsigned long long paging_unread(const char *content) {
    const char *m = strstr(content, "[output continues: ");
    unsigned long long n = 0;
    if (m) sscanf(m, "[output continues: %llu more bytes", &n);
    return n;
}

static char *paging_seq(int last) {
    char *out = calloc((size_t)last * 12 + 1, 1);
    if (!out) return NULL;
    size_t off = 0;
    for (int i = 1; i <= last; i++) off += (size_t)sprintf(out + off, "%d\n", i);
    return out;
}

static void paging_append(char *all, size_t *got, const char *piece) {
    size_t n = strlen(piece);
    memcpy(all + *got, piece, n);
    *got += n;
}

TEST(command_output_pages_forward_and_reassembles_exactly) {
    static const char dir[] = "/tmp/test-hola-paging-forward";
    paging_setup(dir);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load(PAGING_PLUGIN, &reg));

    char *expected = paging_seq(6000);
    ASSERT_NOT_NULL(expected);
    size_t total = strlen(expected);
    ASSERT_TRUE(total > 3 * 8192);
    char *all = calloc(total + 1, 1);
    ASSERT_NOT_NULL(all);
    size_t got = 0;

    hola_tool_result_t *first = paging_call(&reg, "run_command", "{\"command\":\"seq 1 6000\"}");
    ASSERT_NOT_NULL(first);
    ASSERT_EQ(first->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strlen(first->content) < 9 * 1024);
    ASSERT_TRUE(paging_unread(first->content) > 0);
    char *job_id = paging_job_id(first->content);
    ASSERT_NOT_NULL(job_id);
    ASSERT_TRUE(strstr(first->content, job_id) != NULL);
    char *body = paging_body(first->content);
    ASSERT_NOT_NULL(body);
    paging_append(all, &got, body);
    free(body);
    hola_tool_result_free(first);

    int pages = 1;
    bool finished = false;
    for (int i = 0; i < 20 && !finished; i++) {
        char req[256];
        snprintf(req, sizeof(req), "{\"job_id\":\"%s\",\"wait_ms\":0}", job_id);
        hola_tool_result_t *r = paging_call(&reg, "job_status", req);
        ASSERT_NOT_NULL(r);
        ASSERT_TRUE(strlen(r->content) < 9 * 1024);
        body = paging_body(r->content);
        ASSERT_NOT_NULL(body);
        paging_append(all, &got, body);
        free(body);
        pages++;
        if (paging_unread(r->content) == 0) {
            finished = true;
            ASSERT_TRUE(strstr(r->content, "state: completed") != NULL);
            ASSERT_TRUE(strstr(r->content, "[output continues:") == NULL);
        }
        hola_tool_result_free(r);
    }
    ASSERT_TRUE(finished);
    ASSERT_TRUE(pages >= 4);
    ASSERT_EQ(got, total);
    ASSERT_TRUE(memcmp(all, expected, total) == 0);

    free(job_id);
    free(all);
    free(expected);
    hola_tool_registry_destroy(&reg);
    paging_teardown(dir);
}

TEST(job_status_tail_reads_last_page_and_moves_cursor_to_end) {
    static const char dir[] = "/tmp/test-hola-paging-tail";
    paging_setup(dir);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load(PAGING_PLUGIN, &reg));

    char *expected = paging_seq(6000);
    ASSERT_NOT_NULL(expected);
    size_t total = strlen(expected);

    hola_tool_result_t *first = paging_call(&reg, "run_command", "{\"command\":\"seq 1 6000\"}");
    ASSERT_NOT_NULL(first);
    char *job_id = paging_job_id(first->content);
    ASSERT_NOT_NULL(job_id);
    char *first_body = paging_body(first->content);
    ASSERT_NOT_NULL(first_body);
    size_t first_len = strlen(first_body);
    free(first_body);
    hola_tool_result_free(first);

    char req[256];
    snprintf(req, sizeof(req), "{\"job_id\":\"%s\",\"wait_ms\":0,\"tail\":true}", job_id);
    hola_tool_result_t *tail = paging_call(&reg, "job_status", req);
    ASSERT_NOT_NULL(tail);
    ASSERT_EQ(tail->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(tail->content, "[showing the last page: ") != NULL);
    ASSERT_TRUE(strstr(tail->content, "earlier bytes were not read]") != NULL);
    ASSERT_EQ(paging_unread(tail->content), 0);

    unsigned long long skipped = 0;
    const char *note = strstr(tail->content, "[showing the last page: ");
    sscanf(note, "[showing the last page: %llu", &skipped);
    char *body = paging_body(tail->content);
    ASSERT_NOT_NULL(body);
    size_t body_len = strlen(body);
    ASSERT_TRUE(body_len > 0 && body_len <= 8192);

    ASSERT_EQ(first_len + skipped + body_len, total);
    ASSERT_TRUE(memcmp(body, expected + (total - body_len), body_len) == 0);
    ASSERT_TRUE(body_len >= 6 && strcmp(body + body_len - 5, "6000\n") == 0);
    free(body);
    hola_tool_result_free(tail);

    hola_tool_result_t *after = paging_call(&reg, "job_status", req);
    ASSERT_NOT_NULL(after);
    ASSERT_TRUE(strstr(after->content, "[showing the last page") == NULL);
    ASSERT_EQ(paging_unread(after->content), 0);
    body = paging_body(after->content);
    ASSERT_NOT_NULL(body);
    ASSERT_EQ(strlen(body), 0);
    free(body);
    hola_tool_result_free(after);

    free(job_id);
    free(expected);
    hola_tool_registry_destroy(&reg);
    paging_teardown(dir);
}

TEST(paged_output_never_splits_utf8_characters) {
    static const char dir[] = "/tmp/test-hola-paging-utf8";
    paging_setup(dir);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load(PAGING_PLUGIN, &reg));

    const char *cmd =
        "{\"command\":\"i=0; while [ $i -lt 4000 ]; do printf '\\\\342\\\\202\\\\254'; "
        "i=$((i+1)); done; echo; echo done\"}";
    hola_tool_result_t *first = paging_call(&reg, "run_command", cmd);
    ASSERT_NOT_NULL(first);
    ASSERT_EQ(first->status, HOLA_TOOL_STATUS_SUCCESS);
    char *job_id = paging_job_id(first->content);
    ASSERT_NOT_NULL(job_id);
    ASSERT_TRUE(paging_unread(first->content) > 0);

    char *euro = calloc(12000 + 1, 1);
    ASSERT_NOT_NULL(euro);
    for (int i = 0; i < 4000; i++) memcpy(euro + 3 * i, "\342\202\254", 3);
    char *expected = malloc(12000 + 1 + 5 + 1);
    ASSERT_NOT_NULL(expected);
    memcpy(expected, euro, 12000);
    memcpy(expected + 12000, "\ndone\n", 6);

    char *body = paging_body(first->content);
    ASSERT_NOT_NULL(body);
    size_t len = strlen(body);
    ASSERT_TRUE(len > 0 && body[len - 1] == '\n');
    body[--len] = '\0';
    ASSERT_TRUE(len > 0 && len <= 8192);
    ASSERT_EQ(len % 3, 0);
    ASSERT_TRUE(memcmp(body, expected, len) == 0);
    free(body);
    hola_tool_result_free(first);

    char req[256];
    snprintf(req, sizeof(req), "{\"job_id\":\"%s\",\"wait_ms\":0}", job_id);
    hola_tool_result_t *second = paging_call(&reg, "job_status", req);
    ASSERT_NOT_NULL(second);
    ASSERT_EQ(paging_unread(second->content), 0);
    body = paging_body(second->content);
    ASSERT_NOT_NULL(body);
    ASSERT_EQ(strlen(body), 12000 - len + 6);
    ASSERT_TRUE(memcmp(body, expected + len, strlen(body)) == 0);
    free(body);
    hola_tool_result_free(second);

    free(job_id);
    free(euro);
    free(expected);
    hola_tool_registry_destroy(&reg);
    paging_teardown(dir);
}

TEST(small_command_output_keeps_old_format_without_continue_note) {
    static const char dir[] = "/tmp/test-hola-paging-small";
    paging_setup(dir);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load(PAGING_PLUGIN, &reg));

    hola_tool_result_t *r = paging_call(&reg, "run_command", "{\"command\":\"echo hello\"}");
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strncmp(r->content, "$ echo hello\n[risk: ", 20) == 0);
    ASSERT_TRUE(strstr(r->content, "state: completed") != NULL);
    ASSERT_TRUE(strstr(r->content, "[output continues:") == NULL);
    ASSERT_TRUE(strstr(r->content, "[showing the last page") == NULL);
    size_t n = strlen(r->content);
    ASSERT_TRUE(n >= 8 && strcmp(r->content + n - 8, "]\nhello\n") == 0);
    hola_tool_result_free(r);

    hola_tool_registry_destroy(&reg);
    paging_teardown(dir);
}

TEST(running_job_pages_output_written_so_far) {
    static const char dir[] = "/tmp/test-hola-paging-running";
    paging_setup(dir);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load(PAGING_PLUGIN, &reg));

    hola_tool_result_t *first = paging_call(&reg, "run_command",
        "{\"command\":\"seq 1 6000; sleep 2; echo end\",\"wait_ms\":300}");
    ASSERT_NOT_NULL(first);
    ASSERT_TRUE(strstr(first->content, "STILL RUNNING") != NULL);
    ASSERT_TRUE(paging_unread(first->content) > 0);
    ASSERT_TRUE(strlen(first->content) < 9 * 1024);
    char *job_id = paging_job_id(first->content);
    ASSERT_NOT_NULL(job_id);

    char *expected = paging_seq(6000);
    ASSERT_NOT_NULL(expected);
    const char *tail_text = "end\n";
    size_t cap = strlen(expected) + strlen(tail_text) + 1;
    char *all = calloc(cap, 1);
    ASSERT_NOT_NULL(all);
    size_t got = 0;
    char *body = paging_body(first->content);
    ASSERT_NOT_NULL(body);
    paging_append(all, &got, body);
    free(body);
    hola_tool_result_free(first);

    bool completed = false, paged_while_running = false;
    for (int i = 0; i < 50 && !completed; i++) {
        char req[256];
        snprintf(req, sizeof(req), "{\"job_id\":\"%s\",\"wait_ms\":3000}", job_id);
        hola_tool_result_t *r = paging_call(&reg, "job_status", req);
        ASSERT_NOT_NULL(r);
        if (strstr(r->content, "state: running") != NULL) {
            ASSERT_TRUE(strstr(r->content, "STILL RUNNING") != NULL);
            if (paging_unread(r->content) > 0) paged_while_running = true;
        }
        completed = strstr(r->content, "state: completed") != NULL;
        body = paging_body(r->content);
        ASSERT_NOT_NULL(body);
        paging_append(all, &got, body);
        free(body);
        hola_tool_result_free(r);
    }
    ASSERT_TRUE(completed);
    ASSERT_TRUE(paged_while_running);
    ASSERT_EQ(got, strlen(expected) + strlen(tail_text));
    ASSERT_TRUE(memcmp(all, expected, strlen(expected)) == 0);
    ASSERT_TRUE(memcmp(all + strlen(expected), tail_text, strlen(tail_text)) == 0);

    free(job_id);
    free(all);
    free(expected);
    hola_tool_registry_destroy(&reg);
    paging_teardown(dir);
}

static char *g_ask_questions;
static int g_ask_calls;
static const char *g_ask_answers;

static int fake_user_input(const char *questions_json, char **answers_json, void *ud) {
    (void)ud;
    g_ask_calls++;
    free(g_ask_questions);
    g_ask_questions = strdup(questions_json);
    if (!g_ask_answers) return -1;
    *answers_json = strdup(g_ask_answers);
    return 0;
}

static hola_tool_result_t *dispatch_ask_user(hola_tool_registry_t *reg, const char *json) {
    cJSON *args = cJSON_Parse(json);
    char *err = NULL;
    hola_tool_result_t *result = hola_tool_registry_dispatch(reg, "ask_user", args, NULL, NULL, &err);
    cJSON_Delete(args);
    free(err);
    return result;
}

TEST(ask_user_builds_protocol_questions_and_formats_answers) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "ask_user");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_FALSE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    hola_user_input_set_handler(fake_user_input, NULL);
    g_ask_answers = "{\"answers\":{\"q1\":{\"answers\":[\"A\"]},\"q2\":{\"answers\":[\"B\",\"C\"]}}}";
    g_ask_calls = 0;
    hola_tool_result_t *result = dispatch_ask_user(&reg,
        "{\"questions\":["
        "{\"question\":\"How should the output read like the rest of the project?\",\"options\":[{\"label\":\"A\",\"description\":\"first\"},{\"label\":\"B\"}]},"
        "{\"question\":\"Which checks?\",\"header\":\"Checks\",\"multi_select\":true,\"allow_other\":false,\"options\":[{\"label\":\"B\"},{\"label\":\"C\"}]}"
        "]}");
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_EQ(g_ask_calls, 1);
    ASSERT_TRUE(strstr(result->content, "- How should the output: A\n") != NULL);
    ASSERT_TRUE(strstr(result->content, "- Checks: B, C\n") != NULL);

    cJSON *sent = cJSON_Parse(g_ask_questions);
    ASSERT_NOT_NULL(sent);
    ASSERT_EQ(cJSON_GetArraySize(sent), 2);
    const cJSON *q1 = cJSON_GetArrayItem(sent, 0);
    ASSERT_STREQ(cJSON_GetObjectItem(q1, "id")->valuestring, "q1");
    ASSERT_STREQ(cJSON_GetObjectItem(q1, "header")->valuestring, "How should the output");
    ASSERT_FALSE(cJSON_IsTrue(cJSON_GetObjectItem(q1, "multiSelect")));
    ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(q1, "isOther")));
    ASSERT_FALSE(cJSON_IsTrue(cJSON_GetObjectItem(q1, "isSecret")));
    ASSERT_STREQ(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(q1, "options"), 0), "label")->valuestring, "A");
    const cJSON *q2 = cJSON_GetArrayItem(sent, 1);
    ASSERT_STREQ(cJSON_GetObjectItem(q2, "id")->valuestring, "q2");
    ASSERT_STREQ(cJSON_GetObjectItem(q2, "header")->valuestring, "Checks");
    ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(q2, "multiSelect")));
    ASSERT_FALSE(cJSON_IsTrue(cJSON_GetObjectItem(q2, "isOther")));
    cJSON_Delete(sent);
    hola_tool_result_free(result);

    hola_user_input_set_handler(NULL, NULL);
    hola_tool_registry_destroy(&reg);
}

TEST(ask_user_dismissed_and_unavailable) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    const char *args = "{\"questions\":[{\"question\":\"Ship it now?\"}]}";

    hola_user_input_set_handler(NULL, NULL);
    hola_tool_result_t *result = dispatch_ask_user(&reg, args);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_ERROR);
    ASSERT_TRUE(strstr(result->content, "not available") != NULL);
    hola_tool_result_free(result);

    hola_user_input_set_handler(fake_user_input, NULL);
    g_ask_answers = "{\"answers\":{}}";
    result = dispatch_ask_user(&reg, args);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(result->content, "dismissed the question without answering") != NULL);
    hola_tool_result_free(result);

    g_ask_answers = NULL;
    result = dispatch_ask_user(&reg, args);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(result->status, HOLA_TOOL_STATUS_ERROR);
    ASSERT_TRUE(strstr(result->content, "could not be delivered") != NULL);
    hola_tool_result_free(result);

    hola_user_input_set_handler(NULL, NULL);
    hola_tool_registry_destroy(&reg);
}

TEST(ask_user_rejects_bad_arguments) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    ASSERT_NOT_NULL(hola_plugin_load("../foundation_apps/hola-coder/plugins/coder_tools.so", &reg));
    hola_user_input_set_handler(fake_user_input, NULL);
    g_ask_answers = "{\"answers\":{\"q1\":{\"answers\":[\"x\"]}}}";
    g_ask_calls = 0;

    const char *bad[] = {
        "{\"questions\":[]}",
        "{\"questions\":[{\"question\":\"   \"}]}",
        "{\"questions\":[{\"header\":\"no question\"}]}",
        "{\"questions\":[{\"question\":\"a?\"},{\"question\":\"b?\"},{\"question\":\"c?\"},{\"question\":\"d?\"},{\"question\":\"e?\"}]}",
        "{\"questions\":[{\"question\":\"pick?\",\"options\":[{\"label\":\"1\"},{\"label\":\"2\"},{\"label\":\"3\"},{\"label\":\"4\"},{\"label\":\"5\"},{\"label\":\"6\"},{\"label\":\"7\"}]}]}",
        "{\"questions\":[{\"question\":\"pick?\",\"options\":[{\"description\":\"no label\"}]}]}",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        hola_tool_result_t *result = dispatch_ask_user(&reg, bad[i]);
        ASSERT_NOT_NULL(result);
        ASSERT_EQ(result->status, HOLA_TOOL_STATUS_ERROR);
        ASSERT_TRUE(strstr(result->content, "Error:") != NULL);
        hola_tool_result_free(result);
    }
    ASSERT_EQ(g_ask_calls, 0);

    hola_user_input_set_handler(NULL, NULL);
    hola_tool_registry_destroy(&reg);
}

int main(void) {
    RUN_TEST(managed_job_poll_stops_on_agent_interrupt);
    RUN_TEST(coder_tools_metadata);
    RUN_TEST(required_tool_parameters_have_descriptions);
    RUN_TEST(git_plugin_metadata);
    RUN_TEST(grep_alias_works);
    RUN_TEST(mutation_counter_uses_project_write_metadata);
    RUN_TEST(edit_file_on_directory_gives_clear_error);
    RUN_TEST(write_file_on_directory_suggests_create_new_file);
    RUN_TEST(write_file_omits_large_diff_from_tool_result);
    RUN_TEST(list_dir_hides_hola_internal_state);
    RUN_TEST(read_file_line_range_returns_slice_and_small_file_complete);
    RUN_TEST(read_file_pages_long_lines_without_losing_bytes);
    RUN_TEST(read_file_page_respects_inline_ceiling_and_utf8);
    RUN_TEST(search_code_supports_alternation_and_reports_search_failures);
    RUN_TEST(search_code_finds_frontend_source_files);
    RUN_TEST(long_command_yields_and_is_monitored_without_restart);
    RUN_TEST(command_output_pages_forward_and_reassembles_exactly);
    RUN_TEST(job_status_tail_reads_last_page_and_moves_cursor_to_end);
    RUN_TEST(ask_user_builds_protocol_questions_and_formats_answers);
    RUN_TEST(ask_user_dismissed_and_unavailable);
    RUN_TEST(ask_user_rejects_bad_arguments);
    RUN_TEST(paged_output_never_splits_utf8_characters);
    RUN_TEST(small_command_output_keeps_old_format_without_continue_note);
    RUN_TEST(running_job_pages_output_written_so_far);
    return REPORT();
}
