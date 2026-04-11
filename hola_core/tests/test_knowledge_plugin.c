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
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

static const char *KNOWLEDGE_SO = "../foundation_apps/hola-coder/plugins/knowledge.so";

static void put_file(const char *root, const char *rel, const char *content) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", root, rel);
    char dir[4096];
    snprintf(dir, sizeof(dir), "%s", path);
    for (char *p = dir + strlen(root) + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(dir, 0755); *p = '/'; }
    }
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs(content, f);
    fclose(f);
}

static void bump_mtime(const char *root, const char *rel) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", root, rel);
    time_t t = time(NULL) + 5;
    struct utimbuf u = { t, t };
    utime(path, &u);
}

static void sleep_ms(long ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void make_project(char *root, size_t cap) {
    snprintf(root, cap, "/tmp/hola_knowledge_test_XXXXXX");
    if (!mkdtemp(root)) root[0] = '\0';
    put_file(root, "src/agent.h",
        "#ifndef AGENT_H\n#define AGENT_H\n"
        "unsigned request_token_budget(const hola_agent_t *agent);\n"
        "typedef struct budget_state {\n    int used;\n} budget_state_t;\n"
        "#endif\n");
    put_file(root, "src/agent.c",
        "#include \"agent.h\"\n\n"
        "static int helper_count(void) {\n    return 3;\n}\n\n"
        "unsigned request_token_budget(const hola_agent_t *agent) {\n    return helper_count();\n}\n");
    put_file(root, "src/util.c",
        "#include \"agent.h\"\n\n"
        "int util_gcd(int a, int b) {\n    return b ? util_gcd(b, a % b) : a;\n}\n");
    put_file(root, "docs/guide.md",
        "# Guide\n\nIntro text about the project.\n\n"
        "## Token budget\n\nThe token budget caps how much context a single request may use.\n\n"
        "## Retries\n\nBackoff doubles after every failed attempt.\n");
    put_file(root, "AGENTS.md", "# Rules\n\nAlways run make test before committing a change.\n");
}

typedef struct {
    hola_tool_registry_t reg;
    char root[256];
    hola_plugin_t *plugin;
} env_t;

static bool env_open(env_t *e) {
    memset(e, 0, sizeof(*e));
    make_project(e->root, sizeof(e->root));
    if (!e->root[0]) return false;
    setenv("HOLA_PROJECT_ROOT", e->root, 1);
    unsetenv("HOLA_KNOWLEDGE");
    hola_tool_registry_init(&e->reg);
    e->plugin = hola_plugin_load(KNOWLEDGE_SO, &e->reg);
    return e->plugin != NULL;
}

static void env_close(env_t *e) {
    hola_tool_registry_destroy(&e->reg);
    if (e->plugin) hola_plugin_unload(e->plugin);
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", e->root);
    if (e->root[0]) (void)system(cmd);
    unsetenv("HOLA_PROJECT_ROOT");
}

static hola_tool_result_t *run_tool(env_t *e, const char *tool, const char *json) {
    cJSON *args = cJSON_Parse(json);
    char *err = NULL;
    hola_tool_result_t *r = hola_tool_registry_dispatch(&e->reg, tool, args, "t", NULL, &err);
    cJSON_Delete(args);
    free(err);
    return r;
}

static int count_lines_with(const char *text, const char *prefix) {
    int n = 0;
    for (const char *p = text; p && *p; ) {
        if (strncmp(p, prefix, strlen(prefix)) == 0) n++;
        const char *nl = strchr(p, '\n');
        p = nl ? nl + 1 : NULL;
    }
    return n;
}

TEST(registers_three_read_only_tools_and_obeys_the_off_switch) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    const char *names[] = { "project_search", "file_outline", "includes" };
    for (int i = 0; i < 3; i++) {
        const hola_tool_entry_t *t = hola_tool_registry_lookup(&e.reg, names[i]);
        ASSERT_NOT_NULL(t);
        ASSERT_EQ(t->metadata.effect, HOLA_TOOL_EFFECT_READ);
        ASSERT_STREQ(t->toolset, "knowledge");
    }
    env_close(&e);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    setenv("HOLA_KNOWLEDGE", "0", 1);
    hola_plugin_t *p = hola_plugin_load(KNOWLEDGE_SO, &reg);
    unsetenv("HOLA_KNOWLEDGE");
    ASSERT_NULL(hola_tool_registry_lookup(&reg, "project_search"));
    ASSERT_NULL(hola_tool_registry_lookup(&reg, "file_outline"));
    ASSERT_NULL(hola_tool_registry_lookup(&reg, "includes"));
    hola_tool_registry_destroy(&reg);
    if (p) hola_plugin_unload(p);
}

TEST(project_search_finds_the_definition_not_the_prototype) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\",\"kind\":\"symbol\"}");
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strncmp(r->content, "fn request_token_budget  src/agent.c:7", 38) == 0);
    ASSERT_TRUE(strstr(r->content, "agent.h:3") == NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"token budget\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"budget_state\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "struct budget_state  src/agent.h:4") != NULL);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(project_search_kinds_docs_and_agents_md) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"token budget\",\"kind\":\"doc\"}");
    ASSERT_TRUE(strstr(r->content, "doc docs/guide.md#") != NULL);
    ASSERT_TRUE(strstr(r->content, "\"Token budget\"") != NULL);
    ASSERT_TRUE(strstr(r->content, "caps how much context") != NULL);
    ASSERT_EQ(count_lines_with(r->content, "fn "), 0);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"make test before committing\",\"kind\":\"doc\"}");
    ASSERT_TRUE(strstr(r->content, "doc AGENTS.md#") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"backoff retries\",\"kind\":\"doc\"}");
    ASSERT_TRUE(strstr(r->content, "\"Retries\"") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"agent\",\"kind\":\"file\"}");
    ASSERT_TRUE(strstr(r->content, "file src/agent.c  (") != NULL);
    ASSERT_EQ(count_lines_with(r->content, "doc "), 0);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"token budget\"}");
    ASSERT_TRUE(strstr(r->content, "fn request_token_budget") != NULL);
    ASSERT_TRUE(strstr(r->content, "doc docs/guide.md#") != NULL);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(project_search_does_not_list_includes_it_never_scanned) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    put_file(e.root, "src/uses.c", "#include \"vendor/never_scanned.h\"\nint uses_it(void) {\n    return 1;\n}\n");
    bump_mtime(e.root, "src/uses.c");
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"never_scanned\",\"kind\":\"file\"}");
    ASSERT_TRUE(strstr(r->content, "no matches") != NULL);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(project_search_limits_and_errors) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    char big[20000]; big[0] = '\0';
    for (int i = 0; i < 80; i++) {
        char fn[128];
        snprintf(fn, sizeof(fn), "int handler_widget_%02d(int value_argument) {\n    return value_argument;\n}\n", i);
        strcat(big, fn);
    }
    put_file(e.root, "src/handlers.c", big);
    bump_mtime(e.root, "src/handlers.c");
    sleep_ms(700);

    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"handler widget\",\"kind\":\"symbol\",\"limit\":3}");
    ASSERT_EQ(count_lines_with(r->content, "fn "), 3);
    ASSERT_TRUE(strstr(r->content, "+77 more, narrow the query") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"handler widget\",\"kind\":\"symbol\",\"limit\":1000}");
    ASSERT_TRUE(count_lines_with(r->content, "fn ") <= 30);
    ASSERT_TRUE(strlen(r->content) <= 6000);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{\"query\":\"zzzz_not_there\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "no matches for \"zzzz_not_there\"") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "project_search", "{}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"x\",\"kind\":\"bogus\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(file_outline_lists_symbols_by_line_and_refuses_outside_paths) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "file_outline", "{\"path\":\"src/agent.c\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    const char *helper = strstr(r->content, "L3 fn helper_count");
    const char *budget = strstr(r->content, "L7 fn request_token_budget");
    ASSERT_NOT_NULL(helper);
    ASSERT_NOT_NULL(budget);
    ASSERT_TRUE(helper < budget);
    hola_tool_result_free(r);

    char abs[512];
    snprintf(abs, sizeof(abs), "{\"path\":\"%s/src/agent.c\"}", e.root);
    r = run_tool(&e, "file_outline", abs);
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "file_outline", "{\"path\":\"src/agent.h\"}");
    ASSERT_TRUE(strstr(r->content, "L4 struct budget_state") != NULL);

    ASSERT_TRUE(strstr(r->content, "decl fn request_token_budget") != NULL);
    ASSERT_TRUE(strstr(r->content, "(defined at src/agent.c:7)") != NULL);
    ASSERT_TRUE(strstr(r->content, "L7 fn request_token_budget") == NULL);
    hola_tool_result_free(r);

    const char *bad[] = { "../../etc/passwd", "/etc/passwd", "src/../../../etc/hostname", "nope/missing.c", "src" };
    for (int i = 0; i < 5; i++) {
        char j[256];
        snprintf(j, sizeof(j), "{\"path\":\"%s\"}", bad[i]);
        r = run_tool(&e, "file_outline", j);
        ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
        ASSERT_TRUE(strstr(r->content, "root:x:") == NULL);
        hola_tool_result_free(r);
    }

    r = run_tool(&e, "file_outline", "{\"path\":\"docs/guide.md\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "no symbols indexed") != NULL);
    hola_tool_result_free(r);

    char link[512];
    snprintf(link, sizeof(link), "%s/src/escape.c", e.root);
    ASSERT_EQ(symlink("/etc/hostname", link), 0);
    r = run_tool(&e, "file_outline", "{\"path\":\"src/escape.c\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(includes_shows_both_directions_with_project_paths) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "includes", "{\"path\":\"src/agent.h\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "includes: (none)") != NULL);
    ASSERT_TRUE(strstr(r->content, "included by: src/agent.c, src/util.c") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "includes", "{\"path\":\"src/util.c\"}");
    ASSERT_TRUE(strstr(r->content, "includes: src/agent.h") != NULL);
    ASSERT_TRUE(strstr(r->content, "included by: (none)") != NULL);
    hola_tool_result_free(r);

    put_file(e.root, "src/agent.h", "unsigned request_token_budget(const hola_agent_t *agent);\nint added_later(void);\n");
    bump_mtime(e.root, "src/agent.h");
    sleep_ms(700);
    r = run_tool(&e, "includes", "{\"path\":\"src/agent.h\"}");
    ASSERT_TRUE(strstr(r->content, "included by: src/agent.c, src/util.c") != NULL);
    hola_tool_result_free(r);

    r = run_tool(&e, "includes", "{\"path\":\"../../etc/passwd\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(index_follows_edits_to_sources_and_docs) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"brand_new_function\"}");
    ASSERT_TRUE(strstr(r->content, "no matches") != NULL);
    hola_tool_result_free(r);

    put_file(e.root, "src/util.c",
        "#include \"agent.h\"\n\nint util_gcd(int a, int b) {\n    return b ? util_gcd(b, a % b) : a;\n}\n\n"
        "int brand_new_function(void) {\n    return 9;\n}\n");
    bump_mtime(e.root, "src/util.c");
    put_file(e.root, "docs/guide.md", "# Guide\n\n## Telemetry\n\nOpt in with the flag. A much longer file now.\n");
    sleep_ms(700);

    r = run_tool(&e, "project_search", "{\"query\":\"brand_new_function\"}");
    ASSERT_TRUE(strstr(r->content, "fn brand_new_function  src/util.c:7") != NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"telemetry flag\",\"kind\":\"doc\"}");
    ASSERT_TRUE(strstr(r->content, "\"Telemetry\"") != NULL);
    hola_tool_result_free(r);

    char gone[512];
    snprintf(gone, sizeof(gone), "%s/src/util.c", e.root);
    unlink(gone);
    sleep_ms(700);
    r = run_tool(&e, "project_search", "{\"query\":\"brand_new_function\"}");
    ASSERT_TRUE(strstr(r->content, "no matches") != NULL);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(a_different_project_root_gets_its_own_index) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\"}");
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);

    char other[256] = "/tmp/hola_knowledge_other_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(other));
    put_file(other, "lib.c", "int only_in_other_project(void) {\n    return 1;\n}\n");
    setenv("HOLA_PROJECT_ROOT", other, 1);
    r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\"}");
    ASSERT_TRUE(strstr(r->content, "no matches") != NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"only_in_other_project\"}");
    ASSERT_TRUE(strstr(r->content, "fn only_in_other_project  lib.c:1") != NULL);
    hola_tool_result_free(r);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", other);
    (void)system(cmd);
    env_close(&e);
}

TEST(the_home_directory_is_never_scanned) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    const char *old_home = getenv("HOME");
    char saved[1024] = "";
    if (old_home) snprintf(saved, sizeof(saved), "%s", old_home);
    setenv("HOME", e.root, 1);
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    ASSERT_TRUE(strstr(r->content, "home directory") != NULL);
    hola_tool_result_free(r);
    if (saved[0]) setenv("HOME", saved, 1); else unsetenv("HOME");
    env_close(&e);
}

TEST(an_empty_project_answers_politely) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    char empty[256] = "/tmp/hola_knowledge_empty_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(empty));
    setenv("HOLA_PROJECT_ROOT", empty, 1);
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"anything\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
    ASSERT_TRUE(strstr(r->content, "no matches") != NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "file_outline", "{\"path\":\"nothing.c\"}");
    ASSERT_EQ(r->status, HOLA_TOOL_STATUS_ERROR);
    hola_tool_result_free(r);
    rmdir(empty);
    env_close(&e);
}

static void *hammer(void *arg) {
    env_t *e = arg;
    for (int i = 0; i < 60; i++) {
        hola_tool_result_t *r;
        switch (i % 3) {
        case 0: r = run_tool(e, "project_search", "{\"query\":\"token budget\"}"); break;
        case 1: r = run_tool(e, "file_outline", "{\"path\":\"src/agent.c\"}"); break;
        default: r = run_tool(e, "includes", "{\"path\":\"src/agent.h\"}"); break;
        }
        if (r) hola_tool_result_free(r);
    }
    return NULL;
}

TEST(parallel_calls_are_safe) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    pthread_t th[4];
    for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, hammer, &e);
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\"}");
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);
    env_close(&e);
}

TEST(vendored_and_build_paths_rank_below_the_projects_own_files) {
    env_t e;
    ASSERT_TRUE(env_open(&e));

    put_file(e.root, "dist/deps/include/zebra_proto.h", "int zebra_proto_init(void);\n");
    put_file(e.root, "src/zebra_proto.c", "int zebra_proto_init(void) {\n    return 1;\n}\n");
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"zebra_proto\",\"kind\":\"file\"}");
    ASSERT_NOT_NULL(r);
    const char *own = strstr(r->content, "src/zebra_proto.c");
    const char *vend = strstr(r->content, "dist/deps/include/zebra_proto.h");
    ASSERT_NOT_NULL(own);
    ASSERT_NOT_NULL(vend);
    ASSERT_TRUE(own < vend);
    hola_tool_result_free(r);
    env_close(&e);
}

static void env_reopen(env_t *e) {
    hola_tool_registry_destroy(&e->reg);
    if (e->plugin) hola_plugin_unload(e->plugin);
    hola_tool_registry_init(&e->reg);
    e->plugin = hola_plugin_load(KNOWLEDGE_SO, &e->reg);
}

static char *slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    if (buf) {
        size_t got = fread(buf, 1, (size_t)n, f);
        buf[got] = '\0';
    }
    fclose(f);
    return buf;
}

static void index_path(const env_t *e, char *out, size_t cap) {
    snprintf(out, cap, "%s/.hola/knowledge/graph.hpl", e->root);
}

TEST(index_is_saved_and_reloaded_with_only_changed_files_rescanned) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);

    char ipath[4096];
    index_path(&e, ipath, sizeof(ipath));
    char *first = slurp(ipath);
    ASSERT_NOT_NULL(first);
    ASSERT_TRUE(first && strncmp(first, "#hola-knowledge-index format=1\n", 31) == 0);
    char gitignore[4096];
    snprintf(gitignore, sizeof(gitignore), "%s/.gitignore", e.root);
    char *gi = slurp(gitignore);
    ASSERT_TRUE(gi && strstr(gi, ".hola/knowledge/") != NULL);
    free(gi);

    put_file(e.root, "src/util.c", "int util_lcm(int a, int b) {\n    return a * b;\n}\n");
    bump_mtime(e.root, "src/util.c");
    put_file(e.root, "src/fresh.c", "int fresh_entry(void) {\n    return 9;\n}\n");
    char del[4096];
    snprintf(del, sizeof(del), "%s/src/agent.c", e.root);
    remove(del);
    env_reopen(&e);

    r = run_tool(&e, "project_search", "{\"query\":\"fresh_entry\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "fresh_entry") != NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"util_lcm\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "util_lcm") != NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"helper_count\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "fn helper_count") == NULL);
    hola_tool_result_free(r);
    r = run_tool(&e, "project_search", "{\"query\":\"budget_state\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "budget_state") != NULL);
    hola_tool_result_free(r);

    char *second = slurp(ipath);
    ASSERT_NOT_NULL(second);
    ASSERT_TRUE(first && second && strcmp(first, second) != 0);
    free(first);
    free(second);
    env_close(&e);
}

TEST(a_corrupt_or_other_version_index_is_ignored_and_rebuilt) {
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\",\"kind\":\"symbol\"}");
    hola_tool_result_free(r);
    char ipath[4096];
    index_path(&e, ipath, sizeof(ipath));

    const char *bad[] = {
        "not an index at all\n\x01\x02 garbage",
        "#hola-knowledge-index format=99\n\xC2\xA7graph: nodes=0 edges=0 version=2\n#files=0\n#end\n",
        "#hola-knowledge-index format=1\n\xC2\xA7graph: nodes=3 edges=1 version=2\nn1 = file:x.c\n",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        FILE *f = fopen(ipath, "wb");
        ASSERT_NOT_NULL(f);
        if (f) { fputs(bad[i], f); fclose(f); }
        env_reopen(&e);
        r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\",\"kind\":\"symbol\"}");
        ASSERT_EQ(r->status, HOLA_TOOL_STATUS_SUCCESS);
        ASSERT_TRUE(strstr(r->content, "fn request_token_budget  src/agent.c:7") != NULL);
        hola_tool_result_free(r);
        char *now = slurp(ipath);
        ASSERT_TRUE(now && strncmp(now, "#hola-knowledge-index format=1\n", 31) == 0);
        free(now);
    }
    env_close(&e);
}

TEST(persistence_off_writes_no_index) {
    setenv("HOLA_KNOWLEDGE_PERSIST", "0", 1);
    env_t e;
    ASSERT_TRUE(env_open(&e));
    hola_tool_result_t *r = run_tool(&e, "project_search", "{\"query\":\"request_token_budget\",\"kind\":\"symbol\"}");
    ASSERT_TRUE(strstr(r->content, "request_token_budget") != NULL);
    hola_tool_result_free(r);
    char ipath[4096];
    index_path(&e, ipath, sizeof(ipath));
    ASSERT_TRUE(access(ipath, F_OK) != 0);
    env_close(&e);
    unsetenv("HOLA_KNOWLEDGE_PERSIST");
}

int main(void) {
    RUN_TEST(registers_three_read_only_tools_and_obeys_the_off_switch);
    RUN_TEST(project_search_finds_the_definition_not_the_prototype);
    RUN_TEST(project_search_kinds_docs_and_agents_md);
    RUN_TEST(project_search_does_not_list_includes_it_never_scanned);
    RUN_TEST(project_search_limits_and_errors);
    RUN_TEST(file_outline_lists_symbols_by_line_and_refuses_outside_paths);
    RUN_TEST(includes_shows_both_directions_with_project_paths);
    RUN_TEST(index_follows_edits_to_sources_and_docs);
    RUN_TEST(a_different_project_root_gets_its_own_index);
    RUN_TEST(the_home_directory_is_never_scanned);
    RUN_TEST(an_empty_project_answers_politely);
    RUN_TEST(parallel_calls_are_safe);
    RUN_TEST(vendored_and_build_paths_rank_below_the_projects_own_files);
    RUN_TEST(index_is_saved_and_reloaded_with_only_changed_files_rescanned);
    RUN_TEST(a_corrupt_or_other_version_index_is_ignored_and_rebuilt);
    RUN_TEST(persistence_off_writes_no_index);
    return REPORT();
}
