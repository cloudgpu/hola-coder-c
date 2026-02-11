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

#include "../src/tool_card.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); g_failed = 1; return; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want)) != 0) { \
    fprintf(stderr, "FAIL %s:%d\n--- got ---\n%s\n--- want ---\n%s\n", __FILE__, __LINE__, (got), (want)); g_failed = 1; return; } } while (0)

static hola_card_options_t opts(int width, hola_depth_t depth) {
    hola_card_options_t o = { { depth, false, width }, width };
    return o;
}

static char *strip(const char *s) {
    char *o = calloc(1, strlen(s) + 1); size_t k = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '\033' && s[i + 1] == '[') { i += 2; while (s[i] && !(s[i] >= 0x40 && s[i] <= 0x7e)) i++; continue; }
        o[k++] = s[i];
    }
    return o;
}

static int cols(const char *s) {
    int c = 0;
    for (; *s; s++) if (((unsigned char)*s & 0xC0) != 0x80) c++;
    return c;
}

static void test_open_width(void) {
    static const int widths[] = { 20, 33, 40, 60, 80, 120 };
    for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
        int w = widths[i];
        hola_card_options_t p = opts(w, HOLA_DEPTH_NONE), c = opts(w, HOLA_DEPTH_TRUE);
        char *a = hola_card_open(&p, "run", "make test");
        char *b = hola_card_open(&c, "run", "make test");
        CHECK(cols(a) == w);
        char *sb = strip(b);
        CHECK(cols(sb) == w);
        CHECK_STR(sb, a);
        free(a); free(b); free(sb);
        a = hola_card_open(&p, "read", NULL);
        CHECK(cols(a) == w);
        free(a);
    }

    hola_card_options_t tiny = opts(5, HOLA_DEPTH_NONE);
    char *t = hola_card_open(&tiny, "run", "x");
    CHECK(cols(t) == 20);
    free(t);
}

static void test_open_text(void) {
    hola_card_options_t p = opts(40, HOLA_DEPTH_NONE);
    char *a = hola_card_open(&p, "run", "make test");

    CHECK(strstr(a, "\xe2\x94\x8c\xe2\x94\x80 run \xc2\xb7 make test \xe2\x94\x80") == a);
    CHECK(cols(a) == 40);
    CHECK(strstr(a, " \xe2\x94\x80\xe2\x94\x80\xe2\x94\x80") != NULL);
    free(a);
}

static void test_open_truncation(void) {
    char *long_title = malloc(300);
    memset(long_title, 'p', 299);
    long_title[299] = '\0';
    hola_card_options_t p = opts(50, HOLA_DEPTH_NONE);
    char *a = hola_card_open(&p, "read", long_title);
    CHECK(cols(a) == 50);
    CHECK(strstr(a, "\xe2\x80\xa6 \xe2\x94\x80") != NULL);
    CHECK(strstr(a, " read \xc2\xb7 ppp") != NULL);
    free(a);

    a = hola_card_open(&p, "read", "short");
    CHECK(strstr(a, "\xe2\x80\xa6") == NULL);
    free(a);

    hola_card_options_t narrow = opts(20, HOLA_DEPTH_NONE);
    a = hola_card_open(&narrow, "run", "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9");
    CHECK(cols(a) == 20);
    free(a);
    free(long_title);
}

static void test_open_control_chars(void) {
    hola_card_options_t p = opts(60, HOLA_DEPTH_NONE);
    char *a = hola_card_open(&p, "run", "a\nb\x1b[31mc\td");
    CHECK(strchr(a, '\n') == NULL);
    CHECK(strchr(a, '\t') == NULL);
    CHECK(strchr(a, '\033') == NULL);
    CHECK(strstr(a, "a b [31mc d") != NULL);
    CHECK(cols(a) == 60);
    free(a);
}

static void test_plain_has_no_escapes(void) {
    hola_card_options_t p = opts(60, HOLA_DEPTH_NONE);
    char buf[64];
    char *s;
    s = hola_card_open(&p, "edit", "src/a.c");       CHECK(strchr(s, '\033') == NULL); free(s);
    s = hola_card_close(&p, true, "1.0s", "ok");     CHECK(strchr(s, '\033') == NULL); free(s);
    s = hola_card_close(&p, false, "1.0s", "boom");  CHECK(strchr(s, '\033') == NULL); free(s);
    CHECK(strchr(hola_card_bar(&p, buf, sizeof(buf)), '\033') == NULL);
    CHECK_STR(hola_card_bar(&p, buf, sizeof(buf)), "\xe2\x94\x82 ");
}

static void test_colour_mode(void) {
    hola_card_options_t c = opts(60, HOLA_DEPTH_TRUE);
    char *s = hola_card_open(&c, "run", "make");
    CHECK(strstr(s, "\033[") != NULL);
    free(s);
    char buf[64];
    CHECK(strstr(hola_card_bar(&c, buf, sizeof(buf)), "\033[") != NULL);
    s = hola_card_close(&c, false, "2.0s", "exit 1");
    CHECK(strstr(s, "\033[") != NULL);
    char *plain = strip(s);
    CHECK_STR(plain, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x97 2.0s \xc2\xb7 exit 1");
    free(plain); free(s);
}

static void test_close(void) {
    hola_card_options_t p = opts(60, HOLA_DEPTH_NONE);
    char *s;
    s = hola_card_close(&p, true, "6.1s", NULL);
    CHECK_STR(s, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x93 6.1s"); free(s);
    s = hola_card_close(&p, true, "6.1s", "212 passed");
    CHECK_STR(s, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x93 6.1s \xc2\xb7 212 passed"); free(s);
    s = hola_card_close(&p, false, NULL, "exit 2");
    CHECK_STR(s, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x97 \xc2\xb7 exit 2"); free(s);
    s = hola_card_close(&p, false, NULL, NULL);
    CHECK_STR(s, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x97"); free(s);
    s = hola_card_close(&p, true, "", "");
    CHECK_STR(s, "\xe2\x94\x94\xe2\x94\x80 \xe2\x9c\x93"); free(s);

    hola_card_options_t n = opts(20, HOLA_DEPTH_NONE);
    s = hola_card_close(&n, true, "1s", "a very long detail that will not fit");
    CHECK(cols(s) <= 20);
    CHECK(strstr(s, "\xe2\x80\xa6") != NULL);
    free(s);
}

static void test_args_line(void) {
    hola_card_options_t p = opts(80, HOLA_DEPTH_NONE);
    cJSON *a = cJSON_Parse("{\"path\":\"src/a.c\",\"n\":3,\"ok\":true,\"opts\":{\"x\":1},\"list\":[1,2]}");
    char *s = hola_card_args_line(&p, a, 200);
    CHECK_STR(s, "path src/a.c  n 3  ok true  opts {\"x\":1}  list [1,2]");
    free(s);

    s = hola_card_args_line(&p, a, 20);
    CHECK(cols(s) == 20);
    CHECK(strstr(s, "\xe2\x80\xa6") != NULL);
    free(s);
    cJSON_Delete(a);

    char json[256];
    char zeros[41];
    memset(zeros, '0', 40); zeros[40] = '\0';
    snprintf(json, sizeof(json), "{\"text\":\"%s\"}", zeros);
    a = cJSON_Parse(json);
    s = hola_card_args_line(&p, a, 0);
    char want[128];
    snprintf(want, sizeof(want), "text %.27s\xe2\x80\xa6", zeros);
    CHECK_STR(s, want);
    free(s);
    cJSON_Delete(a);

    a = cJSON_Parse("{}");
    s = hola_card_args_line(&p, a, 80);
    CHECK_STR(s, "");
    free(s);
    cJSON_Delete(a);
    s = hola_card_args_line(&p, NULL, 80);
    CHECK_STR(s, "");
    free(s);

    hola_card_options_t c = opts(80, HOLA_DEPTH_TRUE);
    a = cJSON_Parse("{\"path\":\"src/a.c\",\"n\":3}");
    s = hola_card_args_line(&c, a, 200);
    CHECK(strstr(s, "\033[") != NULL);
    char *plain = strip(s);
    CHECK_STR(plain, "path src/a.c  n 3");
    free(plain); free(s);
    cJSON_Delete(a);
}

static void test_result_preview(void) {
    char *s;
    s = hola_card_result_preview("{\"a\":1,\"b\":\"x y\",\"c\":{\"d\":2}}", 10, 80);
    CHECK_STR(s, "a 1\nb x y\nc {\"d\":2}");
    free(s);

    s = hola_card_result_preview("{\"a\":1,\"b\":2,\"c\":3,\"d\":4,\"e\":5}", 2, 80);
    CHECK_STR(s, "a 1\nb 2\n\xe2\x80\xa6 3 more lines");
    free(s);

    s = hola_card_result_preview("one\n\n  \ntwo\nthree\nfour", 2, 80);
    CHECK_STR(s, "one\ntwo\n\xe2\x80\xa6 2 more lines");
    free(s);

    s = hola_card_result_preview("abcdefghij", 5, 6);
    CHECK_STR(s, "abcde\xe2\x80\xa6");
    free(s);

    s = hola_card_result_preview("{not json\nline2", 5, 80);
    CHECK_STR(s, "{not json\nline2");
    free(s);

    s = hola_card_result_preview("", 5, 80);
    CHECK_STR(s, "");
    free(s);
    s = hola_card_result_preview(NULL, 5, 80);
    CHECK_STR(s, "");
    free(s);
    s = hola_card_result_preview("line one\nline two", 5, 80);
    CHECK(strchr(s, '\033') == NULL);
    free(s);
}

static void test_kind(void) {
    struct { const char *name; bool shell, edit, explore; const char *want; } cases[] = {
        { "run_command", true,  false, false, "run" },
        { "write_file",  false, true,  false, "edit" },
        { "read_file",   false, false, true,  "read" },
        { "list_dir",    false, false, true,  "list" },
        { "dir_tree",    false, false, true,  "list" },
        { "search_code", false, false, true,  "search" },
        { "grep_repo",   false, false, true,  "search" },
        { "find_files",  false, false, true,  "search" },
        { "stat_thing",  false, false, true,  "read" },
        { "tool_search", false, false, false, "search" },
        { "git_status",  false, false, false, "git" },
        { "mcp_github_list_issues", false, false, false, "call" },
        { "frobnicate",  false, false, false, "tool" },
        { NULL,          false, false, false, "tool" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const char *got = hola_card_kind(cases[i].name, cases[i].shell, cases[i].edit, cases[i].explore);
        if (strcmp(got, cases[i].want) != 0) {
            fprintf(stderr, "FAIL kind(%s): got %s want %s\n", cases[i].name ? cases[i].name : "NULL", got, cases[i].want);
            g_failed = 1;
            return;
        }
    }
}

static void test_title(void) {
    struct { const char *name; const char *json; const char *want; } cases[] = {
        { "run_command", "{\"command\":\"make test\\necho hi\"}", "make test" },
        { "edit_file",   "{\"path\":\"/home/u/proj/src/a/b/file.c\"}", "\xe2\x80\xa6/a/b/file.c" },
        { "read_file",   "{\"path\":\"src/x.c\"}", "src/x.c" },
        { "list_dir",    "{}", "." },
        { "list_dir",    "{\"path\":\"src\"}", "src" },
        { "search_code", "{\"pattern\":\"TODO\"}", "TODO" },
        { "tool_search", "{\"query\":\"web search\"}", "web search" },
        { "mcp_github_list_issues", "{}", "github_list_issues" },
        { "frobnicate",  "{}", "frobnicate" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        cJSON *args = cJSON_Parse(cases[i].json);
        char *got = hola_card_title(cases[i].name, args);
        if (strcmp(got, cases[i].want) != 0) {
            fprintf(stderr, "FAIL title(%s): got [%s] want [%s]\n", cases[i].name, got, cases[i].want);
            g_failed = 1;
        }
        free(got);
        cJSON_Delete(args);
    }

    char json[256];
    char cmd[200];
    memset(cmd, 'x', 150); cmd[150] = '\0';
    snprintf(json, sizeof(json), "{\"command\":\"%s\"}", cmd);
    cJSON *args = cJSON_Parse(json);
    char *t = hola_card_title("run_command", args);
    CHECK(cols(t) == 60);
    CHECK(strstr(t, "\xe2\x80\xa6") != NULL);
    free(t);
    cJSON_Delete(args);

    args = cJSON_Parse("{\"path\":\"/a/very/long/path/to/some/deeply/nested/module/file.c\"}");
    t = hola_card_title("edit_file", args);
    CHECK_STR(t, "\xe2\x80\xa6/nested/module/file.c");
    free(t);
    cJSON_Delete(args);

    args = cJSON_Parse("{\"command\":\"\"}");
    t = hola_card_title("run_command", args);
    CHECK_STR(t, "run_command");
    free(t);
    cJSON_Delete(args);
}

static void test_preview_unwraps_mcp_and_summarises_search(void) {

    char *p = hola_card_result_preview("{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"symbol\\\":\\\"BTCUSDT\\\",\\\"price\\\":\\\"67123.45\\\"}\"}]}", 4, 70);
    CHECK(strstr(p, "symbol BTCUSDT") != NULL);
    CHECK(strstr(p, "price 67123.45") != NULL);
    CHECK(strstr(p, "content") == NULL);
    free(p);

    p = hola_card_result_preview("{\"content\":[{\"type\":\"text\",\"text\":\"all-good\"}]}", 4, 70);
    CHECK_STR(p, "all-good");
    free(p);

    p = hola_card_result_preview("{\"mcp_servers\":[],\"loaded_tools\":[{\"name\":\"mcp_bn_ticker_price\"},{\"name\":\"mcp_bn_klines\"}],\"loaded_count\":2}", 4, 70);
    CHECK_STR(p, "loaded 2: bn_ticker_price, bn_klines");
    free(p);
    p = hola_card_result_preview("{\"loaded_tools\":[],\"loaded_count\":0}", 4, 70);
    CHECK_STR(p, "no matching tools");
    free(p);
}

int main(void) {
    test_preview_unwraps_mcp_and_summarises_search();
    test_open_width();
    test_open_text();
    test_open_truncation();
    test_open_control_chars();
    test_plain_has_no_escapes();
    test_colour_mode();
    test_close();
    test_args_line();
    test_result_preview();
    test_kind();
    test_title();
    if (!g_failed) puts("tool_card: all tests passed");
    return g_failed;
}
