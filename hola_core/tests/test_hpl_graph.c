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

#include "hola/hpl_graph.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <utime.h>
#include <time.h>

static int test_count = 0;
static int fail_count = 0;

#define ASSERT_TRUE(cond) do { \
    test_count++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        fail_count++; \
    } \
} while (0)

#define ASSERT_STR_EQ(a, b) ASSERT_TRUE(strcmp((a), (b)) == 0)

static void write_file_at(const char *dir, const char *name, const char *content) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (f) { fputs(content, f); fclose(f); }
}

static void remove_file_at(const char *dir, const char *name) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    remove(path);
}

static char test_dir[512];

static int setup_dir(const char *tag) {
    snprintf(test_dir, sizeof(test_dir), "/tmp/hpl_graph_test_%s_%d",
             tag, (int)getpid());
    mkdir(test_dir, 0755);
    return 0;
}

static void teardown_dir(void) {
    remove_file_at(test_dir, "alpha.c");
    remove_file_at(test_dir, "beta.c");
    remove_file_at(test_dir, "gamma.c");
    rmdir(test_dir);
}

static void test_cache_init_free(void) {
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(c.files == NULL);
    ASSERT_TRUE(c.count == 0);
    ASSERT_TRUE(c.capacity == 0);
    hpl_graph_cache_free(&c);
    hpl_graph_cache_free(NULL);
}

static void test_build_incremental_first_scan(void) {
    setup_dir("first");
    write_file_at(test_dir, "alpha.c",
        "#include \"util.h\"\n"
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g) > 0);
    ASSERT_TRUE(c.count == 1);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    teardown_dir();
}

static void test_build_incremental_unchanged(void) {
    setup_dir("unchanged");
    write_file_at(test_dir, "beta.c",
        "int beta_one(void) {\n"
        "    return 1;\n"
        "}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    unsigned n1 = hpl_graph_node_count(g);
    unsigned e1 = hpl_graph_edge_count(g);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g) == n1);
    ASSERT_TRUE(hpl_graph_edge_count(g) == e1);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    teardown_dir();
}

static void test_build_incremental_changed_file(void) {
    setup_dir("changed");
    write_file_at(test_dir, "gamma.c",
        "int gamma_one(void) {\n"
        "    return 1;\n"
        "}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    unsigned before = hpl_graph_node_count(g);

    write_file_at(test_dir, "gamma.c",
        "int gamma_one(void) {\n"
        "    return 1;\n"
        "}\n"
        "int gamma_two(void) {\n"
        "    return 2;\n"
        "}\n");
    struct stat st;
    char path[4096];
    snprintf(path, sizeof(path), "%s/gamma.c", test_dir);
    stat(path, &st);
    struct timespec ts[2];
    ts[0].tv_sec = st.st_mtime + 2;
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = st.st_mtime + 2;
    ts[1].tv_nsec = 0;
    utimensat(AT_FDCWD, path, ts, 0);

    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    unsigned after = hpl_graph_node_count(g);
    ASSERT_TRUE(after > before);
    hola_graph_node_t *two = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "gamma_two");
    ASSERT_TRUE(two != NULL);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    teardown_dir();
}

static void test_build_incremental_deleted_file(void) {
    setup_dir("deleted");
    write_file_at(test_dir, "alpha.c",
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "alpha_add") != NULL);
    unsigned before = hpl_graph_node_count(g);

    remove_file_at(test_dir, "alpha.c");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g) < before);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "alpha_add") == NULL);
    ASSERT_TRUE(c.count == 0);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    teardown_dir();
}

static void test_parse_basic(void) {
    const char *text =
        "\xC2\xA7" "graph: nodes=2 edges=1 version=2\n"
        "n1 = file:src/main.c\n"
        "n2 = func:main\n"
        "n1 defines n2\n";
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_TRUE(hpl_graph_parse(text, g) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g) == 2);
    ASSERT_TRUE(hpl_graph_edge_count(g) == 1);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, "src/main.c") != NULL);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "main") != NULL);
    hola_graph_free(g);
}

static void test_parse_with_attrs(void) {
    const char *text =
        "n1 = func:parse_line [lang=c] [line=42]\n";
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_TRUE(hpl_graph_parse(text, g) == 0);
    hola_graph_node_t *n = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "parse_line");
    ASSERT_TRUE(n != NULL);
    ASSERT_TRUE(n->line == 42);
    ASSERT_STR_EQ(hola_graph_node_get_attr(n, "lang"), "c");
    hola_graph_free(g);
}

static void test_parse_roundtrip(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned f = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/a.c");
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "do_work");
    hola_graph_add_edge(g, f, HOLA_GRAPH_PRED_DEFINES, fn);
    char *emitted = hpl_graph_emit_section(g, HOLA_GRAPH_DEFAULT_MAX_NODES);
    ASSERT_TRUE(emitted != NULL);

    hola_knowledge_graph_t *g2 = hola_graph_new();
    ASSERT_TRUE(hpl_graph_parse(emitted, g2) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g2) == hpl_graph_node_count(g));
    ASSERT_TRUE(hpl_graph_edge_count(g2) == hpl_graph_edge_count(g));
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "do_work") != NULL);
    free(emitted);
    hola_graph_free(g2);
    hola_graph_free(g);
}

static void test_emit_section_format(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned f = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "foo");
    hola_graph_add_edge(g, f, HOLA_GRAPH_PRED_DEFINES, fn);
    char *s = hpl_graph_emit_section(g, HOLA_GRAPH_DEFAULT_MAX_NODES);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strncmp(s, "\xC2\xA7" "graph: nodes=2 edges=1 version=", 30) == 0);
    free(s);
    hola_graph_free(g);
}

static void test_emit_section_no_comments(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    char *s = hpl_graph_emit_section(g, HOLA_GRAPH_DEFAULT_MAX_NODES);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "# Nodes") == NULL);
    ASSERT_TRUE(strstr(s, "# Edges") == NULL);
    free(s);
    hola_graph_free(g);
}

static void test_emit_section_max_nodes(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    char *s = hpl_graph_emit_section(g, 128);
    ASSERT_TRUE(s != NULL);
    ASSERT_TRUE(strstr(s, "max_nodes=128") != NULL);
    free(s);
    hola_graph_free(g);
}

static void test_elide_signatures_basic(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "alpha_add");
    hola_graph_node_t *n = hola_graph_get_node(g, fn);
    n->file = strdup("alpha.c");
    const char *content =
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n";
    char *out = NULL;
    ASSERT_TRUE(hpl_graph_elide_signatures(g, content, "alpha.c", &out) == 1);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "/* see \xC2\xA7" "graph n") != NULL);
    ASSERT_TRUE(strstr(out, "alpha_add") == NULL);
    free(out);
    hola_graph_free(g);
}

static void test_elide_signatures_no_match(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "unrelated_fn");
    hola_graph_node_t *n = hola_graph_get_node(g, fn);
    n->file = strdup("other.c");
    const char *content =
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n";
    char *out = NULL;
    ASSERT_TRUE(hpl_graph_elide_signatures(g, content, "alpha.c", &out) == 0);
    ASSERT_TRUE(out == NULL);
    hola_graph_free(g);
}

static void test_elide_imports_basic(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned f = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "alpha.c");
    unsigned inc = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "util.h");
    hola_graph_add_edge(g, f, HOLA_GRAPH_PRED_IMPORTS, inc);
    const char *content =
        "#include \"util.h\"\n"
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n";
    char *out = NULL;
    ASSERT_TRUE(hpl_graph_elide_imports(g, content, "alpha.c", &out) == 1);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "/* includes elided: see \xC2\xA7" "graph") != NULL);
    ASSERT_TRUE(strstr(out, "#include") == NULL);
    free(out);
    hola_graph_free(g);
}

static void test_elide_imports_no_graph(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    const char *content =
        "#include \"util.h\"\n"
        "int alpha_add(int a, int b) {\n"
        "    return a + b;\n"
        "}\n";
    char *out = NULL;
    ASSERT_TRUE(hpl_graph_elide_imports(g, content, "alpha.c", &out) == 0);
    ASSERT_TRUE(out == NULL);
    hola_graph_free(g);
}

static void test_node_count(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    for (int i = 0; i < 5; i++) {
        char name[32];
        snprintf(name, sizeof(name), "node_%d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }
    ASSERT_TRUE(hpl_graph_node_count(g) == 5);
    ASSERT_TRUE(hpl_graph_node_count(NULL) == 0);
    hola_graph_free(g);
}

static void test_edge_count(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned b = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "f1");
    unsigned c = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "f2");
    unsigned d = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "f3");
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, c);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, d);
    ASSERT_TRUE(hpl_graph_edge_count(g) == 3);
    ASSERT_TRUE(hpl_graph_edge_count(NULL) == 0);
    hola_graph_free(g);
}

static void test_build_and_prune(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    for (int i = 0; i < 15; i++) {
        char name[32];
        snprintf(name, sizeof(name), "fn_%02d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }
    ASSERT_TRUE(hpl_graph_node_count(g) == 15);
    ASSERT_TRUE(hola_graph_prune(g, 5, NULL) >= 0);
    ASSERT_TRUE(hpl_graph_node_count(g) == 5);
    hola_graph_free(g);
}

static bool has_file_edge(hola_knowledge_graph_t *g, const char *from, hola_graph_predicate_t pred, const char *to) {
    hola_graph_node_t *a = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, from);
    hola_graph_node_t *b = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, to);
    if (!a || !b) return false;
    for (size_t i = 0; i < g->edge_count; i++)
        if (g->edges[i].subject == a->id && g->edges[i].predicate == pred && g->edges[i].object == b->id) return true;
    return false;
}

static void bump_mtime(const char *dir, const char *name) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    struct utimbuf t = { time(NULL) + 5, time(NULL) + 5 };
    utime(path, &t);
}

static void test_include_edges_survive_rescan_of_included_file(void) {
    setup_dir("incl");
    write_file_at(test_dir, "alpha.c", "#include \"beta.h\"\nint alpha_run(void) {\n    return beta_one();\n}\n");
    write_file_at(test_dir, "gamma.c", "#include \"beta.h\"\nint gamma_run(void) {\n    return 2;\n}\n");
    write_file_at(test_dir, "beta.h", "int beta_one(void);\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(has_file_edge(g, "alpha.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));
    ASSERT_TRUE(has_file_edge(g, "gamma.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));

    write_file_at(test_dir, "beta.h", "int beta_one(void);\nint beta_two(void);\n");
    bump_mtime(test_dir, "beta.h");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "beta_two") != NULL);
    ASSERT_TRUE(has_file_edge(g, "alpha.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));
    ASSERT_TRUE(has_file_edge(g, "gamma.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));

    write_file_at(test_dir, "alpha.c", "#include \"beta.h\"\nint alpha_run(void) {\n    return 3;\n}\n");
    bump_mtime(test_dir, "alpha.c");
    size_t edges_before = g->edge_count;
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(has_file_edge(g, "alpha.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));
    ASSERT_TRUE(g->edge_count == edges_before);

    remove_file_at(test_dir, "beta.h");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(!has_file_edge(g, "alpha.c", HOLA_GRAPH_PRED_IMPORTS, "beta.h"));
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "alpha.c");
    remove_file_at(test_dir, "gamma.c");
    rmdir(test_dir);
}

static void test_struct_names_are_extracted(void) {
    setup_dir("struct");
    write_file_at(test_dir, "alpha.c",
        "typedef struct widget_s {\n    int x;\n} widget_t;\n"
        "typedef struct   spaced_out {\n    int y;\n} spaced_t;\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_STRUCT, "widget_s") != NULL);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_STRUCT, "spaced_out") != NULL);
    for (size_t i = 0; i < g->node_count; i++) {
        if (g->nodes[i].type != HOLA_GRAPH_NODE_STRUCT) continue;
        ASSERT_TRUE(strcmp(g->nodes[i].name, "widget_s") == 0 || strcmp(g->nodes[i].name, "spaced_out") == 0);
    }
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "alpha.c");
    rmdir(test_dir);
}

static hola_graph_node_t *func_named(hola_knowledge_graph_t *g, const char *name) {
    return hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, name);
}

static bool file_defines(hola_knowledge_graph_t *g, const char *file, const char *func_node_name) {
    hola_graph_node_t *f = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, file);
    hola_graph_node_t *n = func_named(g, func_node_name);
    if (!f || !n) return false;
    for (size_t i = 0; i < g->edge_count; i++)
        if (g->edges[i].subject == f->id && g->edges[i].predicate == HOLA_GRAPH_PRED_DEFINES && g->edges[i].object == n->id) return true;
    return false;
}

static void test_definition_shapes(void) {
    setup_dir("shapes");
    write_file_at(test_dir, "alpha.c",
        "#include \"d.h\"\n"
        "/* a { in a comment */\n"
        "static const char *msg = \"{ not a brace\";\n"
        "static int table[] = { 1, 2, 3 };\n"
        "static int (*handlers[])(void) = { 0 };\n"
        "typedef int (*cb_t)(int);\n"
        "HOLA_REGISTER(thing);\n"
        "\n"
        "char **split_words(const char *s,\n"
        "                   int max) {\n"
        "    free(NULL);\n"
        "    if (s) { return 0; }\n"
        "    return 0;\n"
        "}\n"
        "\n"
        "static unsigned\n"
        "gnu_style(void)\n"
        "{\n"
        "    getenv(\"X\");\n"
        "    return 1;\n"
        "}\n"
        "\n"
        "int __attribute__((unused)) with_attr(void) {\n"
        "    return 2;\n"
        "}\n");
    write_file_at(test_dir, "d.h",
        "#ifdef __cplusplus\n"
        "extern \"C\" {\n"
        "#endif\n"
        "int hd_one(int a);\n"
        "char **hd_two(void);\n"
        "#ifdef __cplusplus\n"
        "}\n"
        "#endif\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);

    hola_graph_node_t *sw = func_named(g, "split_words");
    ASSERT_TRUE(sw != NULL && sw->line == 9 && sw->sig && strcmp(sw->sig, "char **split_words(const char *s, int max) {") == 0);
    hola_graph_node_t *gs = func_named(g, "alpha.c::gnu_style");
    ASSERT_TRUE(gs != NULL && gs->line == 17 && gs->file && strcmp(gs->file, "alpha.c") == 0);
    ASSERT_TRUE(func_named(g, "with_attr") != NULL);
    ASSERT_TRUE(file_defines(g, "alpha.c", "split_words"));

    const char *not_functions[] = { "free", "getenv", "if", "HOLA_REGISTER", "handlers", "cb_t", "table", "msg", "X" };
    for (size_t i = 0; i < sizeof(not_functions) / sizeof(not_functions[0]); i++)
        ASSERT_TRUE(func_named(g, not_functions[i]) == NULL);

    hola_graph_node_t *h1 = func_named(g, "hd_one");
    hola_graph_node_t *h2 = func_named(g, "hd_two");
    ASSERT_TRUE(h1 && h2 && h1->sig && h1->sig[strlen(h1->sig) - 1] == ';' && h2->line == 5);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "alpha.c");
    remove_file_at(test_dir, "d.h");
    rmdir(test_dir);
}

static void test_static_functions_are_per_file(void) {
    setup_dir("statics");
    write_file_at(test_dir, "alpha.c", "static int helper(void) {\n    return 1;\n}\nint alpha_pub(void) {\n    return helper();\n}\n");
    write_file_at(test_dir, "beta.c", "\n\nstatic int helper(void) {\n    return 2;\n}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    hola_graph_node_t *a = func_named(g, "alpha.c::helper"), *b = func_named(g, "beta.c::helper");
    ASSERT_TRUE(a != NULL && b != NULL && a != b);
    ASSERT_TRUE(a && a->line == 1 && b && b->line == 3);
    ASSERT_TRUE(file_defines(g, "alpha.c", "alpha.c::helper") && !file_defines(g, "alpha.c", "beta.c::helper"));
    ASSERT_TRUE(file_defines(g, "beta.c", "beta.c::helper") && !file_defines(g, "beta.c", "alpha.c::helper"));
    ASSERT_TRUE(func_named(g, "alpha_pub") != NULL);

    write_file_at(test_dir, "beta.c", "\n\n\nstatic int helper(void) {\n    return 3;\n}\n");
    bump_mtime(test_dir, "beta.c");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    a = func_named(g, "alpha.c::helper"); b = func_named(g, "beta.c::helper");
    ASSERT_TRUE(a != NULL && a->line == 1 && b != NULL && b->line == 4);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "alpha.c");
    remove_file_at(test_dir, "beta.c");
    rmdir(test_dir);
}

static void test_unbalanced_preprocessor_branches_recover(void) {
    setup_dir("ppbal");
    write_file_at(test_dir, "alpha.c",
        "#if A\nint f1(void) {\n#else\nint f1(void) {\n#endif\n    return 0;\n}\n\nint after_resync(void) {\n    return 1;\n}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(func_named(g, "f1") != NULL);
    ASSERT_TRUE(func_named(g, "after_resync") != NULL);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "alpha.c");
    rmdir(test_dir);
}

static void test_shared_symbol_survives_header_rescan(void) {
    setup_dir("shared");
    write_file_at(test_dir, "gamma.c", "int shared_fn(void) {\n    return 1;\n}\n");
    write_file_at(test_dir, "beta.h", "int shared_fn(void);\nint only_in_header(void);\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    hola_graph_node_t *gc = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, "gamma.c");
    hola_graph_node_t *sf = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "shared_fn");
    ASSERT_TRUE(gc != NULL && sf != NULL);
    ASSERT_TRUE(sf && sf->file && strcmp(sf->file, "gamma.c") == 0 && sf->line == 1);
    hola_graph_node_t *oh = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "only_in_header");
    ASSERT_TRUE(oh && oh->file && strcmp(oh->file, "beta.h") == 0);

    write_file_at(test_dir, "beta.h", "int shared_fn(void);\n");
    bump_mtime(test_dir, "beta.h");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    gc = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, "gamma.c");
    sf = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "shared_fn");
    ASSERT_TRUE(gc != NULL && sf != NULL);
    bool defined_by_gamma = false;
    for (size_t i = 0; gc && sf && i < g->edge_count; i++)
        if (g->edges[i].subject == gc->id && g->edges[i].predicate == HOLA_GRAPH_PRED_DEFINES && g->edges[i].object == sf->id)
            defined_by_gamma = true;
    ASSERT_TRUE(defined_by_gamma);
    ASSERT_TRUE(sf && sf->file && strcmp(sf->file, "gamma.c") == 0);
    write_file_at(test_dir, "gamma.c", "\nint shared_fn(void) {\n    return 2;\n}\n");
    bump_mtime(test_dir, "gamma.c");
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    sf = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "shared_fn");
    ASSERT_TRUE(sf && sf->file && strcmp(sf->file, "gamma.c") == 0 && sf->line == 2);
    ASSERT_TRUE(hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "only_in_header") == NULL);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    remove_file_at(test_dir, "gamma.c");
    remove_file_at(test_dir, "beta.h");
    rmdir(test_dir);
}

static void test_limited_scan_is_breadth_first_and_resumable(void) {
    setup_dir("bfs");
    char sub[600];
    const char *dirs[] = {"apps", "apps/clock", "dist", "dist/deps", "vendor", "deep", "deep/a", "deep/a/b", NULL};
    for (int i = 0; dirs[i]; i++) {
        snprintf(sub, sizeof(sub), "%s/%s", test_dir, dirs[i]);
        mkdir(sub, 0755);
    }
    snprintf(sub, sizeof(sub), "%s/apps/clock", test_dir);
    write_file_at(sub, "clock.c", "int clock_draw(void) {\n    return 1;\n}\n");
    snprintf(sub, sizeof(sub), "%s/dist/deps", test_dir);
    write_file_at(sub, "dep.c", "int dep_fn(void) {\n    return 2;\n}\n");
    snprintf(sub, sizeof(sub), "%s/vendor", test_dir);
    write_file_at(sub, "v.c", "int vendor_fn(void) {\n    return 3;\n}\n");
    snprintf(sub, sizeof(sub), "%s/deep/a/b", test_dir);
    write_file_at(sub, "deep.c", "int deep_fn(void) {\n    return 4;\n}\n");

    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    bool complete = true;

    ASSERT_TRUE(hpl_graph_build_incremental_ex(g, &c, test_dir, 10, 5000, &complete) == 0);
    ASSERT_TRUE(!complete);
    ASSERT_TRUE(func_named(g, "clock_draw") != NULL);
    ASSERT_TRUE(func_named(g, "deep_fn") != NULL);
    ASSERT_TRUE(func_named(g, "dep_fn") == NULL);
    ASSERT_TRUE(hpl_graph_build_incremental_ex(g, &c, test_dir, 1000000, 5000, &complete) == 0);
    ASSERT_TRUE(complete);
    ASSERT_TRUE(func_named(g, "dep_fn") != NULL && func_named(g, "vendor_fn") != NULL);
    ASSERT_TRUE(hpl_graph_build_incremental_ex(g, &c, "/nonexistent/hola/root", 10, 100, NULL) == -1);
    hpl_graph_cache_free(&c);
    hola_graph_free(g);
    char cmd[700];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", test_dir);
    (void)system(cmd);
}

static void test_parse_keeps_saved_ids(void) {
    char text[512];
    snprintf(text, sizeof(text), "\xC2\xA7graph: nodes=2 edges=1 version=2\n"
             "n3 = file:src/a.c\n"
             "n7 = func:do_work [file=src/a.c] [line=4]\n"
             "n3 %s n7\n", hola_graph_predicate_name(HOLA_GRAPH_PRED_DEFINES));
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_TRUE(hpl_graph_parse(text, g) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g) == 2);
    ASSERT_TRUE(hpl_graph_edge_count(g) == 1);
    hola_graph_node_t *fn = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "do_work");
    ASSERT_TRUE(fn != NULL && fn->id == 7);
    ASSERT_TRUE(g->edges[0].subject == 3 && g->edges[0].object == 7);
    ASSERT_TRUE(g->next_id == 8);
    hola_graph_free(g);
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fputs(text, f);
    fclose(f);
    return 0;
}

static void test_index_save_load_roundtrip(void) {
    setup_dir("index");
    write_file_at(test_dir, "alpha.c",
        "int alpha_one(void) {\n    return 1;\n}\n"
        "int alpha_two(void) {\n    return alpha_one();\n}\n");
    write_file_at(test_dir, "beta.c", "int beta_run(void) {\n    return 2;\n}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    ASSERT_TRUE(c.count == 2);

    char path[4096];
    snprintf(path, sizeof(path), "%s/graph.hpl", test_dir);
    ASSERT_TRUE(hpl_graph_index_save(g, &c, path) == 0);
    char tmp[4200];
    snprintf(tmp, sizeof(tmp), "%s.%ld.tmp", path, (long)getpid());
    ASSERT_TRUE(access(tmp, F_OK) != 0);

    hola_knowledge_graph_t *g2 = hola_graph_new();
    hpl_graph_cache_t c2;
    hpl_graph_cache_init(&c2);
    ASSERT_TRUE(hpl_graph_index_load(g2, &c2, path) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g2) == hpl_graph_node_count(g));
    ASSERT_TRUE(hpl_graph_edge_count(g2) == hpl_graph_edge_count(g));
    for (size_t i = 0; i < g->node_count; i++) {
        const hola_graph_node_t *a = &g->nodes[i];
        const hola_graph_node_t *b = hola_graph_get_node(g2, a->id);
        ASSERT_TRUE(b != NULL);
        if (!b) continue;
        ASSERT_TRUE(a->type == b->type);
        ASSERT_TRUE(strcmp(a->name, b->name) == 0);
        ASSERT_TRUE((a->file == NULL) == (b->file == NULL) && (!a->file || strcmp(a->file, b->file) == 0));
        ASSERT_TRUE(a->line == b->line);
        ASSERT_TRUE(strcmp(a->hash, b->hash) == 0);
    }
    for (size_t i = 0; i < g->edge_count; i++) {
        ASSERT_TRUE(g->edges[i].subject == g2->edges[i].subject);
        ASSERT_TRUE(g->edges[i].predicate == g2->edges[i].predicate);
        ASSERT_TRUE(g->edges[i].object == g2->edges[i].object);
    }
    ASSERT_TRUE(c2.count == c.count);
    for (size_t i = 0; i < c.count; i++) {
        hpl_graph_file_state_t *e = NULL;
        for (size_t j = 0; j < c2.count; j++)
            if (strcmp(c2.files[j].path, c.files[i].path) == 0) e = &c2.files[j];
        ASSERT_TRUE(e != NULL);
        if (e) {
            ASSERT_TRUE(e->mtime == c.files[i].mtime);
            ASSERT_STR_EQ(e->hash, c.files[i].hash);
        }
    }

    unsigned before = hpl_graph_node_count(g2);
    ASSERT_TRUE(hpl_graph_build_incremental(g2, &c2, test_dir) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g2) == before);

    hola_graph_free(g2);
    hpl_graph_cache_free(&c2);
    hola_graph_free(g);
    hpl_graph_cache_free(&c);
    remove_file_at(test_dir, "graph.hpl");
    remove_file_at(test_dir, "alpha.c");
    teardown_dir();
}

static void test_index_load_then_rescan_changed(void) {
    setup_dir("reindex");
    write_file_at(test_dir, "alpha.c", "int alpha_one(void) {\n    return 1;\n}\n");
    write_file_at(test_dir, "beta.c", "int beta_run(void) {\n    return 2;\n}\n");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_build_incremental(g, &c, test_dir) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s/graph.hpl", test_dir);
    ASSERT_TRUE(hpl_graph_index_save(g, &c, path) == 0);
    hola_graph_free(g);
    hpl_graph_cache_free(&c);

    write_file_at(test_dir, "alpha.c",
        "int alpha_one(void) {\n    return 1;\n}\nint alpha_new(void) {\n    return 3;\n}\n");
    struct stat st;
    char apath[4096];
    snprintf(apath, sizeof(apath), "%s/alpha.c", test_dir);
    stat(apath, &st);
    struct utimbuf ut = { st.st_mtime + 5, st.st_mtime + 5 };
    utime(apath, &ut);
    remove_file_at(test_dir, "beta.c");

    hola_knowledge_graph_t *g2 = hola_graph_new();
    hpl_graph_cache_t c2;
    hpl_graph_cache_init(&c2);
    ASSERT_TRUE(hpl_graph_index_load(g2, &c2, path) == 0);
    ASSERT_TRUE(hpl_graph_build_incremental(g2, &c2, test_dir) == 0);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "alpha_new") != NULL);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "beta_run") == NULL);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "alpha_one") != NULL);
    ASSERT_TRUE(c2.count == 1);
    hola_graph_free(g2);
    hpl_graph_cache_free(&c2);
    remove_file_at(test_dir, "graph.hpl");
    remove_file_at(test_dir, "alpha.c");
    rmdir(test_dir);
}

static void test_index_rejects_bad_files(void) {
    setup_dir("badindex");
    char path[4096];
    snprintf(path, sizeof(path), "%s/graph.hpl", test_dir);
    const char *bad[] = {
        "garbage that is not an index\n",
        "#hola-knowledge-index format=99\n\xC2\xA7graph: nodes=0 edges=0 version=2\n#files=0\n#end\n",
        "#hola-knowledge-index format=1\n\xC2\xA7graph: nodes=0 edges=0 version=2\n#files=0\n",
        "#hola-knowledge-index format=1\n\xC2\xA7graph: nodes=5 edges=0 version=2\n#files=0\n#end\n",
        "#hola-knowledge-index format=1\n\xC2\xA7graph: nodes=1 edges=0 version=2\n"
        "n1 = file:a.c\n#files=1\nf 12 abcdef12 ../escape.c\n#end\n",
        "#hola-knowledge-index format=1\n\xC2\xA7graph: nodes=2 edges=1 version=2\n"
        "n1 = file:a.c\nn2 = func:f\nn1 defines n9\n#files=0\n#end\n",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        write_text(path, bad[i]);
        hola_knowledge_graph_t *g = hola_graph_new();
        hpl_graph_cache_t c;
        hpl_graph_cache_init(&c);
        ASSERT_TRUE(hpl_graph_index_load(g, &c, path) != 0);
        hola_graph_free(g);
        hpl_graph_cache_free(&c);
    }
    remove_file_at(test_dir, "graph.hpl");
    hola_knowledge_graph_t *g = hola_graph_new();
    hpl_graph_cache_t c;
    hpl_graph_cache_init(&c);
    ASSERT_TRUE(hpl_graph_index_load(g, &c, path) != 0);
    hola_graph_free(g);
    hpl_graph_cache_free(&c);
    rmdir(test_dir);
}

static void test_emit_parse_escapes_brackets(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "pages/[id].tsx");
    unsigned b = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "pages/[slug].tsx");
    unsigned f = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "takes_arrays");
    unsigned w = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "back\\slash name");
    hola_graph_node_t *fn = hola_graph_get_node(g, f);
    fn->sig = strdup("int takes_arrays(char *argv[], int n) {");
    fn->file = strdup("src/[odd].c");
    fn->line = 12;
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, f);
    hola_graph_add_edge(g, b, HOLA_GRAPH_PRED_DEFINES, w);

    char *text = hpl_graph_emit_section(g, HOLA_GRAPH_DEFAULT_MAX_NODES);
    ASSERT_TRUE(text != NULL);
    hola_knowledge_graph_t *g2 = hola_graph_new();
    ASSERT_TRUE(hpl_graph_parse(text, g2) == 0);
    ASSERT_TRUE(hpl_graph_node_count(g2) == 4);
    ASSERT_TRUE(hpl_graph_edge_count(g2) == 2);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FILE, "pages/[id].tsx") != NULL);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FILE, "pages/[slug].tsx") != NULL);
    ASSERT_TRUE(hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "back\\slash name") != NULL);
    hola_graph_node_t *fn2 = hola_graph_find_node(g2, HOLA_GRAPH_NODE_FUNC, "takes_arrays");
    ASSERT_TRUE(fn2 != NULL);
    if (fn2) {
        ASSERT_TRUE(fn2->sig != NULL && strcmp(fn2->sig, "int takes_arrays(char *argv[], int n) {") == 0);
        ASSERT_TRUE(fn2->file != NULL && strcmp(fn2->file, "src/[odd].c") == 0);
        ASSERT_TRUE(fn2->line == 12);
    }
    free(text);
    hola_graph_free(g2);
    hola_graph_free(g);
}

int main(void) {
    test_limited_scan_is_breadth_first_and_resumable();
    test_definition_shapes();
    test_static_functions_are_per_file();
    test_unbalanced_preprocessor_branches_recover();
    test_shared_symbol_survives_header_rescan();
    test_include_edges_survive_rescan_of_included_file();
    test_struct_names_are_extracted();
    test_cache_init_free();
    test_build_incremental_first_scan();
    test_build_incremental_unchanged();
    test_build_incremental_changed_file();
    test_build_incremental_deleted_file();
    test_parse_basic();
    test_parse_with_attrs();
    test_parse_roundtrip();
    test_emit_section_format();
    test_emit_section_no_comments();
    test_emit_section_max_nodes();
    test_elide_signatures_basic();
    test_elide_signatures_no_match();
    test_elide_imports_basic();
    test_elide_imports_no_graph();
    test_node_count();
    test_edge_count();
    test_build_and_prune();
    test_parse_keeps_saved_ids();
    test_emit_parse_escapes_brackets();
    test_index_save_load_roundtrip();
    test_index_load_then_rescan_changed();
    test_index_rejects_bad_files();

    printf("test_hpl_graph: %d checks, %d failures\n", test_count, fail_count);
    return fail_count ? 1 : 0;
}
