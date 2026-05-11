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
#include "hola/rag.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

#define TEST_PATH "/tmp/hola_rag_test_index.bin"

static void write_bytes(const char *path, const unsigned char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(1);
    }
    if (len > 0) fwrite(data, 1, len, f);
    fclose(f);
}

static void truncate_file(const char *path, size_t keep) {
    FILE *f = fopen(path, "r+b");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(1);
    }
    if (ftruncate(fileno(f), (off_t)keep) != 0) {
        fprintf(stderr, "truncate failed\n");
        exit(1);
    }
    fclose(f);
}

TEST(new_free) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    size_t count = 99;
    ASSERT_EQ((int)hola_rag_entry_count(idx, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 0L);
    hola_rag_index_free(idx);
    hola_rag_index_free(NULL);
}

TEST(add_text_basic) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "doc1", "alpha beta gamma"), (int)HOLA_RAG_OK);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "doc1", &e), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(e);
    ASSERT_STREQ(e->id, "doc1");
    ASSERT_STREQ(e->text, "alpha beta gamma");
    ASSERT_EQ((int)e->source, (int)HOLA_RAG_SOURCE_TEXT);
    ASSERT_EQ((int)e->term_count, 3);
    size_t count = 0;
    hola_rag_entry_count(idx, &count);
    ASSERT_EQ((long)count, 1L);
    hola_rag_index_free(idx);
}

TEST(add_text_duplicate) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "doc1", "alpha beta"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "doc1", "different text"), (int)HOLA_RAG_ERR_DUPLICATE);
    size_t count = 0;
    hola_rag_entry_count(idx, &count);
    ASSERT_EQ((long)count, 1L);
    hola_rag_index_free(idx);
}

TEST(add_text_invalid_args) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(NULL, "x", "y"), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_add_text(idx, NULL, "y"), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_add_text(idx, "x", NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_add_text(idx, "", "y"), (int)HOLA_RAG_ERR_INVALID);
    char long_id[HOLA_RAG_MAX_ID_LEN + 2];
    memset(long_id, 'a', sizeof(long_id) - 1);
    long_id[sizeof(long_id) - 1] = '\0';
    ASSERT_EQ((int)hola_rag_add_text(idx, long_id, "y"), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(get_missing) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "some text");
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "nope", &e), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_NULL(e);
    ASSERT_EQ((int)hola_rag_get(idx, NULL, &e), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_get(idx, "doc1", NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_get(NULL, "doc1", &e), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(list_ids_basic) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "charlie", "c text");
    hola_rag_add_text(idx, "alpha", "a text");
    hola_rag_add_text(idx, "bravo", "b text");
    char **ids = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_list_ids(idx, &ids, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 3L);
    ASSERT_NOT_NULL(ids);
    ASSERT_STREQ(ids[0], "alpha");
    ASSERT_STREQ(ids[1], "bravo");
    ASSERT_STREQ(ids[2], "charlie");
    hola_rag_free_id_list(ids, count);
    hola_rag_index_free(idx);
}

TEST(list_ids_invalid) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    char **ids = NULL;
    size_t count = 5;
    ASSERT_EQ((int)hola_rag_list_ids(idx, NULL, &count), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_list_ids(idx, &ids, NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_list_ids(NULL, &ids, &count), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_free_id_list(NULL, 0);
    hola_rag_index_free(idx);
}

TEST(list_ids_empty) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    char **ids = (char **)0x1;
    size_t count = 5;
    ASSERT_EQ((int)hola_rag_list_ids(idx, &ids, &count), (int)HOLA_RAG_OK);
    ASSERT_NULL(ids);
    ASSERT_EQ((long)count, 0L);
    hola_rag_index_free(idx);
}

TEST(query_empty_index) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "anything", 10, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_NULL(results);
    ASSERT_EQ((long)count, 0L);
    hola_rag_index_free(idx);
}

TEST(query_no_match) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta gamma");
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "zeta omega", 10, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_NULL(results);
    ASSERT_EQ((long)count, 0L);
    hola_rag_free_results(NULL, 0);
    hola_rag_index_free(idx);
}

TEST(query_invalid_args) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(NULL, "q", 10, &results, &count), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_query(idx, NULL, 10, &results, &count), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_query(idx, "q", 10, NULL, &count), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_query(idx, "q", 10, &results, NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_query(idx, "", 10, &results, &count), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_query(idx, "!! ??", 10, &results, &count), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(query_ranking) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "a", "alpha alpha alpha alpha beta");
    hola_rag_add_text(idx, "b", "alpha beta");
    hola_rag_add_text(idx, "c", "gamma delta epsilon");
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "alpha", 10, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 2L);
    ASSERT_STREQ(results[0].id, "a");
    ASSERT_STREQ(results[1].id, "b");
    hola_rag_free_results(results, count);
    hola_rag_index_free(idx);
}

TEST(query_limit) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    for (int i = 0; i < 5; i++) {
        char idbuf[16];
        snprintf(idbuf, sizeof(idbuf), "d%d", i);
        hola_rag_add_text(idx, idbuf, "shared term here");
    }
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "shared", 3, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 3L);
    hola_rag_free_results(results, count);
    results = NULL;
    ASSERT_EQ((int)hola_rag_query(idx, "shared", 0, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 5L);
    hola_rag_free_results(results, count);
    hola_rag_index_free(idx);
}

TEST(add_graph_node) {
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_NOT_NULL(g);
    unsigned nid = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "hola_agent_run");
    ASSERT_TRUE(nid > 0);
    hola_graph_node_t *node = hola_graph_get_node(g, nid);
    ASSERT_NOT_NULL(node);
    ASSERT_EQ((int)hola_graph_node_set_attr(node, "file", "src/agent.c"), 0);
    ASSERT_EQ((int)hola_graph_node_set_attr(node, "sig", "int hola_agent_run(void)"), 0);
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_graph_node(idx, "node1", g, nid), (int)HOLA_RAG_OK);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "node1", &e), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(e);
    ASSERT_EQ((int)e->source, (int)HOLA_RAG_SOURCE_GRAPH_NODE);
    ASSERT_EQ((int)e->graph_node_id, (int)nid);
    ASSERT_TRUE(strstr(e->text, "hola_agent_run") != NULL);
    ASSERT_EQ((int)hola_rag_add_graph_node(idx, "node1", g, nid), (int)HOLA_RAG_ERR_DUPLICATE);
    ASSERT_EQ((int)hola_rag_add_graph_node(idx, "node2", g, 99999), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_EQ((int)hola_rag_add_graph_node(idx, "node3", NULL, nid), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
    hola_graph_free(g);
}

TEST(update_text) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta");
    hola_rag_add_text(idx, "doc2", "gamma delta");
    ASSERT_EQ((int)hola_rag_update_text(idx, "doc1", "alpha epsilon zeta"), (int)HOLA_RAG_OK);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "doc1", &e), (int)HOLA_RAG_OK);
    ASSERT_STREQ(e->text, "alpha epsilon zeta");
    hola_rag_result_t *results = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "epsilon", 10, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 1L);
    ASSERT_STREQ(results[0].id, "doc1");
    hola_rag_free_results(results, count);
    results = NULL;
    ASSERT_EQ((int)hola_rag_query(idx, "beta", 10, &results, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 0L);
    ASSERT_NULL(results);
    ASSERT_EQ((int)hola_rag_update_text(idx, "missing", "x y"), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_EQ((int)hola_rag_update_text(idx, NULL, "x"), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_update_text(idx, "doc1", NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_update_text(idx, "doc1", ""), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(null_text_and_id_return_invalid) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_text(idx, "doc1", NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_add_text(idx, NULL, "alpha"), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_add_text(idx, "doc1", "alpha beta"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_update_text(idx, "doc1", NULL), (int)HOLA_RAG_ERR_INVALID);
    char **ids = NULL;
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_list_ids(idx, &ids, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 1L);
    ASSERT_TRUE(strcmp(ids[0], "doc1") == 0);
    hola_rag_free_id_list(ids, count);
    hola_rag_index_free(idx);
}

TEST(update_graph_node) {
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_NOT_NULL(g);
    unsigned nid = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "compute_sum");
    hola_graph_node_t *node = hola_graph_get_node(g, nid);
    ASSERT_EQ((int)hola_graph_node_set_attr(node, "sig", "int compute_sum(int a, int b)"), 0);
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_add_graph_node(idx, "n1", g, nid), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_update_graph_node(idx, "n1", g, nid), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_update_graph_node(idx, "missing", g, nid), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_EQ((int)hola_rag_update_graph_node(idx, "n1", g, 9999), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_EQ((int)hola_rag_update_graph_node(idx, "n1", NULL, nid), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
    hola_graph_free(g);
}

TEST(delete_basic) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta");
    hola_rag_add_text(idx, "doc2", "alpha gamma");
    hola_rag_add_text(idx, "doc3", "alpha delta");
    ASSERT_EQ((int)hola_rag_delete(idx, "doc2"), (int)HOLA_RAG_OK);
    size_t count = 0;
    hola_rag_entry_count(idx, &count);
    ASSERT_EQ((long)count, 2L);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "doc2", &e), (int)HOLA_RAG_ERR_NOT_FOUND);
    hola_rag_result_t *results = NULL;
    size_t n = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "gamma", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 0L);
    hola_rag_free_results(results, n);
    results = NULL;
    ASSERT_EQ((int)hola_rag_query(idx, "alpha", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 2L);
    ASSERT_STREQ(results[0].id, "doc1");
    ASSERT_STREQ(results[1].id, "doc3");
    hola_rag_free_results(results, n);
    ASSERT_EQ((int)hola_rag_delete(idx, "doc2"), (int)HOLA_RAG_ERR_NOT_FOUND);
    hola_rag_index_free(idx);
}

TEST(delete_all) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta");
    hola_rag_add_text(idx, "doc2", "gamma delta");
    ASSERT_EQ((int)hola_rag_delete(idx, "doc1"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_delete(idx, "doc2"), (int)HOLA_RAG_OK);
    size_t count = 7;
    ASSERT_EQ((int)hola_rag_entry_count(idx, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 0L);
    hola_rag_result_t *results = NULL;
    size_t n = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "alpha", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_NULL(results);
    ASSERT_EQ((long)n, 0L);
    ASSERT_EQ((int)hola_rag_add_text(idx, "fresh", "new content"), (int)HOLA_RAG_OK);
    hola_rag_index_free(idx);
}

TEST(delete_invalid) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    ASSERT_EQ((int)hola_rag_delete(idx, "ghost"), (int)HOLA_RAG_ERR_NOT_FOUND);
    ASSERT_EQ((int)hola_rag_delete(idx, NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_delete(NULL, "x"), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(save_load_roundtrip) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta gamma");
    hola_rag_add_text(idx, "doc2", "delta epsilon zeta");
    hola_rag_add_text(idx, "doc3", "the quick brown fox");
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    hola_rag_index_t *loaded = NULL;
    ASSERT_EQ((int)hola_rag_load(&loaded, TEST_PATH), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(loaded);
    size_t count1 = 0;
    size_t count2 = 0;
    hola_rag_entry_count(idx, &count1);
    hola_rag_entry_count(loaded, &count2);
    ASSERT_EQ((long)count2, (long)count1);
    hola_rag_result_t *r1 = NULL;
    size_t n1 = 0;
    hola_rag_result_t *r2 = NULL;
    size_t n2 = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "alpha", 10, &r1, &n1), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_query(loaded, "alpha", 10, &r2, &n2), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n1, 1L);
    ASSERT_EQ((long)n2, 1L);
    ASSERT_STREQ(r1[0].id, "doc1");
    ASSERT_STREQ(r2[0].id, "doc1");
    ASSERT_TRUE(r1[0].score == r2[0].score);
    hola_rag_free_results(r1, n1);
    hola_rag_free_results(r2, n2);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(loaded, "doc2", &e), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(e);
    ASSERT_STREQ(e->text, "delta epsilon zeta");
    ASSERT_EQ((int)e->source, (int)HOLA_RAG_SOURCE_TEXT);
    hola_rag_index_free(idx);
    hola_rag_index_free(loaded);
}

TEST(save_deterministic) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta gamma");
    hola_rag_add_text(idx, "doc2", "delta epsilon");
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    unsigned char buf1[65536];
    size_t len1 = 0;
    FILE *f = fopen(TEST_PATH, "rb");
    ASSERT_NOT_NULL(f);
    len1 = fread(buf1, 1, sizeof(buf1), f);
    fclose(f);
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    unsigned char buf2[65536];
    size_t len2 = 0;
    f = fopen(TEST_PATH, "rb");
    ASSERT_NOT_NULL(f);
    len2 = fread(buf2, 1, sizeof(buf2), f);
    fclose(f);
    ASSERT_EQ((long)len1, (long)len2);
    ASSERT_EQ(memcmp(buf1, buf2, len1), 0);
    hola_rag_index_free(idx);
}

TEST(load_missing_file) {
    hola_rag_index_t *idx = NULL;
    ASSERT_EQ((int)hola_rag_load(&idx, "/tmp/hola_rag_no_such_file_zz.bin"), (int)HOLA_RAG_ERR_IO);
    ASSERT_NULL(idx);
    ASSERT_EQ((int)hola_rag_load(NULL, TEST_PATH), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_load(&idx, NULL), (int)HOLA_RAG_ERR_INVALID);
    ASSERT_EQ((int)hola_rag_load(&idx, ""), (int)HOLA_RAG_ERR_INVALID);
}

TEST(load_bad_magic) {
    const unsigned char data[] = { 'X', 'B', 'A', 'D', 1, 0, 0, 0, 0, 0, 0, 0 };
    write_bytes(TEST_PATH, data, sizeof(data));
    hola_rag_index_t *idx = NULL;
    ASSERT_EQ((int)hola_rag_load(&idx, TEST_PATH), (int)HOLA_RAG_ERR_BAD_MAGIC);
    ASSERT_NULL(idx);
}

TEST(load_bad_version) {
    const unsigned char data[] = { 'H', 'R', 'A', 'G', 0xE7, 0x03, 0x00, 0x00, 0, 0, 0, 0 };
    write_bytes(TEST_PATH, data, sizeof(data));
    hola_rag_index_t *idx = NULL;
    ASSERT_EQ((int)hola_rag_load(&idx, TEST_PATH), (int)HOLA_RAG_ERR_BAD_VERSION);
    ASSERT_NULL(idx);
}

TEST(load_truncated) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta gamma");
    hola_rag_add_text(idx, "doc2", "delta epsilon");
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    hola_rag_index_free(idx);
    truncate_file(TEST_PATH, 20);
    idx = NULL;
    ASSERT_EQ((int)hola_rag_load(&idx, TEST_PATH), (int)HOLA_RAG_ERR_TRUNCATED);
    ASSERT_NULL(idx);
    for (size_t cut = 12;; cut -= 4) {
        truncate_file(TEST_PATH, cut);
        ASSERT_EQ((int)hola_rag_load(&idx, TEST_PATH), (int)HOLA_RAG_ERR_TRUNCATED);
        ASSERT_NULL(idx);
        if (cut == 4) break;
    }
}

TEST(load_corrupt) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta");
    hola_rag_add_text(idx, "doc2", "gamma delta");
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    hola_rag_index_free(idx);
    long size = 0;
    FILE *f = fopen(TEST_PATH, "rb");
    ASSERT_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fclose(f);
    ASSERT_TRUE(size > 12);
    unsigned char *buf = malloc((size_t)size);
    ASSERT_NOT_NULL(buf);
    f = fopen(TEST_PATH, "rb");
    ASSERT_EQ((long)fread(buf, 1, (size_t)size, f), size);
    fclose(f);
    unsigned char saved = buf[size - 1];
    buf[size - 1] = (unsigned char)(saved ^ 0xffu);
    write_bytes(TEST_PATH, buf, (size_t)size);
    idx = NULL;
    ASSERT_TRUE(hola_rag_load(&idx, TEST_PATH) != HOLA_RAG_OK);
    ASSERT_NULL(idx);
    free(buf);
}

TEST(destroy_loaded_index) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    hola_rag_add_text(idx, "doc1", "alpha beta gamma");
    hola_rag_add_text(idx, "doc2", "delta epsilon");
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    hola_rag_index_free(idx);
    hola_rag_index_t *loaded = NULL;
    ASSERT_EQ((int)hola_rag_load(&loaded, TEST_PATH), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(loaded);
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_entry_count(loaded, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 2L);
    hola_rag_result_t *results = NULL;
    size_t n = 0;
    ASSERT_EQ((int)hola_rag_query(loaded, "epsilon", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 1L);
    ASSERT_STREQ(results[0].id, "doc2");
    hola_rag_free_results(results, n);
    hola_rag_index_free(loaded);
}

TEST(stats) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    size_t entries = 0;
    size_t terms = 0;
    size_t postings = 0;
    ASSERT_EQ((int)hola_rag_stats(idx, &entries, &terms, &postings), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)entries, 0L);
    ASSERT_EQ((long)terms, 0L);
    ASSERT_EQ((long)postings, 0L);
    hola_rag_add_text(idx, "doc1", "alpha beta alpha");
    hola_rag_add_text(idx, "doc2", "beta gamma");
    ASSERT_EQ((int)hola_rag_stats(idx, &entries, &terms, &postings), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)entries, 2L);
    ASSERT_EQ((long)terms, 3L);
    ASSERT_EQ((long)postings, 4L);
    ASSERT_EQ((int)hola_rag_stats(idx, NULL, &terms, &postings), (int)HOLA_RAG_ERR_INVALID);
    hola_rag_index_free(idx);
}

TEST(status_str) {
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_OK), "ok");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_INVALID), "invalid argument");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_NOT_FOUND), "not found");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_DUPLICATE), "duplicate id");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_BAD_MAGIC), "bad magic");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_BAD_VERSION), "bad version");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_TRUNCATED), "truncated");
    ASSERT_STREQ(hola_rag_status_str(HOLA_RAG_ERR_CORRUPT), "corrupt");
    ASSERT_STREQ(hola_rag_status_str((hola_rag_status_t)999), "unknown status");
}

TEST(full_crud_sequence) {
    hola_rag_index_t *idx = hola_rag_index_new();
    ASSERT_NOT_NULL(idx);
    size_t count = 0;
    ASSERT_EQ((int)hola_rag_entry_count(idx, &count), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)count, 0L);
    ASSERT_EQ((int)hola_rag_add_text(idx, "one", "alpha beta"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "two", "gamma delta"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_add_text(idx, "three", "gamma epsilon"), (int)HOLA_RAG_OK);
    hola_rag_entry_count(idx, &count);
    ASSERT_EQ((long)count, 3L);
    hola_rag_entry_t *e = NULL;
    ASSERT_EQ((int)hola_rag_get(idx, "two", &e), (int)HOLA_RAG_OK);
    ASSERT_STREQ(e->text, "gamma delta");
    ASSERT_EQ((int)hola_rag_update_text(idx, "two", "gamma delta zeta"), (int)HOLA_RAG_OK);
    ASSERT_EQ((int)hola_rag_get(idx, "two", &e), (int)HOLA_RAG_OK);
    ASSERT_STREQ(e->text, "gamma delta zeta");
    hola_rag_result_t *results = NULL;
    size_t n = 0;
    ASSERT_EQ((int)hola_rag_query(idx, "zeta", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 1L);
    ASSERT_STREQ(results[0].id, "two");
    hola_rag_free_results(results, n);
    results = NULL;
    ASSERT_EQ((int)hola_rag_query(idx, "gamma", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 2L);
    hola_rag_free_results(results, n);
    results = NULL;
    ASSERT_EQ((int)hola_rag_delete(idx, "one"), (int)HOLA_RAG_OK);
    hola_rag_entry_count(idx, &count);
    ASSERT_EQ((long)count, 2L);
    ASSERT_EQ((int)hola_rag_get(idx, "one", &e), (int)HOLA_RAG_ERR_NOT_FOUND);
    results = NULL;
    ASSERT_EQ((int)hola_rag_query(idx, "alpha", 10, &results, &n), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n, 0L);
    hola_rag_free_results(results, n);
    ASSERT_EQ((int)hola_rag_save(idx, TEST_PATH), (int)HOLA_RAG_OK);
    hola_rag_index_t *loaded = NULL;
    ASSERT_EQ((int)hola_rag_load(&loaded, TEST_PATH), (int)HOLA_RAG_OK);
    ASSERT_NOT_NULL(loaded);
    size_t count2 = 0;
    hola_rag_entry_count(loaded, &count2);
    ASSERT_EQ((long)count2, 2L);
    hola_rag_result_t *r2 = NULL;
    size_t n2 = 0;
    ASSERT_EQ((int)hola_rag_query(loaded, "epsilon", 10, &r2, &n2), (int)HOLA_RAG_OK);
    ASSERT_EQ((long)n2, 1L);
    ASSERT_STREQ(r2[0].id, "three");
    hola_rag_free_results(r2, n2);
    hola_rag_index_free(loaded);
    hola_rag_index_free(idx);
}

int main(void) {
    RUN_TEST(new_free);
    RUN_TEST(add_text_basic);
    RUN_TEST(add_text_duplicate);
    RUN_TEST(add_text_invalid_args);
    RUN_TEST(get_missing);
    RUN_TEST(list_ids_basic);
    RUN_TEST(list_ids_invalid);
    RUN_TEST(list_ids_empty);
    RUN_TEST(query_empty_index);
    RUN_TEST(query_no_match);
    RUN_TEST(query_invalid_args);
    RUN_TEST(query_ranking);
    RUN_TEST(query_limit);
    RUN_TEST(add_graph_node);
    RUN_TEST(update_text);
    RUN_TEST(null_text_and_id_return_invalid);
    RUN_TEST(update_graph_node);
    RUN_TEST(delete_basic);
    RUN_TEST(delete_all);
    RUN_TEST(delete_invalid);
    RUN_TEST(save_load_roundtrip);
    RUN_TEST(save_deterministic);
    RUN_TEST(load_missing_file);
    RUN_TEST(load_bad_magic);
    RUN_TEST(load_bad_version);
    RUN_TEST(load_truncated);
    RUN_TEST(load_corrupt);
    RUN_TEST(destroy_loaded_index);
    RUN_TEST(stats);
    RUN_TEST(status_str);
    RUN_TEST(full_crud_sequence);
    return REPORT();
}
