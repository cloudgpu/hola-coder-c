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
#include "hola/knowledge_graph.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

TEST(new_free) {
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_NOT_NULL(g);
    ASSERT_EQ((int)g->node_count, 0);
    ASSERT_EQ((int)g->edge_count, 0);
    ASSERT_EQ((int)g->next_id, 1);
    ASSERT_EQ((int)g->version, HOLA_GRAPH_SCHEMA_VERSION);
    hola_graph_free(g);
}

TEST(add_node_basic) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/main.c");
    ASSERT_TRUE(id > 0);
    ASSERT_EQ((int)g->node_count, 1);
    ASSERT_EQ((int)g->next_id, 2);

    hola_graph_node_t *node = hola_graph_get_node(g, id);
    ASSERT_NOT_NULL(node);
    ASSERT_EQ((int)node->type, (int)HOLA_GRAPH_NODE_FILE);
    ASSERT_STREQ(node->name, "src/main.c");
    hola_graph_free(g);
}

TEST(add_node_dedup) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id1 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");
    unsigned id2 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");
    ASSERT_EQ(id1, id2);
    ASSERT_EQ((int)g->node_count, 1);

    unsigned id3 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_tool_dispatch");
    ASSERT_TRUE(id3 != id1);
    ASSERT_EQ((int)g->node_count, 2);
    hola_graph_free(g);
}

TEST(add_node_different_type_same_name) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id1 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "agent");
    unsigned id2 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "agent");
    ASSERT_TRUE(id1 != id2);
    ASSERT_EQ((int)g->node_count, 2);
    hola_graph_free(g);
}

TEST(find_node) {
    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/agent.c");
    hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");

    hola_graph_node_t *n = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");
    ASSERT_NOT_NULL(n);
    ASSERT_STREQ(n->name, "hola_agent_run");

    n = hola_graph_find_node(g, HOLA_GRAPH_NODE_FUNC, "nonexistent");
    ASSERT_NULL(n);

    n = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, "src/agent.c");
    ASSERT_NOT_NULL(n);
    hola_graph_free(g);
}

TEST(get_node_by_id) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id = hola_graph_add_node(g, HOLA_GRAPH_NODE_STRUCT, "hola_agent_t");
    ASSERT_TRUE(id > 0);

    hola_graph_node_t *n = hola_graph_get_node(g, id);
    ASSERT_NOT_NULL(n);
    ASSERT_STREQ(n->name, "hola_agent_t");

    n = hola_graph_get_node(g, 999);
    ASSERT_NULL(n);

    n = hola_graph_get_node(g, 0);
    ASSERT_NULL(n);
    hola_graph_free(g);
}

TEST(node_set_get_attr) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "my_func");
    hola_graph_node_t *n = hola_graph_get_node(g, id);

    ASSERT_EQ(hola_graph_node_set_attr(n, "lang", "c"), 0);
    ASSERT_EQ(hola_graph_node_set_attr(n, "line", "42"), 0);

    ASSERT_STREQ(hola_graph_node_get_attr(n, "lang"), "c");
    ASSERT_STREQ(hola_graph_node_get_attr(n, "line"), "42");
    ASSERT_NULL(hola_graph_node_get_attr(n, "nonexistent"));

    ASSERT_EQ(hola_graph_node_set_attr(n, "lang", "python"), 0);
    ASSERT_STREQ(hola_graph_node_get_attr(n, "lang"), "python");
    ASSERT_EQ((int)n->attr_count, 2);
    hola_graph_free(g);
}

TEST(node_set_attr_null_value) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "test.c");
    hola_graph_node_t *n = hola_graph_get_node(g, id);

    ASSERT_EQ(hola_graph_node_set_attr(n, "deprecated", NULL), 0);
    ASSERT_NULL(hola_graph_node_get_attr(n, "deprecated"));
    hola_graph_free(g);
}

TEST(add_edge_basic) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned f1 = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/agent.c");
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");

    ASSERT_EQ(hola_graph_add_edge(g, f1, HOLA_GRAPH_PRED_DEFINES, fn), 0);
    ASSERT_EQ((int)g->edge_count, 1);

    hola_graph_edge_t *e = &g->edges[0];
    ASSERT_EQ((int)e->subject, (int)f1);
    ASSERT_EQ((int)e->predicate, (int)HOLA_GRAPH_PRED_DEFINES);
    ASSERT_EQ((int)e->object, (int)fn);
    hola_graph_free(g);
}

TEST(add_edge_idempotent) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned b = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "func_b");

    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    ASSERT_EQ((int)g->edge_count, 1);
    hola_graph_free(g);
}

TEST(add_edge_invalid) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");

    ASSERT_EQ(hola_graph_add_edge(g, 0, HOLA_GRAPH_PRED_CALLS, a), -1);
    ASSERT_EQ(hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_CALLS, 0), -1);
    ASSERT_EQ(hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_CALLS, 999), -1);
    ASSERT_EQ((int)g->edge_count, 0);
    hola_graph_free(g);
}

TEST(add_edge_different_predicates) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned b = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "func_b");

    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_IMPORTS, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_CONTAINS, b);
    ASSERT_EQ((int)g->edge_count, 3);
    hola_graph_free(g);
}

TEST(node_type_name_roundtrip) {
    for (int i = 0; i <= (int)HOLA_GRAPH_NODE_EXTERN; i++) {
        hola_graph_node_type_t type = (hola_graph_node_type_t)i;
        const char *name = hola_graph_node_type_name(type);
        ASSERT_NOT_NULL(name);
        ASSERT_TRUE(strlen(name) > 0);

        hola_graph_node_type_t back;
        ASSERT_EQ(hola_graph_node_type_from_name(name, &back), 0);
        ASSERT_EQ((int)back, i);
    }
}

TEST(predicate_name_roundtrip) {
    for (int i = 0; i <= (int)HOLA_GRAPH_PRED_MAPS_TO; i++) {
        hola_graph_predicate_t pred = (hola_graph_predicate_t)i;
        const char *name = hola_graph_predicate_name(pred);
        ASSERT_NOT_NULL(name);
        ASSERT_TRUE(strlen(name) > 0);

        hola_graph_predicate_t back;
        ASSERT_EQ(hola_graph_predicate_from_name(name, &back), 0);
        ASSERT_EQ((int)back, i);
    }
}

TEST(node_type_from_unknown) {
    hola_graph_node_type_t type;
    ASSERT_EQ(hola_graph_node_type_from_name("nonexistent", &type), -1);
    ASSERT_EQ(hola_graph_node_type_from_name(NULL, &type), -1);
}

TEST(predicate_from_unknown) {
    hola_graph_predicate_t pred;
    ASSERT_EQ(hola_graph_predicate_from_name("nonexistent", &pred), -1);
    ASSERT_EQ(hola_graph_predicate_from_name(NULL, &pred), -1);
}

TEST(build_scans_project) {

    hola_knowledge_graph_t *g = hola_graph_new();
    int rc = hola_graph_build(g, ".");
    ASSERT_EQ(rc, 0);

    ASSERT_TRUE(g->node_count > 0);
    ASSERT_TRUE(g->edge_count > 0);

    hola_graph_node_t *agent_c = hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, "src/agent.c");
    ASSERT_NOT_NULL(agent_c);

    hola_graph_node_t *src_dir = hola_graph_find_node(g, HOLA_GRAPH_NODE_DIR, "src");
    ASSERT_NOT_NULL(src_dir);

    bool found_func = false;
    if (agent_c) {
        for (size_t i = 0; i < g->edge_count; i++) {
            if (g->edges[i].subject == agent_c->id &&
                g->edges[i].predicate == HOLA_GRAPH_PRED_DEFINES) {
                found_func = true;
                break;
            }
        }
    }
    ASSERT_TRUE(found_func);

    hola_graph_free(g);
}

TEST(build_skips_git_dir) {
    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_build(g, ".");

    hola_graph_node_t *git = hola_graph_find_node(g, HOLA_GRAPH_NODE_DIR, ".git");
    ASSERT_NULL(git);

    hola_graph_node_t *build = hola_graph_find_node(g, HOLA_GRAPH_NODE_DIR, "build");
    ASSERT_NULL(build);

    hola_graph_free(g);
}

TEST(build_skips_hidden_dirs) {

    char root[] = "/tmp/hola_graph_hidden_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    char dir[64], file[96];
    snprintf(dir, sizeof(dir), "%s/.tools", root);
    snprintf(file, sizeof(file), "%s/.tools/hidden.c", root);
    mkdir(dir, 0755);
    FILE *f = fopen(file, "w");
    ASSERT_NOT_NULL(f);
    fputs("int hidden_tool_fn(void) { return 0; }\n", f);
    fclose(f);

    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_build(g, root);
    ASSERT_NULL(hola_graph_find_node(g, HOLA_GRAPH_NODE_DIR, ".tools"));
    ASSERT_NULL(hola_graph_find_node(g, HOLA_GRAPH_NODE_FILE, ".tools/hidden.c"));
    hola_graph_free(g);

    unlink(file);
    rmdir(dir);
    rmdir(root);
}

TEST(build_idempotent) {
    hola_knowledge_graph_t *g = hola_graph_new();
    hola_graph_build(g, ".");
    size_t count1 = g->node_count;
    size_t edges1 = g->edge_count;

    hola_graph_build(g, ".");
    size_t count2 = g->node_count;
    size_t edges2 = g->edge_count;

    ASSERT_EQ(count1, count2);
    ASSERT_EQ(edges1, edges2);
    hola_graph_free(g);
}

TEST(prune_noop_when_under_limit) {
    hola_knowledge_graph_t *g = hola_graph_new();
    for (int i = 0; i < 10; i++) {
        char name[32];
        snprintf(name, sizeof(name), "func_%d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }
    int pruned = hola_graph_prune(g, 100, NULL);
    ASSERT_EQ(pruned, 0);
    ASSERT_EQ((int)g->node_count, 10);
    hola_graph_free(g);
}

TEST(prune_removes_excess) {
    hola_knowledge_graph_t *g = hola_graph_new();
    for (int i = 0; i < 20; i++) {
        char name[32];
        snprintf(name, sizeof(name), "func_%d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }
    int pruned = hola_graph_prune(g, 10, NULL);
    ASSERT_TRUE(pruned > 0);
    ASSERT_TRUE(g->node_count <= 10);
    hola_graph_free(g);
}

TEST(prune_removes_edges_for_pruned_nodes) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned a = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "a.c");
    unsigned b = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "func_b");
    unsigned c = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "func_c");

    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, b);
    hola_graph_add_edge(g, a, HOLA_GRAPH_PRED_DEFINES, c);
    ASSERT_EQ((int)g->edge_count, 2);

    int pruned = hola_graph_prune(g, 1, NULL);
    ASSERT_TRUE(pruned >= 2);
    ASSERT_EQ((int)g->edge_count, 0);
    hola_graph_free(g);
}

TEST(prune_task_keywords_boost) {
    hola_knowledge_graph_t *g = hola_graph_new();

    hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");
    for (int i = 0; i < 20; i++) {
        char name[32];
        snprintf(name, sizeof(name), "other_func_%d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }

    hola_graph_prune(g, 5, "agent");

    bool found_agent = false;
    for (size_t i = 0; i < g->node_count; i++) {
        if (g->nodes[i].name && strstr(g->nodes[i].name, "agent"))
            found_agent = true;
    }
    ASSERT_TRUE(found_agent);
    hola_graph_free(g);
}

TEST(emit_basic) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned f = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/test.c");
    unsigned fn = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "test_func");
    hola_graph_add_edge(g, f, HOLA_GRAPH_PRED_DEFINES, fn);

    char *out = hola_graph_emit(g);
    ASSERT_NOT_NULL(out);

    ASSERT_TRUE(strstr(out, "\xC2\xA7graph:") != NULL);
    ASSERT_TRUE(strstr(out, "nodes=2") != NULL);
    ASSERT_TRUE(strstr(out, "edges=1") != NULL);

    ASSERT_TRUE(strstr(out, "file:src/test.c") != NULL);
    ASSERT_TRUE(strstr(out, "func:test_func") != NULL);

    ASSERT_TRUE(strstr(out, "defines") != NULL);

    free(out);
    hola_graph_free(g);
}

TEST(emit_with_attributes) {
    hola_knowledge_graph_t *g = hola_graph_new();
    unsigned id = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "my_func");
    hola_graph_node_t *n = hola_graph_get_node(g, id);
    hola_graph_node_set_attr(n, "lang", "c");
    hola_graph_node_set_attr(n, "line", "42");
    n->file = strdup("src/test.c");
    n->line = 42;

    char *out = hola_graph_emit(g);
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strstr(out, "[lang=c]") != NULL);
    ASSERT_TRUE(strstr(out, "[line=42]") != NULL);
    ASSERT_TRUE(strstr(out, "[file=src/test.c]") != NULL);
    free(out);
    hola_graph_free(g);
}

TEST(emit_empty_graph) {
    hola_knowledge_graph_t *g = hola_graph_new();
    char *out = hola_graph_emit(g);
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strstr(out, "nodes=0") != NULL);
    ASSERT_TRUE(strstr(out, "edges=0") != NULL);
    free(out);
    hola_graph_free(g);
}

TEST(emit_null_graph) {
    char *out = hola_graph_emit(NULL);
    ASSERT_NULL(out);
}

TEST(stress_many_nodes) {
    hola_knowledge_graph_t *g = hola_graph_new();
    for (int i = 0; i < 200; i++) {
        char name[32];
        snprintf(name, sizeof(name), "func_%04d", i);
        hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, name);
    }
    ASSERT_EQ((int)g->node_count, 200);

    for (unsigned i = 1; i < 200; i++) {
        hola_graph_add_edge(g, i, HOLA_GRAPH_PRED_CALLS, i + 1);
    }
    ASSERT_EQ((int)g->edge_count, 199);

    char *out = hola_graph_emit(g);
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(strstr(out, "nodes=200") != NULL);
    ASSERT_TRUE(strstr(out, "edges=199") != NULL);
    free(out);
    hola_graph_free(g);
}

TEST(emit_is_order_independent) {
    hola_knowledge_graph_t *a = hola_graph_new();
    unsigned a_f1 = hola_graph_add_node(a, HOLA_GRAPH_NODE_FILE, "src/a.c");
    unsigned a_f2 = hola_graph_add_node(a, HOLA_GRAPH_NODE_FILE, "src/b.c");
    unsigned a_fn1 = hola_graph_add_node(a, HOLA_GRAPH_NODE_FUNC, "alpha");
    unsigned a_fn2 = hola_graph_add_node(a, HOLA_GRAPH_NODE_FUNC, "beta");
    hola_graph_add_edge(a, a_f1, HOLA_GRAPH_PRED_DEFINES, a_fn1);
    hola_graph_add_edge(a, a_f2, HOLA_GRAPH_PRED_DEFINES, a_fn2);
    hola_graph_add_edge(a, a_fn1, HOLA_GRAPH_PRED_CALLS, a_fn2);

    hola_knowledge_graph_t *b = hola_graph_new();
    unsigned b_fn2 = hola_graph_add_node(b, HOLA_GRAPH_NODE_FUNC, "beta");
    unsigned b_fn1 = hola_graph_add_node(b, HOLA_GRAPH_NODE_FUNC, "alpha");
    unsigned b_f2 = hola_graph_add_node(b, HOLA_GRAPH_NODE_FILE, "src/b.c");
    unsigned b_f1 = hola_graph_add_node(b, HOLA_GRAPH_NODE_FILE, "src/a.c");
    hola_graph_add_edge(b, b_fn1, HOLA_GRAPH_PRED_CALLS, b_fn2);
    hola_graph_add_edge(b, b_f2, HOLA_GRAPH_PRED_DEFINES, b_fn2);
    hola_graph_add_edge(b, b_f1, HOLA_GRAPH_PRED_DEFINES, b_fn1);

    char *ea = hola_graph_emit(a);
    char *eb = hola_graph_emit(b);
    ASSERT_NOT_NULL(ea);
    ASSERT_NOT_NULL(eb);
    ASSERT_TRUE(strcmp(ea, eb) == 0);

    free(ea);
    free(eb);
    hola_graph_free(a);
    hola_graph_free(b);
}

int main(void) {
    printf("RUN test_knowledge_graph\n");
    RUN_TEST(new_free);
    RUN_TEST(add_node_basic);
    RUN_TEST(add_node_dedup);
    RUN_TEST(add_node_different_type_same_name);
    RUN_TEST(find_node);
    RUN_TEST(get_node_by_id);
    RUN_TEST(node_set_get_attr);
    RUN_TEST(node_set_attr_null_value);
    RUN_TEST(add_edge_basic);
    RUN_TEST(add_edge_idempotent);
    RUN_TEST(add_edge_invalid);
    RUN_TEST(add_edge_different_predicates);
    RUN_TEST(node_type_name_roundtrip);
    RUN_TEST(predicate_name_roundtrip);
    RUN_TEST(node_type_from_unknown);
    RUN_TEST(predicate_from_unknown);
    RUN_TEST(build_scans_project);
    RUN_TEST(build_skips_git_dir);
    RUN_TEST(build_skips_hidden_dirs);
    RUN_TEST(build_idempotent);
    RUN_TEST(prune_noop_when_under_limit);
    RUN_TEST(prune_removes_excess);
    RUN_TEST(prune_removes_edges_for_pruned_nodes);
    RUN_TEST(prune_task_keywords_boost);
    RUN_TEST(emit_basic);
    RUN_TEST(emit_with_attributes);
    RUN_TEST(emit_empty_graph);
    RUN_TEST(emit_null_graph);
    RUN_TEST(stress_many_nodes);
    RUN_TEST(emit_is_order_independent);
    return REPORT();
}
