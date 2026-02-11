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

#include "tool_card.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CARD_MIN_WIDTH 20
#define CARD_TITLE_MAX 60
#define CARD_VALUE_MAX 28
#define CARD_RESET "\033[0m"

typedef struct { char *p; size_t len, cap; int bad; } ds_t;

static void ds_put(ds_t *d, const char *s, size_t n) {
    if (d->bad) return;
    if (d->len + n + 1 > d->cap) {
        size_t cap = (d->cap ? d->cap : 64);
        while (cap < d->len + n + 1) cap *= 2;
        char *np = realloc(d->p, cap);
        if (!np) { d->bad = 1; return; }
        d->p = np; d->cap = cap;
    }
    memcpy(d->p + d->len, s, n);
    d->len += n;
    d->p[d->len] = '\0';
}

static void ds_puts(ds_t *d, const char *s) { ds_put(d, s, strlen(s)); }

static char *ds_take(ds_t *d) {
    if (d->bad || !d->p) { free(d->p); return strdup(""); }
    return d->p;
}

static size_t cols_n(const char *s, size_t n) {
    size_t c = 0;
    for (size_t i = 0; i < n && s[i]; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    return c;
}

static size_t cols(const char *s) { return cols_n(s, strlen(s)); }

static size_t bytes_for_cols(const char *s, int want) {
    size_t i = 0; int c = 0;
    while (s[i]) {
        size_t next = i + 1;
        while (s[next] && ((unsigned char)s[next] & 0xC0) == 0x80) next++;
        if (c == want) break;
        c++; i = next;
    }
    return i;
}

static char *clean(const char *s) {
    if (!s) return strdup("");
    char *o = strdup(s);
    if (!o) return strdup("");
    for (char *p = o; *p; p++) if ((unsigned char)*p < 0x20 || *p == 0x7f) *p = ' ';
    return o;
}

static char *clip(const char *s, int max) {
    if (max <= 0) return strdup("");
    if ((int)cols(s) <= max) return strdup(s);
    if (max == 1) return strdup("\xe2\x80\xa6");
    size_t keep = bytes_for_cols(s, max - 1);
    ds_t d = {0};
    ds_put(&d, s, keep);
    ds_puts(&d, "\xe2\x80\xa6");
    return ds_take(&d);
}

static hola_theme_t theme_of(const hola_card_options_t *o) {
    if (o) return o->theme;
    hola_theme_t t = { HOLA_DEPTH_NONE, false, 80 };
    return t;
}

static int width_of(const hola_card_options_t *o) {
    int w = o ? o->width : 80;
    return w < CARD_MIN_WIDTH ? CARD_MIN_WIDTH : w;
}

static void ds_role(ds_t *d, const hola_theme_t *t, hola_color_t role, const char *s) {
    char sgr[40];
    hola_theme_sgr(t, role, false, sgr, sizeof(sgr));
    if (sgr[0]) { ds_puts(d, sgr); ds_puts(d, s); ds_puts(d, CARD_RESET); }
    else ds_puts(d, s);
}

static char *value_text(const cJSON *v) {
    if (!v) return strdup("");
    if (cJSON_IsString(v)) return clean(v->valuestring);
    char *j = cJSON_PrintUnformatted(v);
    if (!j) return strdup("");
    char *c = clean(j);
    cJSON_free(j);
    return c;
}

static char *shorten_path(const char *path) {
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    int segs = 0;
    size_t start = 0, i = len;
    while (i > 0) {
        size_t s = i;
        while (s > 0 && path[s - 1] != '/') s--;
        if (s < i) {
            segs++;
            if (segs == 3) start = s;
        }
        if (s == 0) break;
        i = s - 1;
    }
    if (segs <= 3) return strndup(path, len);
    ds_t d = {0};
    ds_puts(&d, "\xe2\x80\xa6/");
    ds_put(&d, path + start, len - start);
    return ds_take(&d);
}

static bool ci_contains(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == needle[i]) i++;
        if (i == n) return true;
    }
    return false;
}

static bool starts_with(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

char *hola_card_open(const hola_card_options_t *o, const char *kind, const char *title) {
    hola_theme_t t = theme_of(o);
    int width = width_of(o);
    ds_t d = {0};

    char *k = clip(kind && *kind ? kind : "tool", width - 5);
    int kcols = (int)cols(k);

    char *ttl = NULL;
    int budget = width - 8 - kcols;
    if (title && *title && budget >= 1) {
        char *c = clean(title);
        ttl = clip(c, budget);
        free(c);
        if (!*ttl) { free(ttl); ttl = NULL; }
    }

    ds_role(&d, &t, HOLA_COLOR_BRAND, "\xe2\x94\x8c\xe2\x94\x80");
    ds_puts(&d, " ");
    ds_role(&d, &t, HOLA_COLOR_BRAND, k);
    int used = 3 + kcols + 1;
    if (ttl) {
        ds_role(&d, &t, HOLA_COLOR_DIM, " \xc2\xb7 ");
        ds_role(&d, &t, HOLA_COLOR_HI, ttl);
        used += 3 + (int)cols(ttl);
    }
    ds_puts(&d, " ");
    int fill = width - used;
    char *rule = malloc((size_t)fill * 3 + 1);
    if (rule) {
        for (int i = 0; i < fill; i++) memcpy(rule + i * 3, "\xe2\x94\x80", 3);
        rule[fill * 3] = '\0';
        ds_role(&d, &t, HOLA_COLOR_FRAME, rule);
        free(rule);
    }
    free(k);
    free(ttl);
    return ds_take(&d);
}

const char *hola_card_bar(const hola_card_options_t *o, char *buf, size_t n) {
    if (!buf || !n) return "";
    hola_theme_t t = theme_of(o);
    ds_t d = {0};
    ds_role(&d, &t, HOLA_COLOR_FRAME, "\xe2\x94\x82 ");
    snprintf(buf, n, "%s", d.bad ? "" : d.p);
    free(d.p);
    return buf;
}

char *hola_card_close(const hola_card_options_t *o, bool ok, const char *time_text, const char *detail) {
    hola_theme_t t = theme_of(o);
    int width = width_of(o);
    ds_t d = {0};

    ds_role(&d, &t, HOLA_COLOR_BRAND, "\xe2\x94\x94\xe2\x94\x80");
    ds_puts(&d, " ");
    ds_role(&d, &t, ok ? HOLA_COLOR_METER : HOLA_COLOR_ERR, ok ? "\xe2\x9c\x93" : "\xe2\x9c\x97");
    int used = 4;

    if (time_text && *time_text) {
        char *c = clean(time_text);
        char *tt = clip(c, width - used - 1);
        free(c);
        if (*tt) {
            ds_puts(&d, " ");
            ds_role(&d, &t, HOLA_COLOR_DIM, tt);
            used += 1 + (int)cols(tt);
        }
        free(tt);
    }
    if (detail && *detail && width - used - 3 >= 1) {
        char *c = clean(detail);
        char *dt = clip(c, width - used - 3);
        free(c);
        if (*dt) {
            ds_role(&d, &t, HOLA_COLOR_DIM, " \xc2\xb7 ");
            ds_role(&d, &t, ok ? HOLA_COLOR_DIM : HOLA_COLOR_ERR, dt);
        }
        free(dt);
    }
    return ds_take(&d);
}

typedef struct { bool dim; char *text; } seg_t;

static void emit_seg(ds_t *d, const hola_theme_t *t, const seg_t *s, const char *text) {
    if (s->dim) ds_role(d, t, HOLA_COLOR_DIM, text);
    else ds_puts(d, text);
}

char *hola_card_args_line(const hola_card_options_t *o, const cJSON *args, int max_len) {
    if (!args || !cJSON_IsObject(args) || !args->child) return strdup("");
    hola_theme_t t = theme_of(o);

    size_t cap = 0;
    for (const cJSON *c = args->child; c; c = c->next) cap += 4;
    seg_t *segs = calloc(cap, sizeof(seg_t));
    if (!segs) return strdup("");
    size_t n = 0, total = 0;
    for (const cJSON *c = args->child; c; c = c->next) {
        if (c != args->child) { segs[n++] = (seg_t){ false, strdup("  ") }; }
        char *key = clean(c->string ? c->string : "");
        char *raw = value_text(c);
        char *val = clip(raw, CARD_VALUE_MAX);
        free(raw);
        segs[n++] = (seg_t){ true, key };
        segs[n++] = (seg_t){ false, strdup(" ") };
        segs[n++] = (seg_t){ false, val };
    }
    for (size_t i = 0; i < n; i++) total += cols(segs[i].text);

    ds_t d = {0};
    if (max_len <= 0 || (int)total <= max_len) {
        for (size_t i = 0; i < n; i++) emit_seg(&d, &t, &segs[i], segs[i].text);
    } else {
        int avail = max_len - 1;
        for (size_t i = 0; i < n && avail > 0; i++) {
            size_t c = cols(segs[i].text);
            if ((int)c <= avail) {
                emit_seg(&d, &t, &segs[i], segs[i].text);
                avail -= (int)c;
            } else {
                size_t keep = bytes_for_cols(segs[i].text, avail);
                char *part = strndup(segs[i].text, keep);
                emit_seg(&d, &t, &segs[i], part);
                free(part);
                avail = 0;
            }
        }
        ds_puts(&d, "\xe2\x80\xa6");
    }
    for (size_t i = 0; i < n; i++) free(segs[i].text);
    free(segs);
    return ds_take(&d);
}

static char *join_lines(char **lines, size_t count, int max_lines, int width) {
    ds_t d = {0};
    size_t shown = count < (size_t)max_lines ? count : (size_t)max_lines;
    for (size_t i = 0; i < shown; i++) {
        if (i) ds_puts(&d, "\n");
        char *c = clip(lines[i], width);
        ds_puts(&d, c);
        free(c);
    }
    if (count > shown) {
        char more[64];
        snprintf(more, sizeof(more), "%s\xe2\x80\xa6 %zu more lines", d.len ? "\n" : "", count - shown);
        ds_puts(&d, more);
    }
    return ds_take(&d);
}

char *hola_card_result_preview(const char *content, int max_lines, int width) {
    if (!content) return strdup("");
    if (max_lines < 1) max_lines = 1;
    if (width < 1) width = 80;

    const char *p = content;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p == '{') {
        cJSON *j = cJSON_Parse(content);

        const cJSON *parts = j ? cJSON_GetObjectItemCaseSensitive(j, "content") : NULL;
        if (cJSON_IsArray(parts) && parts->child) {
            ds_t t = {0};
            for (const cJSON *c = parts->child; c; c = c->next) {
                const cJSON *tx = cJSON_GetObjectItemCaseSensitive((cJSON *)c, "text");
                if (!cJSON_IsString(tx) || !tx->valuestring) continue;
                if (t.len) ds_puts(&t, "\n");
                ds_puts(&t, tx->valuestring);
            }
            if (t.len) {
                char *text = ds_take(&t);
                char *out = hola_card_result_preview(text, max_lines, width);
                free(text);
                cJSON_Delete(j);
                return out;
            }
            free(ds_take(&t));
        }

        const cJSON *loaded = j ? cJSON_GetObjectItemCaseSensitive(j, "loaded_tools") : NULL;
        if (cJSON_IsArray(loaded)) {
            ds_t d = {0};
            int n = cJSON_GetArraySize(loaded);
            if (n == 0) ds_puts(&d, "no matching tools");
            else {
                char head[32];
                snprintf(head, sizeof(head), "loaded %d: ", n);
                ds_puts(&d, head);
                int k = 0;
                for (const cJSON *c = loaded->child; c; c = c->next) {
                    const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)c, "name");
                    if (!cJSON_IsString(nm)) continue;
                    const char *name = strncmp(nm->valuestring, "mcp_", 4) == 0 ? nm->valuestring + 4 : nm->valuestring;
                    if (k++) ds_puts(&d, ", ");
                    ds_puts(&d, name);
                }
            }
            char *line = ds_take(&d);
            char *out = join_lines(&line, 1, max_lines, width);
            free(line);
            cJSON_Delete(j);
            return out;
        }
        if (j && cJSON_IsObject(j) && j->child) {
            size_t count = 0;
            for (const cJSON *c = j->child; c; c = c->next) count++;
            char **lines = calloc(count, sizeof(char *));
            if (lines) {
                size_t i = 0;
                for (const cJSON *c = j->child; c; c = c->next, i++) {
                    char *key = clean(c->string ? c->string : "");
                    char *val = value_text(c);
                    ds_t d = {0};
                    ds_puts(&d, key);
                    ds_puts(&d, " ");
                    ds_puts(&d, val);
                    lines[i] = ds_take(&d);
                    free(key);
                    free(val);
                }
                char *out = join_lines(lines, count, max_lines, width);
                for (i = 0; i < count; i++) free(lines[i]);
                free(lines);
                cJSON_Delete(j);
                return out;
            }
        }
        cJSON_Delete(j);
    }

    size_t count = 0, cap = 16;
    char **lines = malloc(cap * sizeof(char *));
    if (!lines) return strdup("");
    const char *s = content;
    while (*s) {
        const char *e = strchr(s, '\n');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        char *line = strndup(s, len);
        if (line) {
            if (len && line[len - 1] == '\r') line[len - 1] = '\0';
            char *c = clean(line);
            free(line);
            bool blank = true;
            for (const char *q = c; *q; q++) if (*q != ' ') { blank = false; break; }
            if (!blank) {
                if (count == cap) {
                    cap *= 2;
                    char **nl = realloc(lines, cap * sizeof(char *));
                    if (!nl) { free(c); break; }
                    lines = nl;
                }
                lines[count++] = c;
            } else free(c);
        }
        if (!e) break;
        s = e + 1;
    }
    char *out = join_lines(lines, count, max_lines, width);
    for (size_t i = 0; i < count; i++) free(lines[i]);
    free(lines);
    return out;
}

const char *hola_card_kind(const char *tool_name, bool is_shell, bool is_edit, bool is_explore) {
    const char *name = tool_name ? tool_name : "";
    if (is_shell) return "run";
    if (is_edit) return "edit";
    if (is_explore) {
        if (ci_contains(name, "read")) return "read";
        if (ci_contains(name, "list") || ci_contains(name, "dir")) return "list";
        if (ci_contains(name, "search") || ci_contains(name, "grep") || ci_contains(name, "find")) return "search";
        return "read";
    }
    if (strcmp(name, "tool_search") == 0) return "search";
    if (starts_with(name, "git")) return "git";
    if (starts_with(name, "mcp_")) return "call";
    return "tool";
}

static char *first_line(const char *s) {
    const char *e = strchr(s, '\n');
    char *line = strndup(s, e ? (size_t)(e - s) : strlen(s));
    if (!line) return strdup("");
    char *c = clean(line);
    free(line);
    return c;
}

static const cJSON *arg_string(const cJSON *args, const char *key) {
    const cJSON *v = args && cJSON_IsObject(args) ? cJSON_GetObjectItemCaseSensitive(args, key) : NULL;
    return v && cJSON_IsString(v) && v->valuestring ? v : NULL;
}

char *hola_card_title(const char *tool_name, const cJSON *args) {
    const char *name = tool_name ? tool_name : "";
    char *title = NULL;
    const cJSON *v;

    if (starts_with(name, "mcp_")) {
        title = clean(name + 4);
    } else if (strcmp(name, "tool_search") == 0 && (v = arg_string(args, "query"))) {
        title = clean(v->valuestring);
    } else if ((ci_contains(name, "command") || ci_contains(name, "shell") || strcmp(name, "bash") == 0) &&
               (v = arg_string(args, "command"))) {
        title = first_line(v->valuestring);
    } else if ((ci_contains(name, "search") || ci_contains(name, "grep")) && (v = arg_string(args, "pattern"))) {
        title = clean(v->valuestring);
    } else if (ci_contains(name, "list") || ci_contains(name, "dir")) {
        v = arg_string(args, "path");
        title = v ? shorten_path(v->valuestring) : strdup(".");
    } else if ((v = arg_string(args, "path"))) {
        title = shorten_path(v->valuestring);
    }

    if (!title || !*title) {
        free(title);
        title = clean(name);
    }
    char *clipped = clip(title, CARD_TITLE_MAX);
    free(title);
    return clipped;
}
