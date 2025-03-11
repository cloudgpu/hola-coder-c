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

#include "hola/hpl_compress.h"
#include "hola/hpl_scanner.h"
#include "hola/hpl_dict.h"
#include "hola/knowledge_graph.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void test_compress_opts_default(void) {
    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    ASSERT_TRUE(opts.strip_comments);
    ASSERT_TRUE(opts.elide_signatures);
    ASSERT_TRUE(opts.elide_imports);
    ASSERT_TRUE(opts.normalize_whitespace);
    ASSERT_TRUE(opts.apply_dictionary);
    ASSERT_TRUE(opts.max_tokens == 0);
    ASSERT_TRUE(opts.context_window == 0);
    ASSERT_TRUE(!opts.minimal_mode);
}

static void test_compress_files_basic(void) {
    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("src/main.c");
    files[0].content = strdup("int main() { return 0; }\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;

    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "\xC2\xA7""files: count=1") != NULL);
    ASSERT_TRUE(strstr(out, "## src/main.c") != NULL);
    ASSERT_TRUE(strstr(out, "int main() { return 0; }") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
}

static void test_compress_files_with_graph_elision(void) {
    hola_knowledge_graph_t *g = hola_graph_new();
    ASSERT_TRUE(g != NULL);
    unsigned fid = hola_graph_add_node(g, HOLA_GRAPH_NODE_FILE, "src/util.c");
    unsigned fnid = hola_graph_add_node(g, HOLA_GRAPH_NODE_FUNC, "helper_func");
    hola_graph_node_t *fn = hola_graph_get_node(g, fnid);
    ASSERT_TRUE(fn != NULL);
    fn->file = strdup("src/util.c");
    fn->sig = strdup("int helper_func(int x)");
    hola_graph_add_edge(g, fid, HOLA_GRAPH_PRED_DEFINES, fnid);

    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("src/util.c");
    files[0].content = strdup("int helper_func(int x)\n{\n    return x + 1;\n}\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;

    char *out = hpl_compress_files(files, 1, g, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "see \xC2\xA7graph") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
    hola_graph_free(g);
}

static void test_compress_files_with_dict(void) {
    hpl_dict_t dict;
    hpl_dict_init(&dict);
    const char *texts[1] = { "the compression engine compresses content" };
    ASSERT_TRUE(hpl_dict_build(&dict, texts, 1) == 0);

    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("notes.md");
    files[0].content = strdup("the compression engine compresses content");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;

    char *out = hpl_compress_files(files, 1, NULL, &dict, &opts, NULL);
    ASSERT_TRUE(out != NULL && strlen(out) > 0);
    free(out);
    hpl_file_ref_free(&files[0]);
    hpl_dict_free(&dict);
}

static void test_compress_files_strip_comments(void) {
    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("src/a.c");
    files[0].content = strdup("/* block comment */\nint x = 1; // trailing\nint y = 2;\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;

    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "block comment") == NULL);
    ASSERT_TRUE(strstr(out, "trailing") == NULL);
    ASSERT_TRUE(strstr(out, "int y = 2;") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
}

static void test_compress_files_truncation(void) {
    char big[4096];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    for (size_t i = 0; i < sizeof(big) - 1; i += 64) big[i] = '\n';

    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("big.txt");
    files[0].content = strdup(big);

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;
    opts.max_tokens = 50;

    hpl_compress_result_t result;
    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, &result);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(result.truncations_applied > 0);
    ASSERT_TRUE(result.tokens_after < result.tokens_before);
    ASSERT_TRUE(strstr(out, "[...truncated...]") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
}

static void test_compress_context_basic(void) {
    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.normalize_whitespace = false;

    char *out = hpl_compress_context("Some context line\nAnother line\n",
                                      NULL, 0, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "\xC2\xA7""context") != NULL);
    ASSERT_TRUE(strstr(out, "Some context line") != NULL);
    free(out);
}

static void test_compress_context_dedup(void) {
    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("src/main.c");
    files[0].content = strdup("int main(){}\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.normalize_whitespace = false;

    char *out = hpl_compress_context("AGENTS.md mentions src/main.c here\n",
                                      files, 1, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "-> see files section") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
}

static void test_compress_section_basic(void) {
    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.normalize_whitespace = false;

    char *out = hpl_compress_section("plain text section", NULL, &opts);
    ASSERT_STR_EQ(out, "plain text section");
    free(out);
}

static void test_compress_section_no_dict(void) {
    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);

    char *out = hpl_compress_section("plain text", NULL, &opts);
    ASSERT_TRUE(out != NULL);
    ASSERT_STR_EQ(out, "plain text");
    free(out);

    char *nul = hpl_compress_section(NULL, NULL, &opts);
    ASSERT_TRUE(nul == NULL);
}

static void test_dedup_files_merge_overlapping(void) {
    hpl_file_ref_t files[2];
    hpl_file_ref_init(&files[0]);
    hpl_file_ref_init(&files[1]);
    files[0].path = strdup("a.c");
    files[0].start_line = 1;
    files[0].end_line = 20;
    files[1].path = strdup("a.c");
    files[1].start_line = 15;
    files[1].end_line = 30;

    size_t n = 2;
    int merges = hpl_dedup_files(files, &n, NULL);
    ASSERT_TRUE(merges == 1);
    ASSERT_TRUE(n == 1);
    ASSERT_TRUE(files[0].start_line == 1);
    ASSERT_TRUE(files[0].end_line == 30);
    for (size_t i = 0; i < n; i++) hpl_file_ref_free(&files[i]);
}

static void test_dedup_files_no_overlap(void) {
    hpl_file_ref_t files[2];
    hpl_file_ref_init(&files[0]);
    hpl_file_ref_init(&files[1]);
    files[0].path = strdup("a.c");
    files[0].start_line = 1;
    files[0].end_line = 10;
    files[1].path = strdup("a.c");
    files[1].start_line = 20;
    files[1].end_line = 30;

    size_t n = 2;
    int merges = hpl_dedup_files(files, &n, NULL);
    ASSERT_TRUE(merges == 0);
    ASSERT_TRUE(n == 2);
    for (size_t i = 0; i < n; i++) hpl_file_ref_free(&files[i]);
}

static void test_dedup_files_different_paths(void) {
    hpl_file_ref_t files[2];
    hpl_file_ref_init(&files[0]);
    hpl_file_ref_init(&files[1]);
    files[0].path = strdup("a.c");
    files[0].start_line = 1;
    files[0].end_line = 10;
    files[1].path = strdup("b.c");
    files[1].start_line = 1;
    files[1].end_line = 10;

    size_t n = 2;
    int merges = hpl_dedup_files(files, &n, NULL);
    ASSERT_TRUE(merges == 0);
    ASSERT_TRUE(n == 2);
    for (size_t i = 0; i < n; i++) hpl_file_ref_free(&files[i]);
}

static void test_compress_files_minimal_mode(void) {
    hpl_file_ref_t files[2];
    hpl_file_ref_init(&files[0]);
    hpl_file_ref_init(&files[1]);
    files[0].path = strdup("first.c");
    files[0].content = strdup("int first;\n");
    files[1].path = strdup("second.c");
    files[1].content = strdup("int second;\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;
    opts.minimal_mode = true;

    hpl_compress_result_t result;
    char *out = hpl_compress_files(files, 2, NULL, NULL, &opts, &result);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(result.minimal_mode_triggered);
    ASSERT_TRUE(strstr(out, "int first;") != NULL);
    ASSERT_TRUE(strstr(out, "int second;") == NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
    hpl_file_ref_free(&files[1]);
}

static void test_compress_result_tracking(void) {
    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("src/x.c");
    files[0].content = strdup("/* strip me */\nint x = 1;\nint y = 2;\nint z = 3;\n");

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;

    hpl_compress_result_t result;
    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, &result);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(result.tokens_before > 0);
    ASSERT_TRUE(result.tokens_after > 0);
    ASSERT_TRUE(result.tokens_after <= result.tokens_before);
    free(out);
    hpl_file_ref_free(&files[0]);
}

static void test_compress_files_empty(void) {
    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    char *out = hpl_compress_files(NULL, 0, NULL, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "count=0") != NULL);
    free(out);

    char *nul = hpl_compress_files(NULL, 0, NULL, NULL, NULL, NULL);
    ASSERT_TRUE(nul == NULL);
}

static void test_compress_files_null_content_reads_disk(void) {
    FILE *f = fopen("/tmp/hpl_compress_test_file.c", "w");
    ASSERT_TRUE(f != NULL);
    if (f) {
        fputs("int disk_content;\n", f);
        fclose(f);
    }

    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("/tmp/hpl_compress_test_file.c");
    files[0].content = NULL;

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);
    opts.strip_comments = false;
    opts.normalize_whitespace = false;
    opts.apply_dictionary = false;

    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "disk_content") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
    remove("/tmp/hpl_compress_test_file.c");
}

static void test_compress_files_unreadable(void) {
    hpl_file_ref_t files[1];
    hpl_file_ref_init(&files[0]);
    files[0].path = strdup("/nonexistent/hpl/no/such/file.c");
    files[0].content = NULL;

    hpl_compress_opts_t opts;
    hpl_compress_opts_default(&opts);

    char *out = hpl_compress_files(files, 1, NULL, NULL, &opts, NULL);
    ASSERT_TRUE(out != NULL);
    ASSERT_TRUE(strstr(out, "[error: unable to read]") != NULL);
    free(out);
    hpl_file_ref_free(&files[0]);
}

int main(void) {
    fprintf(stderr, "RUN test_hpl_compress\n");
    test_compress_opts_default();
    test_compress_files_basic();
    test_compress_files_with_graph_elision();
    test_compress_files_with_dict();
    test_compress_files_strip_comments();
    test_compress_files_truncation();
    test_compress_context_basic();
    test_compress_context_dedup();
    test_compress_section_basic();
    test_compress_section_no_dict();
    test_dedup_files_merge_overlapping();
    test_dedup_files_no_overlap();
    test_dedup_files_different_paths();
    test_compress_files_minimal_mode();
    test_compress_result_tracking();
    test_compress_files_empty();
    test_compress_files_null_content_reads_disk();
    test_compress_files_unreadable();
    fprintf(stderr, "  %d checks, %d failures\n", test_count, fail_count);
    if (fail_count > 0) return 1;
    fprintf(stderr, "All HPL compress tests passed.\n");
    return 0;
}
