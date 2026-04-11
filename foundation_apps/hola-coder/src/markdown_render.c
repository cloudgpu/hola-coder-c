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

#include "markdown_render.h"
#include "hola/strbuf.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define R(name) HOLA_COLOR_##name

static void buf_rep(hola_sb_t *b, const char *s, int times) { for (int i = 0; i < times; i++) hola_sb_add(b, s); }

static char *xstrndup(const char *s, size_t n) {
    char *p = malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static uint32_t utf8_next(const char **pp) {
    const unsigned char *p = (const unsigned char *)*pp;
    uint32_t cp; int extra;
    if (p[0] < 0x80) { cp = p[0]; extra = 0; }
    else if ((p[0] & 0xE0) == 0xC0) { cp = p[0] & 0x1F; extra = 1; }
    else if ((p[0] & 0xF0) == 0xE0) { cp = p[0] & 0x0F; extra = 2; }
    else if ((p[0] & 0xF8) == 0xF0) { cp = p[0] & 0x07; extra = 3; }
    else { *pp += 1; return 0xFFFD; }
    for (int i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) { *pp += i; return 0xFFFD; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *pp += extra + 1;
    return cp;
}

static int cp_cols(uint32_t cp) {
    if (cp == 0) return 0;
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        (cp >= 0x1AB0 && cp <= 0x1AFF) || cp == 0x2060 || cp == 0xFEFF) return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) || (cp >= 0x1F900 && cp <= 0x1F9FF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD)) return 2;
    return 1;
}

static int str_cols(const char *s, size_t n) {
    int c = 0;
    const char *p = s, *end = s + n;
    while (p < end) c += cp_cols(utf8_next(&p));
    return c;
}

#define MAX_ROWS 200
#define MAX_COLS 16
#define MAX_LIST_DEPTH 8

typedef enum { LK_PLAIN, LK_C, LK_HASH, LK_SQL, LK_JSON, LK_DIFF } lang_kind_t;

struct hola_md {
    hola_md_options_t o;
    hola_sb_t partial;
    hola_sb_t out;
    bool emitted;
    bool label_done;
    bool pending_blank;
    unsigned words;

    bool in_fence;
    char fence_ch;
    int fence_len;
    lang_kind_t lang;

    char *hold;
    bool in_table;
    char *rows[MAX_ROWS];
    int nrows;
    int aligns[MAX_COLS];
    int ncols;

    bool list_active;
    int list_hang;
    int indents[MAX_LIST_DEPTH];
    int list_depth;
};

hola_md_t *hola_md_new(const hola_md_options_t *options) {
    hola_md_t *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->o = *options;
    if (m->o.width < 20) m->o.width = 20;
    return m;
}

static void clear_table_rows(hola_md_t *m) {
    for (int i = 0; i < m->nrows; i++) { free(m->rows[i]); m->rows[i] = NULL; }
    m->nrows = 0;
}

void hola_md_free(hola_md_t *m) {
    if (!m) return;
    free(m->partial.data); free(m->out.data); free(m->hold);
    clear_table_rows(m);
    free(m);
}

unsigned hola_md_words(const hola_md_t *m) { return m ? m->words : 0; }

#define F_BOLD   1u
#define F_ITALIC 2u
#define F_STRIKE 4u
#define F_CODE   8u
#define F_LINK   16u
#define F_DIM    32u

static bool color_on(const hola_md_t *m) { return m->o.theme.depth != HOLA_DEPTH_NONE; }
static bool bg_on(const hola_md_t *m) { return m->o.theme.depth == HOLA_DEPTH_TRUE || m->o.theme.depth == HOLA_DEPTH_256; }

static void role_seq(const hola_md_t *m, hola_color_t role, bool bold, hola_sb_t *b) {
    char s[48];
    if (hola_theme_sgr(&m->o.theme, role, bold, s, sizeof(s))) hola_sb_add(b, s);
}

static void style_seq(const hola_md_t *m, unsigned f, int base_role, hola_sb_t *b) {
    if (!color_on(m)) return;
    char attrs[24] = ""; size_t n = 0;
    if (f & F_BOLD)   n += (size_t)snprintf(attrs + n, sizeof(attrs) - n, "%s1", n ? ";" : "");
    if (f & F_DIM)    n += (size_t)snprintf(attrs + n, sizeof(attrs) - n, "%s2", n ? ";" : "");
    if (f & F_ITALIC) n += (size_t)snprintf(attrs + n, sizeof(attrs) - n, "%s3", n ? ";" : "");
    if (f & F_LINK)   n += (size_t)snprintf(attrs + n, sizeof(attrs) - n, "%s4", n ? ";" : "");
    if (f & F_STRIKE) n += (size_t)snprintf(attrs + n, sizeof(attrs) - n, "%s9", n ? ";" : "");
    int fg = -1;
    if (f & F_CODE) fg = R(HI);
    else if (f & F_LINK) fg = R(BRAND);
    else if (f & F_BOLD) fg = R(HI);
    else if (base_role >= 0) fg = base_role;
    if (!n && fg < 0 && !(f & F_CODE)) return;
    if (n) { hola_sb_add(b, "\033["); hola_sb_add(b, attrs); hola_sb_addn(b, "m", 1); }
    if (fg >= 0) role_seq(m, (hola_color_t)fg, false, b);
    if ((f & F_CODE) && bg_on(m)) role_seq(m, R(INLINE_BG), false, b);
}

static void reset_seq(const hola_md_t *m, hola_sb_t *b) { if (color_on(m)) hola_sb_add(b, "\033[0m"); }

static void put_role(const hola_md_t *m, hola_sb_t *b, hola_color_t role, bool bold, const char *text) {
    char s[48];
    size_t n = hola_theme_sgr(&m->o.theme, role, bold, s, sizeof(s));
    if (n) hola_sb_add(b, s);
    hola_sb_add(b, text);
    if (n) reset_seq(m, b);
}

typedef struct { char *t; unsigned f; char *url; } seg_t;
typedef struct { seg_t *v; size_t n, cap; } segs_t;

static void segs_push(segs_t *s, const char *t, size_t n, unsigned f, const char *url) {
    if (n == 0) return;
    if (s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 16;
        seg_t *nv = realloc(s->v, cap * sizeof(seg_t));
        if (!nv) return;
        s->v = nv; s->cap = cap;
    }
    s->v[s->n].t = xstrndup(t, n);
    s->v[s->n].f = f;
    s->v[s->n].url = url ? strdup(url) : NULL;
    s->n++;
}
static void segs_free(segs_t *s) {
    for (size_t i = 0; i < s->n; i++) { free(s->v[i].t); free(s->v[i].url); }
    free(s->v);
    memset(s, 0, sizeof(*s));
}

static bool is_punct(char c) { return c && strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", c) != NULL; }
static bool is_alnum_c(char c) { return isalnum((unsigned char)c) || ((unsigned char)c >= 0x80); }

static bool find_closer(const char *s, size_t n, size_t from, char ch, int r) {
    for (size_t j = from; j < n; j++) {
        if (s[j] == '\\') { j++; continue; }
        if (s[j] == '`') { size_t k = j; while (k < n && s[k] == '`') k++; size_t run = k - j;
            size_t q = k; bool found = false;
            while (q < n) { if (s[q] == '`') { size_t e = q; while (e < n && s[e] == '`') e++; if (e - q == run) { j = e - 1; found = true; break; } q = e; } else q++; }
            if (!found) j = k - 1;
            continue; }
        if (s[j] == ch) {
            size_t k = j; while (k < n && s[k] == ch) k++;
            int run = (int)(k - j);
            bool prev_ok = j > from && !isspace((unsigned char)s[j - 1]);
            bool next_ok = !(ch == '_' && k < n && is_alnum_c(s[k]));
            if (run >= r && prev_ok && next_ok) return true;
            j = k - 1;
        }
    }
    return false;
}

static void inline_parse(const char *s, size_t n, unsigned flags, const char *url, segs_t *out, int depth) {
    hola_sb_t cur = {0};
    #define FLUSH() do { if (cur.len) { segs_push(out, cur.data, cur.len, flags, url); cur.len = 0; if (cur.data) cur.data[0] = '\0'; } } while (0)
    size_t i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '\\' && i + 1 < n && is_punct(s[i + 1])) { hola_sb_addn(&cur, &(s[i + 1]), 1); i += 2; continue; }
        if (c == '`') {
            size_t k = i; while (k < n && s[k] == '`') k++;
            size_t run = k - i, q = k; bool found = false; size_t end = 0;
            while (q < n) {
                if (s[q] == '`') { size_t e = q; while (e < n && s[e] == '`') e++; if (e - q == run) { found = true; end = q; break; } q = e; }
                else q++;
            }
            if (found) {
                FLUSH();
                const char *cs = s + k; size_t cn = end - k;
                if (cn >= 2 && cs[0] == ' ' && cs[cn - 1] == ' ') { cs++; cn -= 2; }
                segs_push(out, cs, cn, flags | F_CODE, url);
                i = end + run; continue;
            }
            hola_sb_addn(&cur, s + i, run); i = k; continue;
        }
        if ((c == '[' || (c == '!' && i + 1 < n && s[i + 1] == '[')) && depth < 3) {
            bool image = c == '!';
            size_t lb = i + (image ? 1 : 0), depthb = 0, j = lb;
            for (; j < n; j++) { if (s[j] == '\\') { j++; continue; } if (s[j] == '[') depthb++; else if (s[j] == ']') { if (--depthb == 0) break; } }
            if (j < n && j + 1 < n && s[j + 1] == '(') {
                size_t pstart = j + 2, p = pstart; int dp = 1;
                for (; p < n; p++) { if (s[p] == '(') dp++; else if (s[p] == ')') { if (--dp == 0) break; } }
                if (p < n) {
                    FLUSH();
                    size_t ul = p - pstart; const char *us = s + pstart;
                    while (ul && isspace((unsigned char)*us)) { us++; ul--; }
                    size_t sp = 0; while (sp < ul && !isspace((unsigned char)us[sp])) sp++;
                    char *u = xstrndup(us, sp);
                    if (image) {
                        hola_sb_t alt = {0}; hola_sb_add(&alt, "[image: "); hola_sb_addn(&alt, s + lb + 1, j - lb - 1); hola_sb_addn(&alt, "]", 1);
                        segs_push(out, alt.data, alt.len, flags | F_ITALIC | F_DIM, NULL); free(alt.data);
                    } else {
                        inline_parse(s + lb + 1, j - lb - 1, flags | F_LINK, u, out, depth + 1);
                    }
                    free(u);
                    i = p + 1; continue;
                }
            }
        }
        if (c == '<' && i + 1 < n) {
            size_t e = i + 1; while (e < n && s[e] != '>' && !isspace((unsigned char)s[e])) e++;
            if (e < n && s[e] == '>' && e - i > 4 && (strncmp(s + i + 1, "http://", 7) == 0 || strncmp(s + i + 1, "https://", 8) == 0 || strncmp(s + i + 1, "mailto:", 7) == 0)) {
                FLUSH();
                char *u = xstrndup(s + i + 1, e - i - 1);
                segs_push(out, u, strlen(u), flags | F_LINK, u); free(u);
                i = e + 1; continue;
            }
        }
        if (c == 'h' && (i == 0 || isspace((unsigned char)s[i - 1]) || s[i - 1] == '(') &&
            (strncmp(s + i, "http://", 7) == 0 || strncmp(s + i, "https://", 8) == 0)) {
            size_t e = i; while (e < n && !isspace((unsigned char)s[e]) && s[e] != '<') e++;
            while (e > i && strchr(".,;:!?)]}'\"", s[e - 1])) e--;
            if (e > i + 8) {
                FLUSH();
                char *u = xstrndup(s + i, e - i);
                segs_push(out, u, strlen(u), flags | F_LINK, u); free(u);
                i = e; continue;
            }
        }
        if (c == '*' || c == '_' || c == '~') {
            size_t k = i; while (k < n && s[k] == c) k++;
            int run = (int)(k - i);
            unsigned bit = 0; int use = 0;
            if (c == '~') { if (run >= 2) { bit = F_STRIKE; use = 2; } }
            else if (run == 1) { bit = F_ITALIC; use = 1; }
            else if (run == 2) { bit = F_BOLD; use = 2; }
            else if (run == 3) { bit = F_BOLD | F_ITALIC; use = 3; }
            if (use) {
                bool closing = (flags & bit) == bit;
                bool prev_space = i == 0 || isspace((unsigned char)s[i - 1]);
                bool next_space = k >= n || isspace((unsigned char)s[k]);
                bool ok;
                if (closing) ok = !prev_space && !(c == '_' && k < n && is_alnum_c(s[k]));
                else ok = !next_space && !(c == '_' && i > 0 && is_alnum_c(s[i - 1])) && find_closer(s, n, k, c, use);
                if (ok) { FLUSH(); flags = closing ? (flags & ~bit) : (flags | bit); i += (size_t)use; continue; }
            }
            hola_sb_addn(&cur, s + i, (size_t)run); i = k; continue;
        }
        hola_sb_addn(&cur, &(c), 1); i++;
    }
    FLUSH();
    free(cur.data);
    #undef FLUSH
}

typedef struct { char *t; unsigned f; const char *url; int cols; bool space; bool brk;   } tok_t;
typedef struct { tok_t *v; size_t n, cap; } toks_t;

static void toks_push(toks_t *a, const char *t, size_t n, unsigned f, const char *url, bool space) {
    if (a->n == a->cap) {
        size_t cap = a->cap ? a->cap * 2 : 32;
        tok_t *nv = realloc(a->v, cap * sizeof(tok_t));
        if (!nv) return;
        a->v = nv; a->cap = cap;
    }
    tok_t *k = &a->v[a->n++];
    k->t = xstrndup(t, n); k->f = f; k->url = url; k->space = space; k->brk = false;
    k->cols = str_cols(t, n);
}
static void toks_free(toks_t *a) { for (size_t i = 0; i < a->n; i++) free(a->v[i].t); free(a->v); memset(a, 0, sizeof(*a)); }

static bool url_clickable(const char *u) {
    return u && (strncmp(u, "http://", 7) == 0 || strncmp(u, "https://", 8) == 0 || strncmp(u, "mailto:", 7) == 0 || strncmp(u, "file://", 7) == 0);
}

static void tokenize(const hola_md_t *m, const segs_t *segs, toks_t *out) {
    const char *group = NULL; const seg_t *last_of_group = NULL;
    for (size_t i = 0; i <= segs->n; i++) {
        const seg_t *sg = i < segs->n ? &segs->v[i] : NULL;
        const char *u = sg ? sg->url : NULL;
        if (group && (!sg || !u || strcmp(u, group) != 0)) {
            const seg_t *ls = last_of_group;
            bool clickable = m->o.hyperlinks && color_on(m) && url_clickable(group);
            bool same_as_text = ls && ls->t && (strcmp(ls->t, group) == 0);
            if (clickable) { if (!same_as_text) { toks_push(out, " ", 1, ls->f, group, true); toks_push(out, "\xe2\x86\x97", 3, ls->f, group, false); } }
            else if (!same_as_text) {
                char tmp[1024]; snprintf(tmp, sizeof(tmp), "(%s)", group);
                toks_push(out, " ", 1, F_DIM, NULL, true);
                toks_push(out, tmp, strlen(tmp), F_DIM, NULL, false);
            }
            group = NULL;
        }
        if (!sg) break;
        if (u && !group) group = u;
        if (u) last_of_group = sg;
        if (sg->f & F_CODE) {
            if (color_on(m)) toks_push(out, sg->t, strlen(sg->t), sg->f, sg->url, false);
            else { hola_sb_t b = {0}; hola_sb_addn(&b, "`", 1); hola_sb_add(&b, sg->t); hola_sb_addn(&b, "`", 1); toks_push(out, b.data, b.len, sg->f, sg->url, false); free(b.data); }
            continue;
        }
        const char *p = sg->t;
        while (*p) {
            if (*p == ' ' || *p == '\t') { while (*p == ' ' || *p == '\t') p++; toks_push(out, " ", 1, sg->f, sg->url, true); }
            else { const char *q = p; while (*q && *q != ' ' && *q != '\t') q++; toks_push(out, p, (size_t)(q - p), sg->f, sg->url, false); p = q; }
        }
    }
}

static void split_long(toks_t *a, int width) {
    toks_t b = {0};
    for (size_t i = 0; i < a->n; i++) {
        tok_t *k = &a->v[i];
        if (k->space || k->cols <= width) { toks_push(&b, k->t, strlen(k->t), k->f, k->url, k->space); continue; }
        const char *p = k->t;
        while (*p) {
            const char *q = p; int c = 0;
            while (*q) { const char *nx = q; uint32_t cp = utf8_next(&nx); int w = cp_cols(cp); if (c + w > width && q != p) break; c += w; q = nx; }
            toks_push(&b, p, (size_t)(q - p), k->f, k->url, false);
            if (p != k->t) b.v[b.n - 1].brk = true;
            p = q;
        }
    }
    toks_free(a);
    *a = b;
}

typedef struct { size_t from, to; } range_t;

static size_t unit_end(const toks_t *a, size_t i, int width, int *cols) {
    size_t j = i; int c = 0;
    while (j < a->n && !a->v[j].space && (j == i || !a->v[j].brk)) { c += a->v[j].cols; j++; }
    if (c > width && j > i + 1) { j = i + 1; c = a->v[i].cols; }
    *cols = c;
    return j;
}

static int wrap_tokens(const toks_t *a, int width, range_t *lines, int max_lines) {
    int nl = 0; size_t start = 0; int w = 0; size_t i = 0;
    while (i < a->n) {
        if (a->v[i].space) {
            if (w == 0) { i++; start = i; continue; }
            if (i + 1 >= a->n || a->v[i + 1].space) { i++; continue; }
            int ucols; unit_end(a, i + 1, width, &ucols);
            if (w + a->v[i].cols + ucols > width) {
                if (nl < max_lines) { lines[nl].from = start; lines[nl].to = i; nl++; }
                i++; start = i; w = 0; continue;
            }
            w += a->v[i].cols; i++; continue;
        }
        int ucols; size_t j = unit_end(a, i, width, &ucols);
        if (w > 0 && w + ucols > width) {
            if (nl < max_lines) { lines[nl].from = start; lines[nl].to = i; nl++; }
            start = i; w = 0;
        }
        w += ucols; i = j;
    }
    size_t end = a->n;
    while (end > start && a->v[end - 1].space) end--;
    if (end > start || nl == 0) { if (nl < max_lines) { lines[nl].from = start; lines[nl].to = end; nl++; } }
    return nl;
}

static int range_cols(const toks_t *a, range_t r) { int c = 0; for (size_t i = r.from; i < r.to; i++) c += a->v[i].cols; return c; }

static void render_range(const hola_md_t *m, const toks_t *a, range_t r, int base_role, unsigned base_flags, hola_sb_t *out) {
    unsigned cur_f = 0xFFFFFFFFu; const char *open_url = NULL;
    for (size_t i = r.from; i < r.to; i++) {
        const tok_t *k = &a->v[i];
        unsigned f = k->f | base_flags;
        if (f != cur_f) { if (cur_f != 0xFFFFFFFFu) reset_seq(m, out); style_seq(m, f, base_role, out); cur_f = f; }
        if (m->o.hyperlinks && color_on(m) && k->url && url_clickable(k->url)) {
            if (open_url != k->url) { if (open_url) hola_sb_add(out, "\033]8;;\033\\"); hola_sb_add(out, "\033]8;;"); hola_sb_add(out, k->url); hola_sb_add(out, "\033\\"); open_url = k->url; }
        } else if (open_url) { hola_sb_add(out, "\033]8;;\033\\"); open_url = NULL; }
        hola_sb_add(out, k->t);
    }
    if (open_url) hola_sb_add(out, "\033]8;;\033\\");
    reset_seq(m, out);
}

static bool put_label(hola_md_t *m) {
    if (!m->o.label || m->label_done) return false;
    m->label_done = true;
    put_role(m, &m->out, R(BRAND), true, "answer");
    hola_sb_addn(&m->out, " ", 1);
    int rule = (m->o.width < 60 ? m->o.width : 60) - 7;
    if (color_on(m)) { char s[48]; if (hola_theme_sgr(&m->o.theme, R(FRAME), false, s, sizeof(s))) hola_sb_add(&m->out, s); }
    buf_rep(&m->out, "\xe2\x94\x80", rule > 0 ? rule : 1);
    reset_seq(m, &m->out);
    hola_sb_addn(&m->out, "\n", 1);
    m->emitted = true;
    return true;
}

static void begin_line(hola_md_t *m) {
    bool labelled = put_label(m);
    if (m->pending_blank && m->emitted && !labelled) hola_sb_addn(&m->out, "\n", 1);
    m->pending_blank = false;
    m->emitted = true;
}

static void end_line(hola_md_t *m) { hola_sb_addn(&m->out, "\n", 1); }

static void count_words(hola_md_t *m, const char *s) {
    bool in = false, has = false;
    for (; *s; s++) {
        if (isspace((unsigned char)*s)) { if (in && has) m->words++; in = false; has = false; }
        else { in = true; if (isalnum((unsigned char)*s) || (unsigned char)*s >= 0x80) has = true; }
    }
    if (in && has) m->words++;
}

static void emit_inline(hola_md_t *m, const char *first, int first_cols, const char *rest, int rest_cols, const char *text,
                        int base_role, unsigned base_flags, int *max_cols_out) {
    segs_t segs = {0}; toks_t toks = {0};
    inline_parse(text, strlen(text), 0, NULL, &segs, 0);
    tokenize(m, &segs, &toks);
    int width = m->o.width - (first_cols > rest_cols ? first_cols : rest_cols);
    if (width < 8) width = 8;
    split_long(&toks, width);
    range_t lines[256];
    int nl = wrap_tokens(&toks, width, lines, 256);
    int maxc = 0;
    for (int i = 0; i < nl; i++) {
        begin_line(m);
        hola_sb_add(&m->out, i == 0 ? first : rest);
        render_range(m, &toks, lines[i], base_role, base_flags, &m->out);
        end_line(m);
        int c = range_cols(&toks, lines[i]);
        if (c > maxc) maxc = c;
    }
    if (max_cols_out) *max_cols_out = maxc;
    toks_free(&toks); segs_free(&segs);
}

static lang_kind_t lang_of(const char *name) {
    static const struct { const char *n; lang_kind_t k; } t[] = {
        {"c", LK_C}, {"h", LK_C}, {"cpp", LK_C}, {"cc", LK_C}, {"hpp", LK_C}, {"c++", LK_C}, {"java", LK_C}, {"go", LK_C}, {"rust", LK_C},
        {"rs", LK_C}, {"cs", LK_C}, {"csharp", LK_C}, {"swift", LK_C}, {"kotlin", LK_C}, {"js", LK_C}, {"jsx", LK_C}, {"ts", LK_C},
        {"tsx", LK_C}, {"mjs", LK_C}, {"javascript", LK_C}, {"typescript", LK_C}, {"php", LK_C},
        {"py", LK_HASH}, {"python", LK_HASH}, {"rb", LK_HASH}, {"ruby", LK_HASH}, {"sh", LK_HASH}, {"bash", LK_HASH}, {"zsh", LK_HASH},
        {"shell", LK_HASH}, {"console", LK_HASH}, {"yaml", LK_HASH}, {"yml", LK_HASH}, {"toml", LK_HASH}, {"make", LK_HASH}, {"makefile", LK_HASH},
        {"dockerfile", LK_HASH}, {"sql", LK_SQL}, {"json", LK_JSON}, {"jsonc", LK_JSON}, {"diff", LK_DIFF}, {"patch", LK_DIFF},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (strcasecmp(name, t[i].n) == 0) return t[i].k;
    return LK_PLAIN;
}

static bool is_keyword(const char *w, size_t n) {
    static const char *kw[] = {
        "if", "else", "elif", "for", "while", "do", "switch", "case", "break", "continue", "return", "def", "class", "struct", "enum",
        "typedef", "union", "static", "const", "let", "var", "fn", "func", "function", "import", "from", "export", "package", "use", "pub",
        "impl", "trait", "interface", "extends", "implements", "new", "delete", "try", "catch", "except", "finally", "throw", "raise",
        "with", "as", "in", "is", "not", "and", "or", "async", "await", "yield", "void", "int", "char", "long", "short", "unsigned",
        "signed", "float", "double", "bool", "true", "false", "null", "nil", "None", "True", "False", "self", "this", "sizeof", "public",
        "private", "protected", "include", "define", "then", "fi", "done", "esac", "select", "where", "match", "mut", "type", "default",
        "goto", "inline", "extern", "volatile", "register", "namespace", "using", "lambda", "pass", "del", "global", "echo", "exit",
        "SELECT", "FROM", "WHERE", "INSERT", "UPDATE", "DELETE", "JOIN", "ON", "GROUP", "ORDER", "BY", "LIMIT", "AND", "OR", "NOT", "NULL", "AS",
    };
    for (size_t i = 0; i < sizeof(kw) / sizeof(kw[0]); i++) if (strlen(kw[i]) == n && strncmp(kw[i], w, n) == 0) return true;
    return false;
}

static void fg_plain(const hola_md_t *m, hola_sb_t *b) { if (color_on(m)) hola_sb_add(b, "\033[22;23;39m"); }
static void fg_role(const hola_md_t *m, hola_sb_t *b, hola_color_t role, bool bold, bool italic) {
    if (!color_on(m)) return;
    hola_sb_add(b, "\033[22;23;39m");
    if (italic) hola_sb_add(b, "\033[3m");
    role_seq(m, role, bold, b);
}

static void highlight_line(const hola_md_t *m, lang_kind_t lang, const char *s, hola_sb_t *b) {
    size_t n = strlen(s), i = 0;
    while (i < n) {
        char c = s[i];
        bool hash_cmt = lang == LK_HASH && c == '#' && (i == 0 || isspace((unsigned char)s[i - 1]));
        bool slash_cmt = (lang == LK_C || lang == LK_JSON) && c == '/' && i + 1 < n && s[i + 1] == '/';
        bool sql_cmt = lang == LK_SQL && c == '-' && i + 1 < n && s[i + 1] == '-';
        if (hash_cmt || slash_cmt || sql_cmt) { fg_role(m, b, R(DIM), false, true); hola_sb_add(b, s + i); fg_plain(m, b); return; }
        if (lang == LK_C && c == '/' && i + 1 < n && s[i + 1] == '*') {
            const char *e = strstr(s + i + 2, "*/"); size_t len = e ? (size_t)(e - (s + i)) + 2 : n - i;
            fg_role(m, b, R(DIM), false, true); hola_sb_addn(b, s + i, len); fg_plain(m, b); i += len; continue;
        }
        if (c == '"' || (c == '\'' && lang != LK_PLAIN) || (c == '`' && lang == LK_C)) {
            size_t j = i + 1;
            while (j < n && s[j] != c) { if (s[j] == '\\' && j + 1 < n) j++; j++; }
            if (j < n || c == '"') {
                size_t len = (j < n ? j + 1 : n) - i;
                bool key = false;
                if (lang == LK_JSON) { size_t q = i + len; while (q < n && s[q] == ' ') q++; key = q < n && s[q] == ':'; }
                fg_role(m, b, key ? R(BRAND) : R(GIT), false, false);
                hola_sb_addn(b, s + i, len); fg_plain(m, b); i += len; continue;
            }
        }
        if (isdigit((unsigned char)c) && (i == 0 || (!isalnum((unsigned char)s[i - 1]) && s[i - 1] != '_'))) {
            size_t j = i; while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '.' || s[j] == '_')) j++;
            fg_role(m, b, R(GIT), false, false); hola_sb_addn(b, s + i, j - i); fg_plain(m, b); i = j; continue;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            size_t j = i; while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            bool shell_var = i > 0 && s[i - 1] == '$';
            size_t len = j - i;
            if (!shell_var && is_keyword(s + i, len)) { fg_role(m, b, R(HI), true, false); hola_sb_addn(b, s + i, len); fg_plain(m, b); }
            else if (!shell_var && ((len > 2 && s[j - 2] == '_' && s[j - 1] == 't') || (isupper((unsigned char)s[i]) && len > 1 && islower((unsigned char)s[i + 1])))) {
                fg_role(m, b, R(BRAND), false, false); hola_sb_addn(b, s + i, len); fg_plain(m, b);
            } else hola_sb_addn(b, s + i, len);
            i = j; continue;
        }
        hola_sb_addn(b, &(c), 1); i++;
    }
}

static void emit_code_line(hola_md_t *m, const char *line) {
    int width = m->o.width;

    hola_sb_t exp = {0};
    for (const char *p = line; *p; p++) { if (*p == '\t') hola_sb_add(&exp, "    "); else hola_sb_addn(&exp, &(*p), 1); }
    const char *text = exp.data ? exp.data : "";
    int cols = str_cols(text, strlen(text));
    begin_line(m);
    if (bg_on(m)) {
        role_seq(m, R(CODE_BG), false, &m->out);
        hola_sb_addn(&m->out, " ", 1);
        if (m->lang == LK_DIFF) {
            if (text[0] == '+' && strncmp(text, "+++", 3) != 0) fg_role(m, &m->out, R(HI), true, false);
            else if (text[0] == '-' && strncmp(text, "---", 3) != 0) fg_role(m, &m->out, R(ERR), false, false);
            else if (text[0] == '@' || strncmp(text, "+++", 3) == 0 || strncmp(text, "---", 3) == 0 || strncmp(text, "diff ", 5) == 0 || strncmp(text, "index ", 6) == 0)
                fg_role(m, &m->out, R(DIM), false, false);
            hola_sb_add(&m->out, text);
        } else highlight_line(m, m->lang, text, &m->out);
        if (cols + 2 <= width) buf_rep(&m->out, " ", width - cols - 1);
        reset_seq(m, &m->out);
    } else {
        put_role(m, &m->out, R(FRAME), false, "\xe2\x96\x8f");
        hola_sb_addn(&m->out, " ", 1);
        if (m->lang == LK_DIFF && color_on(m)) {
            if (text[0] == '+' && strncmp(text, "+++", 3) != 0) fg_role(m, &m->out, R(HI), true, false);
            else if (text[0] == '-' && strncmp(text, "---", 3) != 0) fg_role(m, &m->out, R(ERR), false, false);
            hola_sb_add(&m->out, text);
            reset_seq(m, &m->out);
        } else if (color_on(m)) { highlight_line(m, m->lang, text, &m->out); reset_seq(m, &m->out); }
        else hola_sb_add(&m->out, text);
    }
    end_line(m);
    free(exp.data);
}

static void emit_code_header(hola_md_t *m, const char *lang) {
    if (!lang || !*lang) return;
    begin_line(m);
    int cols = str_cols(lang, strlen(lang));
    if (bg_on(m)) {
        role_seq(m, R(CODE_BG), false, &m->out);
        char s[48]; if (hola_theme_sgr(&m->o.theme, R(DIM), false, s, sizeof(s))) hola_sb_add(&m->out, s);
        hola_sb_addn(&m->out, " ", 1); hola_sb_add(&m->out, lang);
        if (cols + 1 < m->o.width) buf_rep(&m->out, " ", m->o.width - cols - 1);
        reset_seq(m, &m->out);
    } else {
        put_role(m, &m->out, R(FRAME), false, "\xe2\x96\x8f");
        hola_sb_addn(&m->out, " ", 1);
        put_role(m, &m->out, R(DIM), false, lang);
    }
    end_line(m);
}

static int split_cells(const char *line, char **cells, int max) {
    int n = 0;
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '|') p++;
    const char *start = p;
    hola_sb_t cur = {0};
    for (;; p++) {
        if (*p == '\\' && p[1] == '|') { hola_sb_addn(&cur, "|", 1); p++; continue; }
        if (*p == '|' || *p == '\0') {
            bool last = *p == '\0';
            const char *a = cur.data ? cur.data : ""; size_t len = cur.len;
            while (len && isspace((unsigned char)*a)) { a++; len--; }
            while (len && isspace((unsigned char)a[len - 1])) len--;
            if (!(last && len == 0 && n > 0)) { if (n < max) cells[n++] = xstrndup(a, len); }
            cur.len = 0; if (cur.data) cur.data[0] = '\0';
            if (last) break;
            start = p + 1;
            continue;
        }
        hola_sb_addn(&cur, &(*p), 1);
    }
    (void)start;
    free(cur.data);
    return n;
}

static bool is_separator_row(const char *line, int *aligns, int *ncols) {
    char *cells[MAX_COLS]; int n = split_cells(line, cells, MAX_COLS);
    bool ok = n >= 1;
    for (int i = 0; i < n && ok; i++) {
        const char *c = cells[i]; size_t len = strlen(c);
        if (len < 1) { ok = false; break; }
        bool l = c[0] == ':', r = c[len - 1] == ':';
        size_t a = l ? 1 : 0, e = r ? len - 1 : len;
        if (e <= a) { ok = false; break; }
        for (size_t k = a; k < e; k++) if (c[k] != '-') { ok = false; break; }
        if (ok && aligns) aligns[i] = l && r ? 1 : (r ? 2 : 0);
    }
    for (int i = 0; i < n; i++) free(cells[i]);
    if (ok && ncols) *ncols = n;
    return ok;
}

static bool has_pipe(const char *line) {
    for (const char *p = line; *p; p++) { if (*p == '\\' && p[1]) { p++; continue; } if (*p == '|') return true; }
    return false;
}

typedef struct { toks_t toks; range_t lines[32]; int nl; int natural; char *raw; } cell_t;

static void table_border(hola_md_t *m, const int *cw, int ncols, const char *l, const char *mid, const char *r) {
    begin_line(m);
    if (color_on(m)) role_seq(m, R(FRAME), false, &m->out);
    hola_sb_add(&m->out, l);
    for (int i = 0; i < ncols; i++) { buf_rep(&m->out, "\xe2\x94\x80", cw[i] + 2); hola_sb_add(&m->out, i + 1 < ncols ? mid : r); }
    reset_seq(m, &m->out);
    end_line(m);
}

static void render_table(hola_md_t *m) {
    int ncols = m->ncols, nrows = m->nrows;
    if (ncols <= 0 || nrows <= 0) { clear_table_rows(m); m->in_table = false; return; }
    cell_t *cells = calloc((size_t)nrows * (size_t)ncols, sizeof(cell_t));
    segs_t segs;
    int cw[MAX_COLS] = {0};
    for (int r = 0; r < nrows; r++) {
        char *raw[MAX_COLS]; int n = split_cells(m->rows[r], raw, MAX_COLS);
        for (int c = 0; c < ncols; c++) {
            cell_t *ce = &cells[r * ncols + c];
            memset(&segs, 0, sizeof(segs));
            ce->raw = strdup(c < n ? raw[c] : "");
            inline_parse(c < n ? raw[c] : "", c < n ? strlen(raw[c]) : 0, 0, NULL, &segs, 0);
            tokenize(m, &segs, &ce->toks);
            segs_free(&segs);
            int nat = 0; for (size_t t = 0; t < ce->toks.n; t++) nat += ce->toks.v[t].cols;
            ce->natural = nat;
            if (nat > cw[c]) cw[c] = nat;
        }
        for (int i = 0; i < n; i++) free(raw[i]);
    }
    int borders = 3 * ncols + 1, total = borders;
    for (int c = 0; c < ncols; c++) total += cw[c];
    bool vertical = false;
    if (total > m->o.width) {
        int avail = m->o.width - borders;
        const int minw = 6;
        if (avail < ncols * minw) vertical = true;
        else {
            int mins[MAX_COLS], want = 0, have = 0;
            for (int c = 0; c < ncols; c++) { mins[c] = cw[c] < minw ? cw[c] : minw; have += mins[c]; want += cw[c] - mins[c]; }
            int spare = avail - have;
            for (int c = 0; c < ncols; c++) {
                int extra = want > 0 ? (int)((long)(cw[c] - mins[c]) * spare / want) : 0;
                cw[c] = mins[c] + extra;
            }
        }
    }
    if (!vertical) {
        for (int r = 0; r < nrows; r++) for (int c = 0; c < ncols; c++) {
            cell_t *ce = &cells[r * ncols + c];
            split_long(&ce->toks, cw[c] > 0 ? cw[c] : 1);
            ce->nl = wrap_tokens(&ce->toks, cw[c] > 0 ? cw[c] : 1, ce->lines, 32);
        }
        table_border(m, cw, ncols, "\xe2\x94\x8c", "\xe2\x94\xac", "\xe2\x94\x90");
        for (int r = 0; r < nrows; r++) {
            int height = 1;
            for (int c = 0; c < ncols; c++) if (cells[r * ncols + c].nl > height) height = cells[r * ncols + c].nl;
            for (int l = 0; l < height; l++) {
                begin_line(m);
                for (int c = 0; c < ncols; c++) {
                    cell_t *ce = &cells[r * ncols + c];
                    put_role(m, &m->out, R(FRAME), false, "\xe2\x94\x82");
                    hola_sb_addn(&m->out, " ", 1);
                    int used = 0;
                    hola_sb_t body = {0};
                    if (l < ce->nl) { render_range(m, &ce->toks, ce->lines[l], -1, r == 0 ? F_BOLD : 0, &body); used = range_cols(&ce->toks, ce->lines[l]); }
                    int pad = cw[c] - used; if (pad < 0) pad = 0;
                    int left = 0, right = pad;
                    if (m->aligns[c] == 2) { left = pad; right = 0; } else if (m->aligns[c] == 1) { left = pad / 2; right = pad - left; }
                    buf_rep(&m->out, " ", left);
                    if (body.data) hola_sb_add(&m->out, body.data);
                    buf_rep(&m->out, " ", right);
                    hola_sb_addn(&m->out, " ", 1);
                    free(body.data);
                }
                put_role(m, &m->out, R(FRAME), false, "\xe2\x94\x82");
                end_line(m);
            }
            if (r == 0) table_border(m, cw, ncols, "\xe2\x94\x9c", "\xe2\x94\xbc", "\xe2\x94\xa4");
        }
        table_border(m, cw, ncols, "\xe2\x94\x94", "\xe2\x94\xb4", "\xe2\x94\x98");
    } else {

        for (int r = 1; r < nrows; r++) {
            for (int c = 0; c < ncols; c++) {
                hola_sb_t head = {0};
                range_t whole = { 0, cells[c].toks.n };
                render_range(m, &cells[c].toks, whole, -1, F_BOLD, &head);
                hola_sb_add(&head, ": ");
                int hc = range_cols(&cells[c].toks, whole) + 2;
                hola_sb_t rest = {0}; buf_rep(&rest, " ", hc);
                emit_inline(m, head.data ? head.data : "", hc, rest.data ? rest.data : "", hc, cells[r * ncols + c].raw, -1, 0, NULL);
                free(head.data); free(rest.data);
            }
            m->pending_blank = true;
        }
    }
    for (int i = 0; i < nrows * ncols; i++) { toks_free(&cells[i].toks); free(cells[i].raw); }
    free(cells);
    clear_table_rows(m);
    m->in_table = false;
    m->pending_blank = true;
}

static int leading_spaces(const char *s) { int n = 0; for (; *s == ' ' || *s == '\t'; s++) n += *s == '\t' ? 4 : 1; return n; }

static bool is_hr(const char *s) {
    while (*s == ' ') s++;
    char ch = *s;
    if (ch != '-' && ch != '*' && ch != '_') return false;
    int n = 0;
    for (; *s; s++) { if (*s == ch) n++; else if (*s != ' ') return false; }
    return n >= 3;
}

typedef struct { int indent; int marker_cols; char marker[16]; int kind;   const char *text; int task;   } item_t;

static bool parse_item(const char *line, item_t *it) {
    int ind = leading_spaces(line);
    const char *p = line; while (*p == ' ' || *p == '\t') p++;
    memset(it, 0, sizeof(*it)); it->indent = ind; it->task = -1;
    if ((*p == '-' || *p == '*' || *p == '+') && (p[1] == ' ' || p[1] == '\t')) { it->kind = 0; p += 2; }
    else if (isdigit((unsigned char)*p)) {
        const char *q = p; while (isdigit((unsigned char)*q) && q - p < 9) q++;
        if ((*q == '.' || *q == ')') && (q[1] == ' ' || q[1] == '\t')) { snprintf(it->marker, sizeof(it->marker), "%.*s.", (int)(q - p), p); it->kind = 1; p = q + 2; }
        else return false;
    } else return false;
    while (*p == ' ') p++;
    if (it->kind == 0 && p[0] == '[' && (p[1] == ' ' || p[1] == 'x' || p[1] == 'X') && p[2] == ']' && (p[3] == ' ' || p[3] == '\0')) {
        it->task = p[1] == ' ' ? 0 : 1; p += p[3] == ' ' ? 4 : 3;
    }
    it->text = p;
    return true;
}

static void list_reset(hola_md_t *m) { m->list_active = false; m->list_depth = 0; }

static void emit_list_item(hola_md_t *m, const item_t *it) {
    while (m->list_depth > 0 && it->indent < m->indents[m->list_depth - 1]) m->list_depth--;
    if (m->list_depth == 0 || it->indent > m->indents[m->list_depth - 1]) { if (m->list_depth < MAX_LIST_DEPTH) m->indents[m->list_depth++] = it->indent; }
    int level = m->list_depth - 1;
    char marker[24]; hola_color_t role = R(BRAND);
    if (it->task >= 0) { snprintf(marker, sizeof(marker), "%s", it->task ? "\xe2\x98\x91" : "\xe2\x98\x90"); if (!it->task) role = R(DIM); }
    else if (it->kind == 1) snprintf(marker, sizeof(marker), "%s", it->marker);
    else snprintf(marker, sizeof(marker), "%s", level == 0 ? "\xe2\x80\xa2" : level == 1 ? "\xe2\x97\xa6" : "\xe2\x96\xaa");
    int mcols = str_cols(marker, strlen(marker));
    hola_sb_t first = {0}, rest = {0};
    buf_rep(&first, " ", level * 2);
    put_role(m, &first, role, false, marker);
    hola_sb_addn(&first, " ", 1);
    int pre = level * 2 + mcols + 1;
    buf_rep(&rest, " ", pre);
    emit_inline(m, first.data, pre, rest.data, pre, it->text, -1, 0, NULL);
    m->list_active = true;
    m->list_hang = pre;
    free(first.data); free(rest.data);
}

static void flush_hold_as_paragraph(hola_md_t *m);
static void process_line(hola_md_t *m, const char *line, bool allow_hold);

static void process_fence_line(hola_md_t *m, const char *line) {
    const char *p = line; while (*p == ' ') p++;
    if ((*p == m->fence_ch) ) {
        int n = 0; while (p[n] == m->fence_ch) n++;
        const char *after = p + n; while (*after == ' ' || *after == '\t') after++;
        if (n >= m->fence_len && *after == '\0') { m->in_fence = false; m->pending_blank = true; return; }
    }
    emit_code_line(m, line);
}

static void process_line(hola_md_t *m, const char *line, bool allow_hold) {
    if (m->in_fence) { process_fence_line(m, line); return; }

    if (m->in_table) {
        if (has_pipe(line) && line[strspn(line, " \t")] != '\0') {
            if (m->nrows < MAX_ROWS) m->rows[m->nrows++] = strdup(line);
            if (allow_hold) count_words(m, line);
            return;
        }
        render_table(m);
    }
    if (m->hold) {
        char *held = m->hold; m->hold = NULL;
        int aligns[MAX_COLS] = {0}, nc = 0;
        if (is_separator_row(line, aligns, &nc)) {
            char *cells[MAX_COLS]; int hn = split_cells(held, cells, MAX_COLS);
            for (int i = 0; i < hn; i++) free(cells[i]);
            if (hn == nc) {
                m->in_table = true; m->ncols = nc; memcpy(m->aligns, aligns, sizeof(aligns));
                m->nrows = 0; m->rows[m->nrows++] = held;
                return;
            }
        }
        process_line(m, held, false);
        free(held);
    }

    if (line[strspn(line, " \t")] == '\0') { m->pending_blank = true; list_reset(m); return; }

    {
        const char *p = line; int sp = 0; while (*p == ' ' && sp < 4) { p++; sp++; }
        if ((*p == '`' || *p == '~') && sp < 4) {
            char ch = *p; int n = 0; while (p[n] == ch) n++;
            if (n >= 3) {
                const char *info = p + n; while (*info == ' ') info++;
                size_t il = strcspn(info, " \t`");
                if (ch == '~' || !memchr(info, '`', strlen(info))) {
                    char lang[32]; size_t cp = il < sizeof(lang) - 1 ? il : sizeof(lang) - 1; memcpy(lang, info, cp); lang[cp] = '\0';
                    m->in_fence = true; m->fence_ch = ch; m->fence_len = n; m->lang = lang_of(lang);
                    list_reset(m);
                    emit_code_header(m, lang);
                    return;
                }
            }
        }
    }
    if (allow_hold) count_words(m, line);

    {
        const char *p = line; int sp = 0; while (*p == ' ' && sp < 4) { p++; sp++; }
        int lv = 0; while (p[lv] == '#') lv++;
        if (lv >= 1 && lv <= 6 && sp < 4 && (p[lv] == ' ' || p[lv] == '\0')) {
            const char *t = p + lv; while (*t == ' ') t++;
            size_t tl = strlen(t);
            while (tl && (t[tl - 1] == ' ' || t[tl - 1] == '#')) tl--;
            char *text = xstrndup(t, tl);
            m->pending_blank = true;
            int maxc = 0;
            int role = lv <= 2 ? R(HI) : (lv == 3 ? R(BRAND) : -1);
            emit_inline(m, "", 0, "", 0, text, role, F_BOLD, &maxc);
            if (lv <= 2) {
                begin_line(m);
                if (color_on(m)) role_seq(m, R(FRAME), false, &m->out);
                buf_rep(&m->out, lv == 1 ? "\xe2\x94\x81" : "\xe2\x94\x80", maxc > 0 ? (maxc < m->o.width ? maxc : m->o.width) : 1);
                reset_seq(m, &m->out);
                end_line(m);
            }
            m->pending_blank = true;
            free(text); list_reset(m);
            return;
        }
    }
    if (is_hr(line)) {
        m->pending_blank = true;
        begin_line(m);
        if (color_on(m)) role_seq(m, R(FRAME), false, &m->out);
        buf_rep(&m->out, "\xe2\x94\x80", m->o.width);
        reset_seq(m, &m->out);
        end_line(m);
        m->pending_blank = true; list_reset(m);
        return;
    }

    {
        const char *p = line; int sp = 0; while (*p == ' ' && sp < 4) { p++; sp++; }
        if (*p == '>' && sp < 4) {
            int depth = 0;
            while (*p == '>') { depth++; p++; if (*p == ' ') p++; }
            hola_sb_t pre = {0};
            for (int i = 0; i < depth; i++) put_role(m, &pre, R(FRAME), false, "\xe2\x96\x8f"), hola_sb_addn(&pre, " ", 1);
            if (*p == '\0') { begin_line(m); hola_sb_add(&m->out, pre.data ? pre.data : ""); end_line(m); }
            else emit_inline(m, pre.data ? pre.data : "", depth * 2, pre.data ? pre.data : "", depth * 2, p, R(DIM), F_DIM, NULL);
            free(pre.data); list_reset(m);
            return;
        }
    }

    item_t it;
    if (parse_item(line, &it)) { emit_list_item(m, &it); return; }

    if (allow_hold && has_pipe(line) && !m->list_active) { m->hold = strdup(line); return; }

    if (m->list_active && (leading_spaces(line) >= 2 || !m->pending_blank)) {
        const char *t = line; while (*t == ' ' || *t == '\t') t++;
        hola_sb_t rest = {0}; buf_rep(&rest, " ", m->list_hang);
        emit_inline(m, rest.data, m->list_hang, rest.data, m->list_hang, t, -1, 0, NULL);
        free(rest.data);
        return;
    }
    list_reset(m);
    const char *t = line; while (*t == ' ' || *t == '\t') t++;
    emit_inline(m, "", 0, "", 0, t, -1, 0, NULL);
}

static void flush_hold_as_paragraph(hola_md_t *m) {
    if (!m->hold) return;
    char *held = m->hold; m->hold = NULL;
    process_line(m, held, false);
    free(held);
}

static void run_complete_lines(hola_md_t *m) {
    size_t start = 0;
    for (size_t i = 0; i < m->partial.len; i++) {
        if (m->partial.data[i] == '\n') {
            size_t end = i; if (end > start && m->partial.data[end - 1] == '\r') end--;
            char *line = xstrndup(m->partial.data + start, end - start);
            if (line) { process_line(m, line, true); free(line); }
            start = i + 1;
        }
    }
    if (start > 0) {
        memmove(m->partial.data, m->partial.data + start, m->partial.len - start);
        m->partial.len -= start;
        m->partial.data[m->partial.len] = '\0';
    }
}

char *hola_md_feed(hola_md_t *m, const char *text, size_t len) {
    if (!m) return calloc(1, 1);
    if (text && len) hola_sb_addn(&m->partial, text, len);
    run_complete_lines(m);
    if (m->partial.len > (1u << 20)) {
        char *line = xstrndup(m->partial.data, m->partial.len);
        m->partial.len = 0; m->partial.data[0] = '\0';
        if (line) { process_line(m, line, false); free(line); }
    }
    return hola_sb_take(&m->out);
}

char *hola_md_finish(hola_md_t *m) {
    if (!m) return calloc(1, 1);
    run_complete_lines(m);
    if (m->partial.len) {
        size_t end = m->partial.len; if (m->partial.data[end - 1] == '\r') end--;
        char *line = xstrndup(m->partial.data, end);
        m->partial.len = 0; m->partial.data[0] = '\0';
        if (line) { process_line(m, line, true); free(line); }
    }
    if (m->in_table) render_table(m);
    flush_hold_as_paragraph(m);
    if (m->in_table) render_table(m);
    m->in_fence = false;
    return hola_sb_take(&m->out);
}

bool hola_md_looks_structured(const char *text) {
    if (!text) return false;
    size_t n = strlen(text);
    if (n > 240) return true;
    int lines = 0; bool seen_text = false;
    const char *p = text;
    while (*p) {
        const char *e = strchr(p, '\n'); size_t ln = e ? (size_t)(e - p) : strlen(p);
        const char *q = p; while (q < p + ln && (*q == ' ' || *q == '\t')) q++;
        size_t rest = ln - (size_t)(q - p);
        if (rest == 0) { if (seen_text && e && e[1] != '\0') return true; }
        else {
            seen_text = true; lines++;
            if (*q == '#' || *q == '|' || *q == '>') return true;
            if ((*q == '-' || *q == '*' || *q == '+') && rest > 1 && q[1] == ' ') return true;
            if (rest >= 3 && (strncmp(q, "```", 3) == 0 || strncmp(q, "~~~", 3) == 0)) return true;
            if (isdigit((unsigned char)*q)) { const char *d = q; while (isdigit((unsigned char)*d)) d++; if ((*d == '.' || *d == ')') && d[1] == ' ') return true; }
        }
        if (!e) break;
        p = e + 1;
    }
    return lines >= 3;
}

bool hola_md_detect_hyperlinks(const char *override, const char *term, const char *term_program, const char *vte_version,
                               bool kitty_window, bool wt_session) {
    if (override && *override) return !(override[0] == '0' || strcasecmp(override, "off") == 0 || strcasecmp(override, "no") == 0 || strcasecmp(override, "false") == 0);
    if (kitty_window || wt_session) return true;
    if (term && (strstr(term, "kitty") || strstr(term, "alacritty") || strcmp(term, "foot") == 0 || strstr(term, "wezterm") || strstr(term, "ghostty"))) return true;
    if (term_program && (strcmp(term_program, "iTerm.app") == 0 || strcmp(term_program, "WezTerm") == 0 || strcmp(term_program, "vscode") == 0 ||
                         strcmp(term_program, "ghostty") == 0 || strcmp(term_program, "Hyper") == 0 || strcmp(term_program, "Tabby") == 0)) return true;
    if (vte_version && atoi(vte_version) >= 5000) return true;
    return false;
}
