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

#include "prompt_theme.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef hola_color_t role_t;
#define R_COUNT HOLA_COLOR_COUNT

typedef struct { unsigned char r, g, b; unsigned char c256; const char *c16; } swatch_t;

static const swatch_t DARK[R_COUNT] = {
    [HOLA_COLOR_BRAND]     = { 0xb6, 0xcd, 0xbd, 151, "32" },
    [HOLA_COLOR_PATH]      = { 0xb6, 0xcd, 0xbd, 151, "32" },
    [HOLA_COLOR_GIT]       = { 0x8f, 0xa8, 0x92, 108, "2;32" },
    [HOLA_COLOR_DIM]       = { 0x6d, 0x82, 0x70,  65, "2" },
    [HOLA_COLOR_FRAME]     = { 0x4a, 0x5d, 0x4c,  59, "2" },
    [HOLA_COLOR_ERR]       = { 0xc4, 0x7a, 0x6a, 167, "31" },
    [HOLA_COLOR_HI]        = { 0xdd, 0xee, 0xdf, 194, "1" },
    [HOLA_COLOR_METER]     = { 0x8f, 0xa8, 0x92, 108, "32" },
    [HOLA_COLOR_METER_OFF] = { 0x3a, 0x48, 0x3c, 238, "2" },
    [HOLA_COLOR_W1]        = { 0xdd, 0xee, 0xdf, 194, "32" },
    [HOLA_COLOR_W2]        = { 0xb6, 0xcd, 0xbd, 151, "32" },
    [HOLA_COLOR_W3]        = { 0x8f, 0xa8, 0x92, 108, "2;32" },
    [HOLA_COLOR_CODE_BG]   = { 0x22, 0x2b, 0x24, 235, "" },
    [HOLA_COLOR_INLINE_BG] = { 0x2b, 0x37, 0x2d, 236, "" },
};

static const swatch_t LIGHT[R_COUNT] = {
    [HOLA_COLOR_BRAND]     = { 0x3f, 0x4f, 0x41,  59, "32" },
    [HOLA_COLOR_PATH]      = { 0x4d, 0x5f, 0x4f,  59, "32" },
    [HOLA_COLOR_GIT]       = { 0x5c, 0x71, 0x5e,  65, "2;32" },
    [HOLA_COLOR_DIM]       = { 0x8f, 0xa8, 0x92, 108, "2" },
    [HOLA_COLOR_FRAME]     = { 0xb6, 0xcd, 0xbd, 151, "2" },
    [HOLA_COLOR_ERR]       = { 0xa8, 0x5a, 0x49, 131, "31" },
    [HOLA_COLOR_HI]        = { 0x1e, 0x26, 0x1f, 234, "1" },
    [HOLA_COLOR_METER]     = { 0x5c, 0x71, 0x5e,  65, "32" },
    [HOLA_COLOR_METER_OFF] = { 0xdd, 0xee, 0xdf, 194, "2" },
    [HOLA_COLOR_W1]        = { 0x2a, 0x35, 0x2b, 235, "32" },
    [HOLA_COLOR_W2]        = { 0x3f, 0x4f, 0x41,  59, "32" },
    [HOLA_COLOR_W3]        = { 0x5c, 0x71, 0x5e,  65, "2;32" },
    [HOLA_COLOR_CODE_BG]   = { 0xe3, 0xef, 0xe3, 194, "" },
    [HOLA_COLOR_INLINE_BG] = { 0xd3, 0xe6, 0xd6, 152, "" },
};

hola_theme_t hola_theme_detect(bool color_enabled, const char *colorterm, const char *term,
                               const char *hola_theme, const char *colorfgbg, int width) {
    hola_theme_t t = { HOLA_DEPTH_NONE, false, width > 0 ? width : 80 };
    if (color_enabled) {
        if (colorterm && (strstr(colorterm, "truecolor") || strstr(colorterm, "24bit"))) t.depth = HOLA_DEPTH_TRUE;
        else if (term && strstr(term, "256color")) t.depth = HOLA_DEPTH_256;
        else t.depth = HOLA_DEPTH_16;
    }
    if (hola_theme && strcmp(hola_theme, "light") == 0) t.light = true;
    else if (hola_theme && strcmp(hola_theme, "dark") == 0) t.light = false;
    else if (colorfgbg) {
        const char *semi = strrchr(colorfgbg, ';');
        int bg = semi ? atoi(semi + 1) : -1;
        t.light = (bg == 7 || bg == 15);
    }
    return t;
}

typedef struct { char *p; size_t cap, len; int cols; } sb_t;

static size_t utf8_cols(const char *s) {
    size_t n = 0;
    for (; s && *s; s++) if (((unsigned char)*s & 0xC0) != 0x80) n++;
    return n;
}

static void sb_raw(sb_t *b, const char *s) {
    size_t n = strlen(s);
    if (b->len + n + 1 > b->cap) n = b->cap > b->len + 1 ? b->cap - b->len - 1 : 0;
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void sb_plain(sb_t *b, const char *s) { sb_raw(b, s); b->cols += (int)utf8_cols(s); }

static void style(const hola_theme_t *t, role_t role, bool bold, char *out, size_t n) {
    const swatch_t *sw = &(t->light ? LIGHT : DARK)[role];
    const char *b = bold ? "1;" : "";
    bool bg = role == HOLA_COLOR_CODE_BG || role == HOLA_COLOR_INLINE_BG;
    const char *plane = bg ? "48" : "38";
    switch (t->depth) {
    case HOLA_DEPTH_TRUE: snprintf(out, n, "\033[%s%s;2;%u;%u;%um", b, plane, sw->r, sw->g, sw->b); break;
    case HOLA_DEPTH_256:  snprintf(out, n, "\033[%s%s;5;%um", b, plane, sw->c256); break;
    case HOLA_DEPTH_16:
        if (bg || !sw->c16[0]) out[0] = '\0';
        else snprintf(out, n, "\033[%s%sm", (bold && sw->c16[0] != '1') ? "1;" : "", sw->c16);
        break;
    default:              out[0] = '\0'; break;
    }
}

size_t hola_theme_sgr(const hola_theme_t *t, hola_color_t role, bool bold, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = '\0';
    if (!t || (unsigned)role >= HOLA_COLOR_COUNT) return 0;
    style(t, role, bold, out, cap);
    return strlen(out);
}

size_t hola_theme_bar(const hola_theme_t *t, char *out, size_t cap) {
    char st[40];
    if (!out || !cap) return 0;
    style(t, HOLA_COLOR_BRAND, false, st, sizeof(st));
    int n = st[0] ? snprintf(out, cap, "%s\xe2\x94\x82\033[0m ", st) : snprintf(out, cap, "\xe2\x94\x82 ");
    return n > 0 ? (size_t)n : 0;
}

static void sb_role(sb_t *b, const hola_theme_t *t, role_t role, bool bold, const char *s) {
    char st[40];
    style(t, role, bold, st, sizeof(st));
    if (st[0]) sb_raw(b, st);
    sb_plain(b, s);
    if (st[0]) sb_raw(b, "\033[0m");
}

static void fit_head(const char *s, int avail, char *out, size_t cap) {
    if ((int)utf8_cols(s) <= avail) { snprintf(out, cap, "%s", s); return; }
    if (avail < 2) { snprintf(out, cap, "\xe2\x80\xa6"); return; }
    size_t keep = 0; int cols = 0;
    while (s[keep]) {
        size_t next = keep + 1;
        while (s[next] && ((unsigned char)s[next] & 0xC0) == 0x80) next++;
        if (cols + 1 > avail - 1) break;
        cols++; keep = next;
    }
    snprintf(out, cap, "%.*s\xe2\x80\xa6", (int)keep, s);
}

static void fit_tail(const char *s, int avail, char *out, size_t cap) {
    int total = (int)utf8_cols(s);
    if (total <= avail) { snprintf(out, cap, "%s", s); return; }
    if (avail < 2) { snprintf(out, cap, "\xe2\x80\xa6"); return; }
    int skip = total - (avail - 1);
    const char *p = s;
    while (*p && skip > 0) {
        p++;
        while (*p && ((unsigned char)*p & 0xC0) == 0x80) p++;
        skip--;
    }
    snprintf(out, cap, "\xe2\x80\xa6%s", p);
}

void hola_theme_fmt_duration_ms(unsigned long ms, char *out, size_t n) {
    if (ms < 1000) snprintf(out, n, "%lums", ms);
    else if (ms < 10000) snprintf(out, n, "%.1fs", (double)ms / 1000.0);
    else if (ms < 60000) snprintf(out, n, "%lus", ms / 1000);
    else snprintf(out, n, "%lum%02lus", ms / 60000, (ms % 60000) / 1000);
}

static void fmt_tokens(unsigned long n_long, char *out, size_t cap) {
    unsigned n = n_long > 4000000000ul ? 4000000000u : (unsigned)n_long;
    if (n < 1000) { snprintf(out, cap, "%u", n); return; }
    if (n >= 100000) { snprintf(out, cap, "%uk", (n + 500) / 1000); return; }
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%.1f", (double)n / 1000.0);
    size_t l = strlen(tmp);
    if (l > 2 && tmp[l - 1] == '0' && tmp[l - 2] == '.') tmp[l - 2] = '\0';
    snprintf(out, cap, "%sk", tmp);
}

static unsigned long cache_pct(unsigned long cached, unsigned long in) {
    if (in == 0) return 0;
    unsigned long pct = (cached * 100 + in / 2) / in;
    return pct > 100 ? 100 : pct;
}

static const char *const WORDMARK[3] = {
    "\xe2\x95\xbb \xe2\x95\xbb\xe2\x94\x8f\xe2\x94\x81\xe2\x94\x93\xe2\x95\xbb  \xe2\x94\x8f\xe2\x94\x81\xe2\x94\x93",
    "\xe2\x94\xa3\xe2\x94\x81\xe2\x94\xab\xe2\x94\x83 \xe2\x94\x83\xe2\x94\x83  \xe2\x94\xa3\xe2\x94\x81\xe2\x94\xab",
    "\xe2\x95\xb9 \xe2\x95\xb9\xe2\x94\x97\xe2\x94\x81\xe2\x94\x9b\xe2\x94\x97\xe2\x94\x81\xe2\x95\xb8\xe2\x95\xb9 \xe2\x95\xb9",
};
#define WORDMARK_COLS 12
#define BANNER_LABEL_COLS 8

size_t hola_theme_banner(const hola_theme_t *t, const hola_banner_info_t *bi, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = '\0';
    sb_t b = { out, cap, 0, 0 };
    static const role_t wm_role[3] = { HOLA_COLOR_W1, HOLA_COLOR_W2, HOLA_COLOR_W3 };
    int avail = t->width - 2 - WORDMARK_COLS - 3 - BANNER_LABEL_COLS - 1;
    if (avail < 12) avail = 12;
    char tmp[512], part[256];

    for (int row = 0; row < 3; row++) {
        sb_plain(&b, "  ");
        sb_role(&b, t, wm_role[row], true, WORDMARK[row]);
        sb_plain(&b, "   ");
        if (row == 0) {
            sb_role(&b, t, HOLA_COLOR_HI, true, "coder");
            if (bi->version && *bi->version) { sb_plain(&b, " "); sb_role(&b, t, HOLA_COLOR_DIM, false, bi->version); }
        } else if (row == 1) {
            sb_role(&b, t, HOLA_COLOR_DIM, false, "model   ");
            fit_head(bi->model && *bi->model ? bi->model : "default", avail, tmp, sizeof(tmp));
            sb_role(&b, t, HOLA_COLOR_HI, false, tmp);
            int used = (int)utf8_cols(tmp);
            if (bi->profile && *bi->profile) {
                snprintf(part, sizeof(part), " (%s)", bi->profile);
                if (used + (int)utf8_cols(part) <= avail) { sb_role(&b, t, HOLA_COLOR_DIM, false, part); used += (int)utf8_cols(part); }
            }
            if (bi->api && *bi->api) {
                snprintf(part, sizeof(part), " \xc2\xb7 %s", bi->api);
                if (used + (int)utf8_cols(part) <= avail) { sb_role(&b, t, HOLA_COLOR_DIM, false, part); used += (int)utf8_cols(part); }
            }
            if (bi->host && *bi->host) {
                snprintf(part, sizeof(part), " \xc2\xb7 %s", bi->host);
                if (used + (int)utf8_cols(part) <= avail) sb_role(&b, t, HOLA_COLOR_DIM, false, part);
            }
        } else {
            sb_role(&b, t, HOLA_COLOR_DIM, false, "project ");
            const char *proj = bi->project && *bi->project ? bi->project : ".";

            char suffix[128] = "";
            if (bi->session && *bi->session) {
                snprintf(suffix, sizeof(suffix), " \xc2\xb7 session %s", bi->session);
                if (bi->session_note && *bi->session_note) {
                    size_t l = strlen(suffix);
                    snprintf(suffix + l, sizeof(suffix) - l, " \xc2\xb7 %s", bi->session_note);
                }
                if (avail - (int)utf8_cols(suffix) < 8) {
                    snprintf(suffix, sizeof(suffix), " \xc2\xb7 session %s", bi->session);
                    if (avail - (int)utf8_cols(suffix) < 8) suffix[0] = '\0';
                }
            }
            fit_tail(proj, avail - (int)utf8_cols(suffix), tmp, sizeof(tmp));
            sb_role(&b, t, HOLA_COLOR_PATH, false, tmp);
            if (suffix[0]) sb_role(&b, t, HOLA_COLOR_DIM, false, suffix);
        }
        sb_plain(&b, "\n");
    }
    return b.len;
}

static void meter(sb_t *b, const hola_theme_t *t, unsigned used, unsigned budget, bool high) {
    unsigned filled = budget ? (unsigned)(((uint64_t)used * 8 + budget / 2) / budget) : 0;
    if (used > 0 && filled == 0) filled = 1;
    if (filled > 8) filled = 8;
    for (unsigned i = 0; i < 8; i++)
        sb_role(b, t, i < filled ? (high ? HOLA_COLOR_ERR : HOLA_COLOR_METER) : HOLA_COLOR_METER_OFF, false,
                i < filled ? "\xe2\x96\xb0" : "\xe2\x96\xb1");
}

size_t hola_theme_prompt(const hola_theme_t *t, const hola_prompt_info_t *p, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = '\0';
    sb_t b = { out, cap, 0, 0 };
    int width = t->width;
    char path[512], branch[96], tmp[64], tok_a[24], tok_b[24], dur[24];

    bool have_branch = p->branch && *p->branch;
    if (have_branch) fit_head(p->branch, 28, branch, sizeof(branch));
    int fixed = 12;
    int branch_cols = have_branch ? 3 + (int)utf8_cols(branch) + (p->dirty ? 2 : 0) : 0;
    int avail = width - 1 - fixed - branch_cols;
    if (have_branch && avail < 8) { have_branch = false; avail = width - 1 - fixed; }
    if (avail < 1) avail = 1;
    fit_tail(p->project && *p->project ? p->project : ".", avail, path, sizeof(path));

    sb_role(&b, t, HOLA_COLOR_FRAME, false, "\xe2\x95\xad\xe2\x94\x80 ");
    sb_role(&b, t, HOLA_COLOR_BRAND, true, "\xe2\x97\x86 hola");
    sb_role(&b, t, HOLA_COLOR_FRAME, false, " \xe2\x94\x80 ");
    sb_role(&b, t, HOLA_COLOR_PATH, false, path);
    if (have_branch) {
        sb_role(&b, t, HOLA_COLOR_FRAME, false, " \xe2\x94\x80 ");
        sb_role(&b, t, HOLA_COLOR_GIT, false, branch);
        if (p->dirty) { sb_plain(&b, " "); sb_role(&b, t, HOLA_COLOR_HI, true, "\xe2\x9c\xb1"); }
    }
    sb_plain(&b, "\n");

    bool first_turn_done = p->last_turn_ms >= 0;
    bool high = p->ctx_budget && (uint64_t)p->ctx_used * 100 >= (uint64_t)p->ctx_budget * 85;

    char model[96];
    fit_head(p->model && *p->model ? p->model : "default", width > 24 ? width - 8 : 16, model, sizeof(model));

    char ctx_txt[96] = "", note_txt[96] = "", turn_txt[48] = "", tools_txt[48] = "", status_txt[48] = "", sess_txt[160] = "";
    bool want_meter = false;
    if (p->ctx_used > 0 || first_turn_done) {
        fmt_tokens(p->ctx_used, tok_a, sizeof(tok_a));
        if (p->ctx_budget) {
            fmt_tokens(p->ctx_budget, tok_b, sizeof(tok_b));
            snprintf(ctx_txt, sizeof(ctx_txt), " \xc2\xb7 ctx ######## %s/%s", tok_a, tok_b);
            want_meter = true;
        } else {
            snprintf(ctx_txt, sizeof(ctx_txt), " \xc2\xb7 ctx %s", tok_a);
        }
    } else if (p->note && *p->note) {
        snprintf(note_txt, sizeof(note_txt), " \xc2\xb7 %s", p->note);
    }
    if (first_turn_done) {
        hola_theme_fmt_duration_ms((unsigned long)p->last_turn_ms, dur, sizeof(dur));
        snprintf(turn_txt, sizeof(turn_txt), " \xc2\xb7 last turn %s", dur);
        if (p->last_tool_calls > 0)
            snprintf(tools_txt, sizeof(tools_txt), " \xc2\xb7 %d tool call%s", p->last_tool_calls, p->last_tool_calls == 1 ? "" : "s");
    }
    if (p->last_status && *p->last_status) snprintf(status_txt, sizeof(status_txt), " \xc2\xb7 %s", p->last_status);
    if (p->sess_in + p->sess_out > 0) {
        char ti[24], to[24], tw[24];
        fmt_tokens(p->sess_in, ti, sizeof(ti));
        fmt_tokens(p->sess_out, to, sizeof(to));
        int n = snprintf(sess_txt, sizeof(sess_txt), " \xc2\xb7 session \xe2\x86\x91%s \xe2\x86\x93%s", ti, to);
        if (p->sess_workers > 0 && n > 0 && (size_t)n < sizeof(sess_txt)) {
            fmt_tokens(p->sess_workers, tw, sizeof(tw));
            n += snprintf(sess_txt + n, sizeof(sess_txt) - (size_t)n, " (+%s workers)", tw);
        }

        if (n > 0 && (size_t)n < sizeof(sess_txt) && p->sess_in > 0 && (p->cache_reported || p->sess_cached > 0)) {
            unsigned long pct = cache_pct(p->sess_cached, p->sess_in);
            n += snprintf(sess_txt + n, sizeof(sess_txt) - (size_t)n, " \xc2\xb7 cache %lu%%", pct);
            if (p->last_in > 0 && (size_t)n < sizeof(sess_txt))
                snprintf(sess_txt + n, sizeof(sess_txt) - (size_t)n, " (last %lu%%)", cache_pct(p->last_cached, p->last_in));
        }
    }

    int ctx_cols = (int)utf8_cols(ctx_txt);
    int used_cols = 3 + (int)utf8_cols(model);
    bool in_ctx = false, in_note = false, in_turn = false, in_tools = false, in_status = false, in_sess = false;
    int room = width - 1;
    if (ctx_txt[0] && used_cols + ctx_cols <= room)                 { in_ctx = true;    used_cols += ctx_cols; }
    if (note_txt[0] && used_cols + (int)utf8_cols(note_txt) <= room) { in_note = true;   used_cols += (int)utf8_cols(note_txt); }
    if (status_txt[0] && used_cols + (int)utf8_cols(status_txt) <= room) { in_status = true; used_cols += (int)utf8_cols(status_txt); }
    if (sess_txt[0] && used_cols + (int)utf8_cols(sess_txt) <= room) { in_sess = true;   used_cols += (int)utf8_cols(sess_txt); }
    if (turn_txt[0] && used_cols + (int)utf8_cols(turn_txt) <= room) { in_turn = true;   used_cols += (int)utf8_cols(turn_txt); }
    if (tools_txt[0] && used_cols + (int)utf8_cols(tools_txt) <= room) { in_tools = true; used_cols += (int)utf8_cols(tools_txt); }

    sb_role(&b, t, HOLA_COLOR_FRAME, false, "\xe2\x94\x82");
    sb_plain(&b, "  ");
    sb_role(&b, t, HOLA_COLOR_DIM, false, model);
    if (in_ctx) {
        sb_role(&b, t, HOLA_COLOR_DIM, false, " \xc2\xb7 ctx ");
        if (want_meter) {
            meter(&b, t, p->ctx_used, p->ctx_budget, high);
            snprintf(tmp, sizeof(tmp), " %s/%s", tok_a, tok_b);
        } else {
            snprintf(tmp, sizeof(tmp), "%s", tok_a);
        }
        sb_role(&b, t, high ? HOLA_COLOR_ERR : HOLA_COLOR_DIM, false, tmp);
    }
    if (in_note) sb_role(&b, t, HOLA_COLOR_DIM, false, note_txt);
    if (in_turn) sb_role(&b, t, HOLA_COLOR_DIM, false, turn_txt);
    if (in_tools) sb_role(&b, t, HOLA_COLOR_DIM, false, tools_txt);
    if (in_sess) sb_role(&b, t, HOLA_COLOR_DIM, false, sess_txt);
    if (in_status) sb_role(&b, t, HOLA_COLOR_ERR, false, status_txt);
    sb_plain(&b, "\n");

    sb_role(&b, t, HOLA_COLOR_FRAME, false, "\xe2\x95\xb0\xe2\x94\x80");
    sb_role(&b, t, p->last_status && *p->last_status ? HOLA_COLOR_ERR : HOLA_COLOR_BRAND, true, "\xe2\x9d\xaf");
    sb_plain(&b, " ");
    return b.len;
}

size_t hola_theme_prompt_line(const hola_theme_t *t, bool failed, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = '\0';
    sb_t b = { out, cap, 0, 0 };
    sb_role(&b, t, HOLA_COLOR_FRAME, false, "\xe2\x95\xb0\xe2\x94\x80");
    sb_role(&b, t, failed ? HOLA_COLOR_ERR : HOLA_COLOR_BRAND, true, "\xe2\x9d\xaf");
    sb_plain(&b, " ");
    return b.len;
}
