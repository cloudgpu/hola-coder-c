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

#include "../src/prompt_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#define CHECK_STR(got, want) do { if (strcmp((got), (want)) != 0) { \
    fprintf(stderr, "FAIL %s:%d\n--- got ---\n%s\n--- want ---\n%s\n", __FILE__, __LINE__, (got), (want)); return 1; } } while (0)

static const hola_theme_t PLAIN = { HOLA_DEPTH_NONE, false, 100 };

static hola_prompt_info_t sample(void) {
    hola_prompt_info_t p;
    memset(&p, 0, sizeof(p));
    p.project = "~/personal/hola/hola";
    p.branch = "master";
    p.dirty = true;
    p.model = "muse";
    p.ctx_used = 12000;
    p.ctx_budget = 32000;
    p.last_turn_ms = 4100;
    p.last_tool_calls = 3;
    return p;
}

static size_t cols_of_line(const char *s, size_t n) {
    size_t c = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    return c;
}

static size_t widest(const char *s) {
    char clean[4096]; size_t o = 0;
    for (size_t i = 0; s[i] && o + 1 < sizeof(clean); i++) {
        if (s[i] == '\033') { while (s[i] && s[i] != 'm') i++; continue; }
        clean[o++] = s[i];
    }
    clean[o] = '\0';
    size_t best = 0; const char *line = clean;
    for (;;) {
        const char *nl = strchr(line, '\n');
        size_t n = nl ? (size_t)(nl - line) : strlen(line);
        size_t c = cols_of_line(line, n);
        if (c > best) best = c;
        if (!nl) break;
        line = nl + 1;
    }
    return best;
}

static int test_detect(void) {
    hola_theme_t t = hola_theme_detect(true, "truecolor", "xterm-256color", NULL, NULL, 120);
    CHECK(t.depth == HOLA_DEPTH_TRUE && !t.light && t.width == 120);
    CHECK(hola_theme_detect(true, "24bit", NULL, NULL, NULL, 0).width == 80);
    CHECK(hola_theme_detect(true, NULL, "xterm-256color", NULL, NULL, 80).depth == HOLA_DEPTH_256);
    CHECK(hola_theme_detect(true, NULL, "xterm", NULL, NULL, 80).depth == HOLA_DEPTH_16);
    CHECK(hola_theme_detect(false, "truecolor", "xterm-256color", NULL, NULL, 80).depth == HOLA_DEPTH_NONE);
    CHECK(hola_theme_detect(true, NULL, NULL, "light", NULL, 80).light);
    CHECK(!hola_theme_detect(true, NULL, NULL, "dark", "0;15", 80).light);
    CHECK(hola_theme_detect(true, NULL, NULL, NULL, "0;15", 80).light);
    CHECK(hola_theme_detect(true, NULL, NULL, NULL, "15;7", 80).light);
    CHECK(!hola_theme_detect(true, NULL, NULL, NULL, "15;0", 80).light);
    return 0;
}

static int test_prompt_plain(void) {
    char out[1024];
    hola_prompt_info_t p = sample();
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK_STR(out,
        "\xe2\x95\xad\xe2\x94\x80 \xe2\x97\x86 hola \xe2\x94\x80 ~/personal/hola/hola \xe2\x94\x80 master \xe2\x9c\xb1\n"
        "\xe2\x94\x82  muse \xc2\xb7 ctx \xe2\x96\xb0\xe2\x96\xb0\xe2\x96\xb0\xe2\x96\xb1\xe2\x96\xb1\xe2\x96\xb1\xe2\x96\xb1\xe2\x96\xb1 12k/32k"
        " \xc2\xb7 last turn 4.1s \xc2\xb7 3 tool calls\n"
        "\xe2\x95\xb0\xe2\x94\x80\xe2\x9d\xaf ");
    CHECK(strchr(out, '\033') == NULL);

    p.dirty = false; p.last_tool_calls = 1; p.ctx_used = 950; p.ctx_budget = 0;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "master\n") != NULL);
    CHECK(strstr(out, "ctx 950 ") != NULL);
    CHECK(strstr(out, "1 tool call\n") != NULL);

    p = sample(); p.branch = NULL;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "~/personal/hola/hola\n") != NULL);

    p = sample(); p.ctx_budget = 128000; p.ctx_used = 8200;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "8.2k/128k") != NULL);
    return 0;
}

static int test_prompt_states(void) {
    char out[1024];
    hola_prompt_info_t p = sample();

    p.last_turn_ms = -1; p.ctx_used = 0; p.note = "new session";
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "muse \xc2\xb7 new session\n") != NULL);
    CHECK(strstr(out, "last turn") == NULL && strstr(out, "ctx") == NULL);

    p = sample(); p.last_status = "failed";
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "3 tool calls \xc2\xb7 failed\n") != NULL);
    return 0;
}

#define UP "\xe2\x86\x91"
#define DN "\xe2\x86\x93"

static int test_prompt_session_totals(void) {
    char out[1024];
    hola_prompt_info_t p = sample();
    p.sess_in = 41200; p.sess_out = 3100;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "3 tool calls \xc2\xb7 session " UP "41.2k " DN "3.1k\n") != NULL);

    p.sess_workers = 12800;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, DN "3.1k (+12.8k workers)\n") != NULL);

    p.sess_in = 950; p.sess_out = 40; p.sess_workers = 0;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "session " UP "950 " DN "40\n") != NULL);

    p.sess_in = 0; p.sess_out = 0;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "session") == NULL);

    p.sess_in = 2500000; p.sess_out = 90000;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, UP "2500k " DN "90k") != NULL);

    p = sample(); p.sess_in = 41200; p.sess_out = 3100; p.last_status = "failed";
    for (int w = 24; w <= 120; w += 8) {
        hola_theme_t t = { HOLA_DEPTH_TRUE, false, w };
        hola_theme_prompt(&t, &p, out, sizeof(out));
        if (widest(out) > (size_t)(w - 1)) { fprintf(stderr, "FAIL session width %d: widest %zu\n%s\n", w, widest(out), out); return 1; }
    }
    hola_theme_t t84 = { HOLA_DEPTH_NONE, false, 84 };
    hola_theme_prompt(&t84, &p, out, sizeof(out));
    CHECK(strstr(out, "session") != NULL);
    return 0;
}

static int test_prompt_cache_rate(void) {
    char out[1024];
    hola_prompt_info_t p = sample();
    p.sess_in = 172000; p.sess_out = 2600; p.sess_cached = 65360;
    p.cache_reported = true; p.last_in = 9000; p.last_cached = 8190;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "session " UP "172k " DN "2.6k \xc2\xb7 cache 38% (last 91%)\n") != NULL);

    p.last_in = 0; p.last_cached = 0;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, DN "2.6k \xc2\xb7 cache 38%\n") != NULL);
    CHECK(strstr(out, "(last") == NULL);

    p.sess_in = 3000; p.sess_out = 40; p.sess_cached = 0; p.cache_reported = true;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "session " UP "3k " DN "40 \xc2\xb7 cache 0%\n") != NULL);

    p.cache_reported = false; p.sess_cached = 0;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "cache") == NULL);

    p.cache_reported = false; p.sess_cached = 1200; p.sess_in = 3000;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "cache 40%") != NULL);

    p = sample(); p.sess_in = 0; p.sess_out = 0; p.cache_reported = true;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, "cache") == NULL);

    p = sample(); p.sess_in = 41200; p.sess_out = 3100; p.sess_cached = 20000; p.cache_reported = true;
    p.sess_workers = 12800;
    hola_theme_prompt(&PLAIN, &p, out, sizeof(out));
    CHECK(strstr(out, DN "3.1k (+12.8k workers) \xc2\xb7 cache 49%\n") != NULL);
    return 0;
}

static int test_prompt_colour(void) {
    char out[2048];
    hola_theme_t tc = { HOLA_DEPTH_TRUE, false, 100 };
    hola_prompt_info_t p = sample();
    hola_theme_prompt(&tc, &p, out, sizeof(out));
    CHECK(strstr(out, "\033[38;2;182;205;189m~/personal/hola/hola\033[0m") != NULL);
    CHECK(strstr(out, "\033[1;38;2;182;205;189m\xe2\x9d\xaf\033[0m") != NULL);
    CHECK(strstr(out, "\033[38;2;143;168;146mmaster") != NULL);
    CHECK(strstr(out, "38;2;196;122;106") == NULL);
    CHECK(widest(out) <= 99);

    p.ctx_used = 29400; p.last_status = "interrupted";
    hola_theme_prompt(&tc, &p, out, sizeof(out));
    CHECK(strstr(out, "38;2;196;122;106") != NULL);
    CHECK(strstr(out, "\033[1;38;2;196;122;106m\xe2\x9d\xaf\033[0m") != NULL);

    hola_theme_t c256 = { HOLA_DEPTH_256, false, 100 }, c16 = { HOLA_DEPTH_16, false, 100 };
    p = sample();
    hola_theme_prompt(&c256, &p, out, sizeof(out));
    CHECK(strstr(out, "\033[38;5;151m~/personal/hola/hola") != NULL);
    CHECK(strstr(out, "38;2;") == NULL);
    hola_theme_prompt(&c16, &p, out, sizeof(out));
    CHECK(strstr(out, "\033[32m~/personal/hola/hola") != NULL);
    CHECK(strstr(out, "38;5;") == NULL && strstr(out, "38;2;") == NULL);

    hola_theme_t light = { HOLA_DEPTH_TRUE, true, 100 };
    hola_theme_prompt(&light, &p, out, sizeof(out));
    CHECK(strstr(out, "\033[1;38;2;63;79;65m\xe2\x9d\xaf") != NULL);
    return 0;
}

static int test_prompt_narrow(void) {
    char out[2048];
    hola_prompt_info_t p = sample();
    p.project = "~/very/long/directory/structure/that/goes/on/and/on/project-name";
    p.branch = "feature/a-rather-long-branch-name-for-testing";
    p.last_turn_ms = 38200; p.last_tool_calls = 12; p.last_status = "failed";
    for (int w = 24; w <= 120; w += 8) {
        hola_theme_t t = { HOLA_DEPTH_TRUE, false, w };
        hola_theme_prompt(&t, &p, out, sizeof(out));
        if (widest(out) > (size_t)(w - 1)) { fprintf(stderr, "FAIL width %d: widest %zu\n%s\n", w, widest(out), out); return 1; }
    }
    hola_theme_t t40 = { HOLA_DEPTH_NONE, false, 40 };
    hola_theme_prompt(&t40, &p, out, sizeof(out));
    CHECK(strstr(out, "\xe2\x80\xa6") != NULL);
    CHECK(strstr(out, "project-name") != NULL);
    return 0;
}

static int test_banner(void) {
    char out[2048];
    hola_banner_info_t b = { "1.21.0", "muse-spark-1.3-contributor", "muse", "responses", "api.meta.ai",
                             "~/personal/hola/hola", "4f2a1c9e", "new" };
    hola_theme_banner(&PLAIN, &b, out, sizeof(out));
    CHECK_STR(out,
        "  \xe2\x95\xbb \xe2\x95\xbb\xe2\x94\x8f\xe2\x94\x81\xe2\x94\x93\xe2\x95\xbb  \xe2\x94\x8f\xe2\x94\x81\xe2\x94\x93   coder 1.21.0\n"
        "  \xe2\x94\xa3\xe2\x94\x81\xe2\x94\xab\xe2\x94\x83 \xe2\x94\x83\xe2\x94\x83  \xe2\x94\xa3\xe2\x94\x81\xe2\x94\xab   model   muse-spark-1.3-contributor (muse) \xc2\xb7 responses \xc2\xb7 api.meta.ai\n"
        "  \xe2\x95\xb9 \xe2\x95\xb9\xe2\x94\x97\xe2\x94\x81\xe2\x94\x9b\xe2\x94\x97\xe2\x94\x81\xe2\x95\xb8\xe2\x95\xb9 \xe2\x95\xb9   project ~/personal/hola/hola \xc2\xb7 session 4f2a1c9e \xc2\xb7 new\n");

    for (int w = 40; w <= 100; w += 10) {
        hola_theme_t t = { HOLA_DEPTH_TRUE, false, w };
        hola_theme_banner(&t, &b, out, sizeof(out));
        if (widest(out) > (size_t)(w - 1)) { fprintf(stderr, "FAIL banner width %d: widest %zu\n%s\n", w, widest(out), out); return 1; }
    }
    hola_theme_t t60 = { HOLA_DEPTH_NONE, false, 60 };
    hola_theme_banner(&t60, &b, out, sizeof(out));
    CHECK(strstr(out, "api.meta.ai") == NULL);
    CHECK(strstr(out, "muse-spark-1.3-contributor") != NULL);

    hola_banner_info_t lb = b;
    lb.project = "/home/siraj/.claude/jobs/7573b52f/tmp/restart-resume-test/some/deep/project";
    lb.session_note = "resumed, 12 messages";
    hola_theme_t t80 = { HOLA_DEPTH_NONE, false, 80 };
    hola_theme_banner(&t80, &lb, out, sizeof(out));
    CHECK(strstr(out, "resumed, 12 messages") != NULL);
    CHECK(strstr(out, "session 4f2a1c9e") != NULL);
    CHECK(widest(out) <= 79);
    for (int w = 40; w <= 100; w += 10) {
        hola_theme_t tw = { HOLA_DEPTH_TRUE, false, w };
        hola_theme_banner(&tw, &lb, out, sizeof(out));
        if (widest(out) > (size_t)(w - 1)) { fprintf(stderr, "FAIL long-path banner width %d: widest %zu\n%s\n", w, widest(out), out); return 1; }
    }

    hola_theme_t tc = { HOLA_DEPTH_TRUE, false, 100 };
    hola_theme_banner(&tc, &b, out, sizeof(out));
    CHECK(strstr(out, "38;2;221;238;223") != NULL && strstr(out, "38;2;182;205;189") != NULL && strstr(out, "38;2;143;168;146") != NULL);
    return 0;
}

static int test_prompt_line(void) {
    char out[128];
    hola_theme_prompt_line(&PLAIN, false, out, sizeof(out));
    CHECK_STR(out, "\xe2\x95\xb0\xe2\x94\x80\xe2\x9d\xaf ");
    hola_theme_t tc = { HOLA_DEPTH_TRUE, false, 100 };
    hola_theme_prompt_line(&tc, true, out, sizeof(out));
    CHECK(strstr(out, "\033[1;38;2;196;122;106m\xe2\x9d\xaf\033[0m") != NULL);
    return 0;
}

static int test_misc(void) {
    char d[32];
    hola_theme_fmt_duration_ms(850, d, sizeof(d)); CHECK_STR(d, "850ms");
    hola_theme_fmt_duration_ms(4100, d, sizeof(d)); CHECK_STR(d, "4.1s");
    hola_theme_fmt_duration_ms(38200, d, sizeof(d)); CHECK_STR(d, "38s");
    hola_theme_fmt_duration_ms(125000, d, sizeof(d)); CHECK_STR(d, "2m05s");

    char small[16]; memset(small, 'x', sizeof(small));
    hola_prompt_info_t p = sample();
    size_t n = hola_theme_prompt(&PLAIN, &p, small, sizeof(small));
    CHECK(n < sizeof(small) && small[n] == '\0');
    CHECK(hola_theme_prompt(&PLAIN, &p, small, 0) == 0);
    return 0;
}

int main(void) {
    int rc = 0;
    rc |= test_detect();
    rc |= test_prompt_plain();
    rc |= test_prompt_states();
    rc |= test_prompt_session_totals();
    rc |= test_prompt_cache_rate();
    rc |= test_prompt_colour();
    rc |= test_prompt_narrow();
    rc |= test_banner();
    rc |= test_prompt_line();
    rc |= test_misc();
    if (rc == 0) puts("prompt_theme: all tests passed");
    return rc;
}
