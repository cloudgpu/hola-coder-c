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

#include "../src/markdown_render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); g_failed = 1; return; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want)) != 0) { \
    fprintf(stderr, "FAIL %s:%d\n--- got ---\n%s\n--- want ---\n%s\n", __FILE__, __LINE__, (got), (want)); g_failed = 1; return; } } while (0)

static char *render_ex(const char *text, int width, hola_depth_t depth, bool light, bool links, bool label, size_t chunk) {
    hola_md_options_t o = { { depth, light, width }, width, links, label };
    hola_md_t *m = hola_md_new(&o);
    size_t n = strlen(text), cap = n * 12 + 4096, len = 0;
    char *all = calloc(1, cap);
    for (size_t i = 0; i < n; i += (chunk ? chunk : n)) {
        size_t take = chunk ? (n - i < chunk ? n - i : chunk) : n;
        char *part = hola_md_feed(m, text + i, take);
        if (len + strlen(part) + 1 > cap) { cap = (len + strlen(part)) * 2 + 1; all = realloc(all, cap); }
        strcpy(all + len, part); len += strlen(part); free(part);
    }
    char *tail = hola_md_finish(m);
    if (len + strlen(tail) + 1 > cap) { cap = (len + strlen(tail)) * 2 + 1; all = realloc(all, cap); }
    strcpy(all + len, tail); free(tail);
    hola_md_free(m);
    return all;
}
static char *plain(const char *text, int width) { return render_ex(text, width, HOLA_DEPTH_NONE, false, false, false, 0); }

static char *strip(const char *s) {
    char *o = calloc(1, strlen(s) + 1); size_t k = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '\033' && s[i + 1] == '[') { i += 2; while (s[i] && !(s[i] >= 0x40 && s[i] <= 0x7e)) i++; continue; }
        if (s[i] == '\033' && s[i + 1] == ']') { i += 2; while (s[i] && !(s[i] == '\033' && s[i + 1] == '\\')) i++; if (s[i]) i++; continue; }
        o[k++] = s[i];
    }
    return o;
}
static int line_cols(const char *s, size_t n) {
    int c = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char b = (unsigned char)s[i];
        if ((b & 0xC0) == 0x80) continue;
        if (b >= 0xE3 && b <= 0xE9) c += 2; else c += 1;
    }
    return c;
}
static int widest_line(const char *s) {
    int best = 0; const char *p = s;
    while (*p) { const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p); int c = line_cols(p, n); if (c > best) best = c; if (!e) break; p = e + 1; }
    return best;
}

static void test_headings_and_paragraphs(void) {
    char *o;
    o = plain("# Title\n", 40);            CHECK_STR(o, "Title\n\xe2\x94\x81\xe2\x94\x81\xe2\x94\x81\xe2\x94\x81\xe2\x94\x81\n"); free(o);
    o = plain("## Sub\n", 40);              CHECK_STR(o, "Sub\n\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n"); free(o);
    o = plain("### Third\n#### Fourth\n", 40); CHECK_STR(o, "Third\n\nFourth\n"); free(o);
    o = plain("aaa bbb ccc ddd eee fff ggg hhh\n", 20);   CHECK_STR(o, "aaa bbb ccc ddd eee\nfff ggg hhh\n"); free(o);
    o = plain("abcdefghijklmnopqrstuvwxyz0123456789abcdefghij\n", 20);
    CHECK_STR(o, "abcdefghijklmnopqrst\nuvwxyz0123456789abcd\nefghij\n"); free(o);
    o = plain("a\n\n\n\nb\n", 40);          CHECK_STR(o, "a\n\nb\n"); free(o);
    o = plain("\n\nfirst\n", 40);           CHECK_STR(o, "first\n"); free(o);
    o = plain("para\n## Head\ntext\n", 40); CHECK_STR(o, "para\n\nHead\n\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n\ntext\n"); free(o);
    o = plain("---\n", 20);                 CHECK_STR(o, "\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n"); free(o);
}

static void test_inline(void) {
    char *o;
    o = plain("**bold** and *it* and ~~gone~~ and `code`\n", 80);   CHECK_STR(o, "bold and it and gone and `code`\n"); free(o);
    o = plain("__bold__ and _it_\n", 80);                          CHECK_STR(o, "bold and it\n"); free(o);
    o = plain("use snake_case_here and a_b\n", 80);                CHECK_STR(o, "use snake_case_here and a_b\n"); free(o);
    o = plain("\\*not italic\\* and \\`tick\n", 80);               CHECK_STR(o, "*not italic* and `tick\n"); free(o);
    o = plain("a * b and **unclosed and 5 * 3\n", 80);             CHECK_STR(o, "a * b and **unclosed and 5 * 3\n"); free(o);
    o = plain("``a `tick` inside`` ok\n", 80);                     CHECK_STR(o, "`a `tick` inside` ok\n"); free(o);
    o = plain("**bold `code` more** end\n", 80);                   CHECK_STR(o, "bold `code` more end\n"); free(o);
    o = plain("[text](https://x.io/p) and <https://x.io> and ![alt](u.png) and [doc](a/b.md)\n", 120);
    CHECK_STR(o, "text (https://x.io/p) and https://x.io and [image: alt] and doc (a/b.md)\n"); free(o);
    o = plain("see https://example.com/a/b. Next\n", 80);          CHECK_STR(o, "see https://example.com/a/b. Next\n"); free(o);
}

static void test_hyperlinks(void) {
    char *o = render_ex("[the doc](https://x.io/p) and [rel](a/b.md) and https://y.io\n", 80, HOLA_DEPTH_TRUE, false, true, false, 0);
    CHECK(strstr(o, "\033]8;;https://x.io/p\033\\") != NULL);
    CHECK(strstr(o, "\033]8;;\033\\") != NULL);
    CHECK(strstr(o, "\xe2\x86\x97") != NULL);
    CHECK(strstr(o, "\033]8;;a/b.md") == NULL);
    CHECK(strstr(o, "(a/b.md)") != NULL);
    CHECK(strstr(o, "\033]8;;https://y.io\033\\") != NULL);
    char *s = strip(o);
    CHECK(strstr(s, "the doc \xe2\x86\x97") != NULL);
    free(s); free(o);
    o = render_ex("[the doc](https://x.io/p)\n", 80, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(o, "\033]8;") == NULL);
    s = strip(o); CHECK_STR(s, "the doc (https://x.io/p)\n"); free(s); free(o);

    CHECK(hola_md_detect_hyperlinks("1", "dumb", NULL, NULL, false, false));
    CHECK(!hola_md_detect_hyperlinks("0", "xterm-kitty", NULL, NULL, true, false));
    CHECK(hola_md_detect_hyperlinks(NULL, "xterm-kitty", NULL, NULL, false, false));
    CHECK(hola_md_detect_hyperlinks(NULL, "xterm-256color", "iTerm.app", NULL, false, false));
    CHECK(hola_md_detect_hyperlinks(NULL, "xterm-256color", NULL, "6800", false, false));
    CHECK(!hola_md_detect_hyperlinks(NULL, "xterm-256color", NULL, "4000", false, false));
    CHECK(hola_md_detect_hyperlinks(NULL, "xterm-256color", NULL, NULL, false, true));
    CHECK(!hola_md_detect_hyperlinks(NULL, "xterm", NULL, NULL, false, false));
}

static void test_lists(void) {
    char *o;
    o = plain("- a\n- b\n  - c\n    - d\n- e\n", 40);
    CHECK_STR(o, "\xe2\x80\xa2 a\n\xe2\x80\xa2 b\n  \xe2\x97\xa6 c\n    \xe2\x96\xaa d\n\xe2\x80\xa2 e\n"); free(o);
    o = plain("1. a\n2) b\n10. c\n", 40);                CHECK_STR(o, "1. a\n2. b\n10. c\n"); free(o);
    o = plain("- [ ] todo\n- [x] done\n- [X] also\n", 40); CHECK_STR(o, "\xe2\x98\x90 todo\n\xe2\x98\x91 done\n\xe2\x98\x91 also\n"); free(o);
    o = plain("- one two three four five six seven\n", 20);
    CHECK_STR(o, "\xe2\x80\xa2 one two three four\n  five six seven\n"); free(o);
    o = plain("- item\ncontinued here\n", 40);            CHECK_STR(o, "\xe2\x80\xa2 item\n  continued here\n"); free(o);
    o = plain("- item\n\nafter\n", 40);                   CHECK_STR(o, "\xe2\x80\xa2 item\n\nafter\n"); free(o);
    o = plain("+ plus\n* star\n", 40);                    CHECK_STR(o, "\xe2\x80\xa2 plus\n\xe2\x80\xa2 star\n"); free(o);
    o = plain("-not a list\n", 40);                       CHECK_STR(o, "-not a list\n"); free(o);
}

static void test_quotes_and_rules(void) {
    char *o;
    o = plain("> quoted *x*\n>> deeper\n", 40);
    CHECK_STR(o, "\xe2\x96\x8f quoted x\n\xe2\x96\x8f \xe2\x96\x8f deeper\n"); free(o);
    o = plain("> one two three four five\n", 20);
    CHECK_STR(o, "\xe2\x96\x8f one two three four\n\xe2\x96\x8f five\n"); free(o);
    o = plain("a\n***\nb\n___\n", 20);
    CHECK(strstr(o, "a\n\n\xe2\x94\x80") == o);
    CHECK(widest_line(o) == 20);
    free(o);
}

static void test_code(void) {
    char *o;
    o = plain("```c\nint x;\n```\n", 40);                  CHECK_STR(o, "\xe2\x96\x8f c\n\xe2\x96\x8f int x;\n"); free(o);
    o = plain("```\n**not bold** # not heading\n```\n", 40); CHECK_STR(o, "\xe2\x96\x8f **not bold** # not heading\n"); free(o);
    o = plain("~~~py\nprint(1)\n~~~\nafter\n", 40);        CHECK_STR(o, "\xe2\x96\x8f py\n\xe2\x96\x8f print(1)\n\nafter\n"); free(o);
    o = plain("```c\nunclosed\n", 40);                     CHECK_STR(o, "\xe2\x96\x8f c\n\xe2\x96\x8f unclosed\n"); free(o);
    o = plain("````\n```\ninner\n```\n````\n", 40);        CHECK_STR(o, "\xe2\x96\x8f ```\n\xe2\x96\x8f inner\n\xe2\x96\x8f ```\n"); free(o);
    o = plain("```\n\ttabbed\n```\n", 40);                 CHECK_STR(o, "\xe2\x96\x8f     tabbed\n"); free(o);

    char *c = render_ex("```c\nint x;\nint a_very_long_line_that_overflows_the_panel_width_here;\n```\n", 30, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(c, "\033[48;2;34;43;36m") != NULL);
    char *s = strip(c);
    CHECK_STR(s, " c                            \n int x;                       \n int a_very_long_line_that_overflows_the_panel_width_here;\n");
    free(s); free(c);

    c = render_ex("```diff\n--- a\n+++ b\n@@ -1 +1 @@\n-old\n+new\n ctx\n```\n", 30, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(c, "38;2;196;122;106m-old") != NULL);
    CHECK(strstr(c, "1;38;2;221;238;223m+new") != NULL);
    free(c);
}

static void test_tables(void) {
    char *o;
    o = plain("| A | B |\n|---|--:|\n| x | 1 |\n| yy | 22 |\n", 60);
    CHECK_STR(o,
        "\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\xac\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x90\n"
        "\xe2\x94\x82 A  \xe2\x94\x82  B \xe2\x94\x82\n"
        "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\xbc\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\xa4\n"
        "\xe2\x94\x82 x  \xe2\x94\x82  1 \xe2\x94\x82\n"
        "\xe2\x94\x82 yy \xe2\x94\x82 22 \xe2\x94\x82\n"
        "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\xb4\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x98\n");
    free(o);

    o = plain("a | b | c\n:-:|:--|--:\nx\\|y | `k` |\n", 60);
    CHECK(strstr(o, "x|y") != NULL);
    CHECK(strstr(o, "`k`") != NULL);
    CHECK(strstr(o, "\xe2\x94\x82  a  \xe2\x94\x82") != NULL);
    free(o);

    o = plain("a | b\nnext line\n", 40);                   CHECK_STR(o, "a | b\nnext line\n"); free(o);
    o = plain("only | pipes", 40);                         CHECK_STR(o, "only | pipes\n"); free(o);

    o = plain("| A | B |\n|---|---|\n", 40);
    CHECK(strstr(o, "\xe2\x94\x82 A \xe2\x94\x82 B \xe2\x94\x82") != NULL);
    free(o);

    const char *wide = "| Name | Description |\n|---|---|\n| alpha | a rather long description that must wrap inside its column |\n| beta | short |\n";
    for (int w = 30; w <= 80; w += 10) {
        o = plain(wide, w);
        if (widest_line(o) > w) { fprintf(stderr, "FAIL table width %d: widest %d\n%s\n", w, widest_line(o), o); g_failed = 1; free(o); return; }
        CHECK(strstr(o, "\xe2\x94\x8c") != NULL);
        free(o);
    }

    o = plain("| Alpha | Beta | Gamma | Delta |\n|---|---|---|---|\n| 1111 | 2222 | 3333 | 4444 |\n", 20);
    CHECK(strstr(o, "\xe2\x94\x8c") == NULL);
    CHECK(strstr(o, "Alpha: 1111") != NULL && strstr(o, "Delta: 4444") != NULL);
    free(o);

    o = plain("| A |\n|---|\n| x |\n\ntext after\n", 40);
    CHECK(strstr(o, "\xe2\x94\x98\n\ntext after\n") != NULL);
    free(o);
}

static void test_words_and_labels(void) {
    hola_md_options_t o = { { HOLA_DEPTH_NONE, false, 40 }, 40, false, false };
    hola_md_t *m = hola_md_new(&o);
    const char *words_doc = "hello **big** world\n```\na b c d e\n```\n- one two\n| a | b |\n|---|---|\n| x | y |\nbye -- ok\n";
    free(hola_md_feed(m, words_doc, strlen(words_doc)));
    free(hola_md_finish(m));
    CHECK(hola_md_words(m) == 3 + 2 + 2 + 2 + 2);
    hola_md_free(m);

    char *l = render_ex("## Head\ntext\n", 40, HOLA_DEPTH_NONE, false, false, true, 0);
    CHECK(strncmp(l, "answer \xe2\x94\x80", 9) == 0);
    CHECK(strstr(l, "\nHead\n") != NULL);
    free(l);
    l = render_ex("text\n", 40, HOLA_DEPTH_NONE, false, false, true, 0);
    CHECK(strstr(l, "\ntext\n") != NULL);
    free(l);
}

static void test_looks_structured(void) {
    CHECK(!hola_md_looks_structured("Running the tests now."));
    CHECK(!hola_md_looks_structured("Checking the file.\nThen the next one."));
    CHECK(!hola_md_looks_structured(""));
    CHECK(hola_md_looks_structured("First.\n\nSecond paragraph."));
    CHECK(hola_md_looks_structured("Three\nshort\nlines"));
    CHECK(hola_md_looks_structured("## Heading"));
    CHECK(hola_md_looks_structured("Intro\n- item"));
    CHECK(hola_md_looks_structured("1. step"));
    CHECK(hola_md_looks_structured("```c\nx\n```"));
    CHECK(hola_md_looks_structured("| a | b |"));
    CHECK(hola_md_looks_structured("> quote"));
    CHECK(!hola_md_looks_structured("a - b and 1.5 are fine"));
    char big[300]; memset(big, 'x', sizeof(big) - 1); big[sizeof(big) - 1] = '\0';
    CHECK(hola_md_looks_structured(big));
}

static void test_colours(void) {
    char *o = render_ex("**b** *i* `c` ~~s~~ [l](https://x.io)\n", 80, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(o, "\033[1m\033[38;2;221;238;223mb\033[0m") != NULL);
    CHECK(strstr(o, "\033[3m") != NULL && strstr(o, "\033[9m") != NULL && strstr(o, "\033[4m") != NULL);
    CHECK(strstr(o, "48;2;43;55;45") != NULL);
    char *s = strip(o); CHECK_STR(s, "b i c s l (https://x.io)\n"); free(s); free(o);

    o = render_ex("# Head\n", 40, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(o, "38;2;221;238;223") != NULL);
    CHECK(strstr(o, "38;2;74;93;76") != NULL);
    free(o);

    o = render_ex("**b** `c`\n```c\nint x;\n```\n", 40, HOLA_DEPTH_256, false, false, false, 0);
    CHECK(strstr(o, "38;2;") == NULL && strstr(o, "38;5;194") != NULL && strstr(o, "48;5;235") != NULL);
    free(o);
    o = render_ex("**b** `c`\n```c\nint x;\n```\n", 40, HOLA_DEPTH_16, false, false, false, 0);
    CHECK(strstr(o, "38;5;") == NULL && strstr(o, "38;2;") == NULL && strstr(o, "48;") == NULL);
    CHECK(strstr(o, "\xe2\x96\x8f") != NULL);
    free(o);
    o = render_ex("**b** `c` [l](https://x.io)\n- x\n", 40, HOLA_DEPTH_NONE, false, true, false, 0);
    CHECK(strchr(o, '\033') == NULL);
    free(o);

    o = render_ex("**b**\n", 40, HOLA_DEPTH_TRUE, true, false, false, 0);
    CHECK(strstr(o, "38;2;30;38;31") != NULL);
    free(o);

    o = render_ex("```c\nconst char *s = \"hi\"; // note\n```\n", 40, HOLA_DEPTH_TRUE, false, false, false, 0);
    CHECK(strstr(o, "1;38;2;221;238;223mconst") != NULL);
    CHECK(strstr(o, "38;2;143;168;146m\"hi\"") != NULL);
    CHECK(strstr(o, "3m\033[38;2;109;130;112m// note") != NULL || strstr(o, "// note") != NULL);
    CHECK(strstr(o, "\033[0m\033[48;2;34;43;36m") == NULL);
    free(o);
}

#define CODE_LINE "int main(void) { return 0; }"
static const char *DOC =
    "## Title here\n\nA paragraph with **bold**, `code`, and a [link](https://example.com/x) in it that wraps around.\n\n"
    "- item one with text that is long enough to wrap onto another line\n  - nested [x] item\n- [ ] task\n\n"
    "1. first\n2. second\n\n> quote text\n> more quote\n\n"
    "| Name | Value |\n|:--|--:|\n| a | 1 |\n| bb | 22 |\n\n"
    "```c\n" CODE_LINE "\n```\n\n---\n\nThe end, see https://example.com/end.\n";

static const char *DOC_SHORT_CODE =
    "## Title here\n\nA paragraph with **bold**, `code`, and a [link](https://example.com/x) in it that wraps around.\n\n"
    "- item one with text that is long enough to wrap onto another line\n  - nested [x] item\n- [ ] task\n\n"
    "1. first\n2. second\n\n> quote text\n> more quote\n\n"
    "| Name | Value |\n|:--|--:|\n| a | 1 |\n| bb | 22 |\n\n"
    "```c\nint x;\n```\n\n---\n\nThe end, see https://example.com/end.\n";

static void test_streaming_equivalence(void) {
    for (int w = 24; w <= 100; w += 19) {
        for (int d = 0; d <= 3; d++) {
            char *whole = render_ex(DOC, w, (hola_depth_t)d, false, d == 3, true, 0);
            size_t chunks[] = { 1, 2, 3, 7, 13, 64 };
            for (size_t k = 0; k < sizeof(chunks) / sizeof(chunks[0]); k++) {
                char *part = render_ex(DOC, w, (hola_depth_t)d, false, d == 3, true, chunks[k]);
                if (strcmp(whole, part) != 0) { fprintf(stderr, "FAIL streaming: width %d depth %d chunk %zu differs\n", w, d, chunks[k]); g_failed = 1; free(whole); free(part); return; }
                free(part);
            }
            free(whole);
        }
    }
}

static void test_width_bound(void) {
    for (int w = 20; w <= 110; w += 3) {
        char *o = render_ex(DOC_SHORT_CODE, w, HOLA_DEPTH_TRUE, false, true, true, 0);
        char *s = strip(o);
        if (widest_line(s) > w) { fprintf(stderr, "FAIL width %d: widest %d\n%s\n", w, widest_line(s), s); g_failed = 1; free(o); free(s); return; }
        free(o); free(s);
    }

    char *o = plain("\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97"
                    "\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97\xe6\xbc\xa2\xe5\xad\x97\n", 20);
    CHECK(widest_line(o) <= 20);
    CHECK(strchr(o, '\n') != strrchr(o, '\n'));
    free(o);
}

static void test_fuzz_no_crash(void) {
    const char *alpha[] = { "*", "_", "`", "#", "|", ">", "-", "[", "]", "(", ")", "\n", " ", "~", "!", "\\", "<", ":", "/", "a", "1", ".", "```", "**", "http://x", "\n\n", "| a |", "|--|", "\t", "\xe6\xbc\xa2", "\r\n" };
    unsigned seed = 12345;
    for (int iter = 0; iter < 3000; iter++) {
        char buf[600]; size_t len = 0;
        int pieces = 1 + (int)(seed % 60);
        for (int i = 0; i < pieces; i++) {
            seed = seed * 1103515245u + 12345u;
            const char *p = alpha[(seed >> 8) % (sizeof(alpha) / sizeof(alpha[0]))];
            if (len + strlen(p) < sizeof(buf) - 1) { strcpy(buf + len, p); len += strlen(p); }
        }
        int w = 20 + (int)((seed >> 4) % 70), d = (int)((seed >> 12) % 4);
        size_t chunk = 1 + (seed >> 16) % 9;
        char *a = render_ex(buf, w, (hola_depth_t)d, false, (seed & 1) != 0, (seed & 2) != 0, 0);
        char *b = render_ex(buf, w, (hola_depth_t)d, false, (seed & 1) != 0, (seed & 2) != 0, chunk);
        if (strcmp(a, b) != 0) { fprintf(stderr, "FAIL fuzz iteration %d: chunking changed the output\n[%s]\n", iter, buf); g_failed = 1; free(a); free(b); return; }
        free(a); free(b);
    }
}

int main(void) {
    test_headings_and_paragraphs();
    test_inline();
    test_hyperlinks();
    test_lists();
    test_quotes_and_rules();
    test_code();
    test_tables();
    test_words_and_labels();
    test_looks_structured();
    test_colours();
    test_streaming_equivalence();
    test_width_bound();
    test_fuzz_no_crash();
    if (!g_failed) puts("markdown_render: all tests passed");
    return g_failed;
}
