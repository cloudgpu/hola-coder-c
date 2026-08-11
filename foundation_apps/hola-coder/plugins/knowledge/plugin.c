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

#include "hola/hola.h"
#include "hola/env.h"
#include "hola/hola_dir.h"
#include "hola/hpl_graph.h"
#include "hola/rag.h"
#include "hola/path_safety.h"
#include "hola/strbuf.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "hola/fs.h"

#define KB_FIRST_SCAN_MS    6000u
#define KB_REFRESH_SCAN_MS  2000u
#define KB_SCAN_ENTRIES     2000000L
#define KB_REFRESH_MIN_NS   (500LL * 1000000LL)
#define KB_OUTPUT_MAX       6000u
#define KB_SEARCH_POOL      500u
#define KB_DOC_MAX_FILES    200u
#define KB_DOC_MAX_BYTES    (256L * 1024L)
#define KB_DOC_CHUNK_MAX    1500u
#define KB_DOC_TEXT_MAX     4000u
#define KB_DOC_SNIPPET      200u
#define KB_HEADING_MAX      120u
#define KB_SIG_MAX          100u
#define KB_FILE_SYMS_MAX    40u
#define KB_OUTLINE_MAX      200u
#define KB_INCLUDE_MAX      50u
#define KB_DIR_DEPTH_MAX    8
#define KB_FNV_BASIS        1469598103934665603ULL

static size_t utf8_cut(const char *s, size_t len, size_t keep) {
    if (len <= keep) return len;
    size_t c = keep;
    while (c > 0 && ((unsigned char)s[c] & 0xC0) == 0x80) c--;
    return c;
}

static void buf_clip(hola_sb_t *b, const char *s, size_t keep) {
    size_t len = strlen(s);
    size_t c = utf8_cut(s, len, keep);
    hola_sb_addn(b, s, c);
    if (c < len) hola_sb_add(b, "...");
}

static char *collapse_ws(const char *src, size_t n) {
    char *out = malloc(n + 1);
    if (!out) return NULL;
    size_t o = 0;
    bool pending = false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)src[i];
        if (isspace(c)) {
            pending = o > 0;
            continue;
        }
        if (pending) {
            out[o++] = ' ';
            pending = false;
        }
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return out;
}

static void buf_sig(hola_sb_t *b, const char *sig) {
    if (!sig) return;
    char *s = collapse_ws(sig, strlen(sig));
    if (!s) return;
    size_t len = strlen(s);
    if (len > 0) {
        hola_sb_add(b, "  ");
        buf_clip(b, s, len > KB_SIG_MAX ? KB_SIG_MAX - 3 : len);
    }
    free(s);
}

static char *dup_or_empty(const char *s) {
    char *d = s ? strdup(s) : NULL;
    return d ? d : strdup("");
}

static char *join_path(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *p = malloc(la + lb + 2);
    if (!p) return NULL;
    memcpy(p, a, la);
    p[la] = '/';
    memcpy(p + la + 1, b, lb + 1);
    return p;
}

static bool ends_with(const char *s, const char *suffix) {
    size_t ls = strlen(s), lf = strlen(suffix);
    return ls >= lf && strcmp(s + ls - lf, suffix) == 0;
}

static void expand_piece(hola_sb_t *b, const char *s, size_t n) {
    hola_sb_addn(b, " ", 1);
    for (size_t i = 0; i < n; i++) {
        char c = (char)tolower((unsigned char)s[i]);
        hola_sb_addn(b, &c, 1);
    }
}

static char *expand_identifiers(const char *in) {
    hola_sb_t b = {0};
    hola_sb_add(&b, in);
    size_t n = strlen(in);
    size_t i = 0;
    while (i < n) {
        if (!isalnum((unsigned char)in[i])) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < n && isalnum((unsigned char)in[j])) j++;
        size_t ps = i;
        for (size_t k = i + 1; k <= j; k++) {
            bool brk = (k == j);
            if (!brk && isupper((unsigned char)in[k])) {
                unsigned char prev = (unsigned char)in[k - 1];
                if (islower(prev) || isdigit(prev))
                    brk = true;
                else if (isupper(prev) && k + 1 < j && islower((unsigned char)in[k + 1]))
                    brk = true;
            }
            if (brk) {
                expand_piece(&b, in + ps, k - ps);
                ps = k;
            }
        }
        i = j;
    }
    return hola_sb_take(&b);
}

static uint64_t fnv_mix(uint64_t h, const void *data, size_t n) {
    const unsigned char *p = data;
    while (n--) {
        h ^= *p++;
        h *= 1099511628211ULL;
    }
    return h;
}

static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

typedef struct {
    char *rel;
    time_t mtime;
    off_t size;
} kb_doc_src_t;

typedef struct {
    kb_doc_src_t *v;
    size_t n;
    size_t cap;
} kb_doc_list_t;

typedef struct {
    char *id;
    char *heading;
    char *body;
    char *text;
} kb_doc_chunk_t;

typedef struct {
    kb_doc_chunk_t *v;
    size_t n;
    size_t cap;
} kb_docs_t;

static void doc_list_free(kb_doc_list_t *l) {
    for (size_t i = 0; i < l->n; i++) free(l->v[i].rel);
    free(l->v);
    memset(l, 0, sizeof(*l));
}

static void doc_list_add(kb_doc_list_t *l, const char *rel, const struct stat *st) {
    if (l->n >= KB_DOC_MAX_FILES) return;
    if (!S_ISREG(st->st_mode) || st->st_size > KB_DOC_MAX_BYTES) return;
    if (l->n == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 32;
        kb_doc_src_t *p = realloc(l->v, nc * sizeof(*p));
        if (!p) return;
        l->v = p;
        l->cap = nc;
    }
    char *dup = strdup(rel);
    if (!dup) return;
    l->v[l->n].rel = dup;
    l->v[l->n].mtime = st->st_mtime;
    l->v[l->n].size = st->st_size;
    l->n++;
}

static void doc_list_scan_dir(kb_doc_list_t *l, const char *root, const char *rel, int depth) {
    if (depth > KB_DIR_DEPTH_MAX || l->n >= KB_DOC_MAX_FILES) return;
    char *dirpath = join_path(root, rel);
    DIR *d = dirpath ? opendir(dirpath) : NULL;
    free(dirpath);
    if (!d) return;
    struct dirent *ent;
    while (l->n < KB_DOC_MAX_FILES && (ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char *child = join_path(rel, ent->d_name);
        char *full = child ? join_path(root, child) : NULL;
        struct stat st;
        if (full && lstat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode))
                doc_list_scan_dir(l, root, child, depth + 1);
            else if (ends_with(ent->d_name, ".md"))
                doc_list_add(l, child, &st);
        }
        free(full);
        free(child);
    }
    closedir(d);
}

static void doc_list_build(kb_doc_list_t *l, const char *root) {
    static const char *const top[] = {"AGENTS.md", "CLAUDE.md", "README.md"};
    for (size_t i = 0; i < sizeof(top) / sizeof(top[0]); i++) {
        char *full = join_path(root, top[i]);
        struct stat st;
        if (full && lstat(full, &st) == 0) doc_list_add(l, top[i], &st);
        free(full);
    }
    doc_list_scan_dir(l, root, "docs", 0);
    doc_list_scan_dir(l, root, "design", 0);
    doc_list_scan_dir(l, root, ".hola/knowledge", 0);
}

static void docs_free(kb_docs_t *d) {
    for (size_t i = 0; i < d->n; i++) {
        free(d->v[i].id);
        free(d->v[i].heading);
        free(d->v[i].body);
        free(d->v[i].text);
    }
    free(d->v);
    memset(d, 0, sizeof(*d));
}

static void docs_push(kb_docs_t *d, char *id, char *heading, char *body, char *text) {
    if (d->n == d->cap) {
        size_t nc = d->cap ? d->cap * 2 : 64;
        kb_doc_chunk_t *p = realloc(d->v, nc * sizeof(*p));
        if (!p) {
            free(id); free(heading); free(body); free(text);
            return;
        }
        d->v = p;
        d->cap = nc;
    }
    d->v[d->n].id = id;
    d->v[d->n].heading = heading;
    d->v[d->n].body = body;
    d->v[d->n].text = text;
    d->n++;
}

static char *doc_trail(char *const trail[4]) {
    hola_sb_t b = {0};
    for (int lv = 1; lv <= 3; lv++) {
        if (!trail[lv]) continue;
        if (b.len) hola_sb_add(&b, " > ");
        hola_sb_add(&b, trail[lv]);
    }
    return hola_sb_take(&b);
}

static void doc_emit(kb_docs_t *docs, const char *rel, unsigned *chunk_no,
                     const char *heading, char *const trail[4],
                     const char *body, size_t len) {
    bool blank = true;
    for (size_t i = 0; i < len && blank; i++)
        if (!isspace((unsigned char)body[i])) blank = false;
    if (blank) return;

    (*chunk_no)++;
    hola_sb_t id = {0};
    hola_sb_addf(&id, "doc:%s#%u", rel, *chunk_no);

    char *tr = doc_trail(trail);
    hola_sb_t text = {0};
    hola_sb_add(&text, tr);
    hola_sb_add(&text, "\n");
    hola_sb_addn(&text, body, len);
    free(tr);
    if (text.len > KB_DOC_TEXT_MAX) {
        text.len = utf8_cut(text.data, text.len, KB_DOC_TEXT_MAX);
        text.data[text.len] = '\0';
    }

    char *bd = malloc(len + 1);
    if (bd) {
        memcpy(bd, body, len);
        bd[len] = '\0';
    }
    if (!id.data || !text.data || !bd) {
        hola_sb_free(&id); hola_sb_free(&text); free(bd);
        return;
    }
    docs_push(docs, id.data, dup_or_empty(heading), bd, text.data);
}

static void doc_emit_body(kb_docs_t *docs, const char *rel, unsigned *chunk_no,
                          const char *heading, char *const trail[4],
                          const char *body, size_t len) {
    size_t start = 0;
    size_t ls = 0;
    while (ls <= len) {
        size_t le = ls;
        while (le < len && body[le] != '\n') le++;
        bool blank = true;
        for (size_t k = ls; k < le && blank; k++)
            if (!isspace((unsigned char)body[k])) blank = false;
        if (blank && ls - start >= KB_DOC_CHUNK_MAX) {
            doc_emit(docs, rel, chunk_no, heading, trail, body + start, ls - start);
            start = le < len ? le + 1 : len;
        }
        if (le >= len) break;
        ls = le + 1;
    }
    if (start < len)
        doc_emit(docs, rel, chunk_no, heading, trail, body + start, len - start);
}

static void doc_parse_file(kb_docs_t *docs, const char *rel, const char *content) {
    char *trail[4] = {NULL, NULL, NULL, NULL};
    char *heading = strdup("");
    hola_sb_t body = {0};
    unsigned chunk_no = 0;
    bool fence = false;
    const char *line = content;

    while (line && *line) {
        const char *eol = strchr(line, '\n');
        size_t ll = eol ? (size_t)(eol - line) : strlen(line);
        if (ll >= 3 && strncmp(line, "```", 3) == 0) fence = !fence;

        size_t level = 0;
        if (!fence && ll > 0 && line[0] == '#') {
            while (level < ll && line[level] == '#') level++;
            if (level > 3 || level >= ll || (line[level] != ' ' && line[level] != '\t'))
                level = 0;
        }

        if (level) {
            doc_emit_body(docs, rel, &chunk_no, heading, trail,
                          body.data ? body.data : "", body.len);
            body.len = 0;
            if (body.data) body.data[0] = '\0';
            free(heading);
            heading = collapse_ws(line + level, ll - level);
            if (!heading) heading = strdup("");
            for (size_t k = level; k <= 3; k++) {
                free(trail[k]);
                trail[k] = NULL;
            }
            trail[level] = dup_or_empty(heading);
        } else {
            hola_sb_addn(&body, line, ll);
            hola_sb_addn(&body, "\n", 1);
        }
        line = eol ? eol + 1 : NULL;
    }
    doc_emit_body(docs, rel, &chunk_no, heading, trail,
                  body.data ? body.data : "", body.len);

    for (int k = 1; k <= 3; k++) free(trail[k]);
    free(heading);
    hola_sb_free(&body);
}

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char *g_root;
static hola_knowledge_graph_t *g_graph;
static hpl_graph_cache_t g_cache;
static char *g_index_path;
static uint64_t g_saved_graph_sum;
static hola_rag_index_t *g_sym_idx;
static hola_rag_index_t *g_file_idx;
static hola_rag_index_t *g_doc_idx;
static kb_docs_t g_docs;
static uint64_t g_checksum;
static bool g_indexed;
static bool g_complete = true;
static int64_t g_last_ns;

static void free_indexes_locked(void) {
    hola_rag_index_free(g_sym_idx);
    hola_rag_index_free(g_file_idx);
    hola_rag_index_free(g_doc_idx);
    g_sym_idx = NULL;
    g_file_idx = NULL;
    g_doc_idx = NULL;
    docs_free(&g_docs);
}

static void reset_state_locked(void) {
    free_indexes_locked();
    free(g_root);
    g_root = NULL;
    hola_graph_free(g_graph);
    g_graph = NULL;
    hpl_graph_cache_free(&g_cache);
    free(g_index_path);
    g_index_path = NULL;
    g_saved_graph_sum = 0;
    g_checksum = 0;
    g_indexed = false;
    g_complete = true;
    g_last_ns = 0;
}

static hola_graph_node_t *node_from_id(const char *id, const char *prefix) {
    size_t pl = strlen(prefix);
    if (strncmp(id, prefix, pl) != 0) return NULL;
    char *end = NULL;
    unsigned long v = strtoul(id + pl, &end, 10);
    if (end == id + pl || *end != '\0') return NULL;
    return hola_graph_get_node(g_graph, (unsigned)v);
}

static const char *display_name(const hola_graph_node_t *n) {
    if (!n->name) return "";
    const char *q = strstr(n->name, "::");
    return q ? q + 2 : n->name;
}

static bool is_symbol_node(const hola_graph_node_t *n) {
    return n->type == HOLA_GRAPH_NODE_FUNC || n->type == HOLA_GRAPH_NODE_STRUCT;
}

static size_t defined_symbols(const hola_graph_node_t *file, hola_graph_node_t **out, size_t cap) {
    size_t count = 0;
    for (size_t e = 0; e < g_graph->edge_count; e++) {
        const hola_graph_edge_t *ed = &g_graph->edges[e];
        if (ed->subject != file->id || ed->predicate != HOLA_GRAPH_PRED_DEFINES) continue;
        hola_graph_node_t *sym = hola_graph_get_node(g_graph, ed->object);
        if (!sym || !is_symbol_node(sym)) continue;
        if (out && count < cap) out[count] = sym;
        count++;
    }
    return count;
}

static void index_graph_locked(void) {
    hola_sb_t raw = {0};
    for (size_t i = 0; i < g_graph->node_count; i++) {
        const hola_graph_node_t *n = &g_graph->nodes[i];
        char id[64];
        raw.len = 0;
        if (raw.data) raw.data[0] = '\0';

        if (is_symbol_node(n)) {
            hola_sb_add(&raw, display_name(n));
            hola_sb_add(&raw, " ");
            if (n->file) {
                hola_sb_add(&raw, n->file);
                hola_sb_add(&raw, " ");
            }
            if (n->sig) hola_sb_add(&raw, n->sig);
            char *text = expand_identifiers(raw.data);
            snprintf(id, sizeof(id), "sym:%u", n->id);
            hola_rag_add_text(g_sym_idx, id, text);
            free(text);
        } else if (n->type == HOLA_GRAPH_NODE_FILE && n->name && n->hash[0]) {

            hola_sb_add(&raw, n->name);
            hola_graph_node_t *syms[KB_FILE_SYMS_MAX];
            size_t total = defined_symbols(n, syms, KB_FILE_SYMS_MAX);
            size_t defs = total < KB_FILE_SYMS_MAX ? total : KB_FILE_SYMS_MAX;
            for (size_t k = 0; k < defs; k++) {
                if (!syms[k]->name) continue;
                hola_sb_add(&raw, " ");
                hola_sb_add(&raw, display_name(syms[k]));
            }
            char *text = expand_identifiers(raw.data);
            snprintf(id, sizeof(id), "file:%u", n->id);
            hola_rag_add_text(g_file_idx, id, text);
            free(text);
        }
    }
    hola_sb_free(&raw);
}

static int rebuild_locked(const kb_doc_list_t *list) {
    free_indexes_locked();
    g_sym_idx = hola_rag_index_new();
    g_file_idx = hola_rag_index_new();
    g_doc_idx = hola_rag_index_new();
    if (!g_sym_idx || !g_file_idx || !g_doc_idx) {
        free_indexes_locked();
        return -1;
    }
    index_graph_locked();

    for (size_t i = 0; i < list->n; i++) {
        char *path = join_path(g_root, list->v[i].rel);
        char *content = path ? hola_read_file(path, KB_DOC_MAX_BYTES, NULL) : NULL;
        if (content) doc_parse_file(&g_docs, list->v[i].rel, content);
        free(content);
        free(path);
    }
    for (size_t i = 0; i < g_docs.n; i++) {
        char *text = expand_identifiers(g_docs.v[i].text);
        hola_rag_add_text(g_doc_idx, g_docs.v[i].id, text);
        free(text);
    }
    return 0;
}

static uint64_t graph_checksum(void) {
    uint64_t sum = 0;
    for (size_t i = 0; i < g_cache.count; i++) {
        uint64_t h = fnv_mix(KB_FNV_BASIS, "f:", 2);
        h = fnv_mix(h, g_cache.files[i].path, strlen(g_cache.files[i].path));
        h = fnv_mix(h, g_cache.files[i].hash, strlen(g_cache.files[i].hash));
        sum += h;
    }
    return sum;
}

static uint64_t knowledge_checksum(const kb_doc_list_t *list) {
    uint64_t sum = graph_checksum();
    for (size_t i = 0; i < list->n; i++) {
        uint64_t h = fnv_mix(KB_FNV_BASIS, "d:", 2);
        h = fnv_mix(h, list->v[i].rel, strlen(list->v[i].rel));
        h = fnv_mix(h, &list->v[i].mtime, sizeof(list->v[i].mtime));
        h = fnv_mix(h, &list->v[i].size, sizeof(list->v[i].size));
        sum += h;
    }
    return sum;
}

static char *resolve_root(void) {
    const char *env = getenv("HOLA_PROJECT_ROOT");
    if (env && *env) return strdup(env);
    char root[4096];
    if (hola_path_find_project_root(NULL, root, sizeof(root)) == 0) return strdup(root);
    return NULL;
}

static bool is_home_dir(const char *real) {
    const char *home = getenv("HOME");
    if (!home || !*home) return false;
    char *rh = realpath(home, NULL);
    bool same = rh && strcmp(rh, real) == 0;
    free(rh);
    return same;
}

static void load_index_locked(void) {
    if (!g_index_path) return;
    if (hpl_graph_index_load(g_graph, &g_cache, g_index_path) != 0) {
        hola_graph_free(g_graph);
        g_graph = hola_graph_new();
        hpl_graph_cache_free(&g_cache);
        hpl_graph_cache_init(&g_cache);
    }
    g_saved_graph_sum = graph_checksum();
}

static void save_index_locked(void) {
    if (!g_index_path || graph_checksum() == g_saved_graph_sum) return;
    if (hola_dir_ensure(g_root) != 0) return;
    char dir[4096];
    snprintf(dir, sizeof(dir), "%s/.hola/knowledge", g_root);
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) return;
    if (hpl_graph_index_save(g_graph, &g_cache, g_index_path) == 0) g_saved_graph_sum = graph_checksum();
}

static const char *refresh_locked(void) {
    char *root = resolve_root();
    if (!root) return "knowledge index unavailable: no project root";
    char *real = realpath(root, NULL);
    free(root);
    if (!real) return "knowledge index unavailable: project root is not readable";
    if (is_home_dir(real)) {
        free(real);
        return "knowledge index skipped: project root is the home directory";
    }

    bool same = g_root && strcmp(g_root, real) == 0;
    if (!same) {
        reset_state_locked();
        g_root = real;
        g_graph = hola_graph_new();
        if (!g_graph) return "knowledge index unavailable: out of memory";
        hpl_graph_cache_init(&g_cache);
        if (hola_env_bool("HOLA_KNOWLEDGE_PERSIST", true)) {
            size_t n = strlen(g_root) + sizeof("/.hola/knowledge/graph.hpl");
            g_index_path = malloc(n);
            if (g_index_path) snprintf(g_index_path, n, "%s/.hola/knowledge/graph.hpl", g_root);
        }
        load_index_locked();
    } else {
        free(real);
    }

    int64_t now = now_ns();
    if (g_indexed && same && now - g_last_ns < KB_REFRESH_MIN_NS) return NULL;

    bool complete = false;
    unsigned budget_ms = g_cache.count == 0 ? KB_FIRST_SCAN_MS : KB_REFRESH_SCAN_MS;
    if (hpl_graph_build_incremental_ex(g_graph, &g_cache, g_root, KB_SCAN_ENTRIES, budget_ms, &complete) != 0) {
        g_indexed = false;
        return "knowledge index unavailable: cannot scan project root";
    }
    kb_doc_list_t list = {0};
    doc_list_build(&list, g_root);
    uint64_t cs = knowledge_checksum(&list);

    const char *err = NULL;
    if (!g_indexed || cs != g_checksum) {
        if (rebuild_locked(&list) != 0) {
            g_indexed = false;
            err = "knowledge index unavailable: out of memory";
        } else {
            g_checksum = cs;
            g_indexed = true;
        }
    }
    save_index_locked();
    doc_list_free(&list);
    g_complete = complete;
    g_last_ns = now;
    return err;
}

static char *resolve_file_locked(const char *input, char **out_rel) {
    *out_rel = NULL;
    char tmp[320];
    char *full = input[0] == '/' ? strdup(input) : join_path(g_root, input);
    char *real = full ? realpath(full, NULL) : NULL;
    free(full);
    if (!real) {
        snprintf(tmp, sizeof(tmp), "Error: file not found: %.200s", input);
        return strdup(tmp);
    }
    size_t rl = strlen(g_root);
    if (strncmp(real, g_root, rl) != 0 || real[rl] != '/') {
        free(real);
        snprintf(tmp, sizeof(tmp), "Error: path is outside the project root: %.200s", input);
        return strdup(tmp);
    }
    struct stat st;
    if (stat(real, &st) != 0 || !S_ISREG(st.st_mode)) {
        free(real);
        snprintf(tmp, sizeof(tmp), "Error: not a regular file: %.200s", input);
        return strdup(tmp);
    }
    *out_rel = strdup(real + rl + 1);
    free(real);
    return *out_rel ? NULL : strdup("Error: out of memory");
}

typedef struct {
    double score;
    size_t seq;
    char *line;
} kb_hit_t;

typedef struct {
    kb_hit_t *v;
    size_t n;
    size_t cap;
} kb_hits_t;

typedef char *(*kb_fmt_fn)(const char *id, double *weight);

static double path_weight(const char *path) {
    static const char *const skip[] = {"dist", "deps", "vendor", "third_party", "node_modules", "build", "target",
                                       "external", "extern", "thirdparty", NULL};
    if (!path) return 1.0;
    for (const char *p = path; *p;) {
        const char *e = strchr(p, '/');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (e) {
            for (int i = 0; skip[i]; i++)
                if (strlen(skip[i]) == n && strncmp(p, skip[i], n) == 0) return 0.25;
        }
        if (!e) break;
        p = e + 1;
    }
    return 1.0;
}

static void hits_free(kb_hits_t *h) {
    for (size_t i = 0; i < h->n; i++) free(h->v[i].line);
    free(h->v);
    memset(h, 0, sizeof(*h));
}

static void hits_push(kb_hits_t *h, double score, char *line) {
    if (h->n == h->cap) {
        size_t nc = h->cap ? h->cap * 2 : 64;
        kb_hit_t *p = realloc(h->v, nc * sizeof(*p));
        if (!p) {
            free(line);
            return;
        }
        h->v = p;
        h->cap = nc;
    }
    h->v[h->n].score = score;
    h->v[h->n].seq = h->n;
    h->v[h->n].line = line;
    h->n++;
}

static int cmp_hit(const void *a, const void *b) {
    const kb_hit_t *x = a;
    const kb_hit_t *y = b;
    if (x->score != y->score) return x->score > y->score ? -1 : 1;
    if (x->seq != y->seq) return x->seq < y->seq ? -1 : 1;
    return 0;
}

static char *fmt_sym_hit(const char *id, double *weight) {
    const hola_graph_node_t *n = node_from_id(id, "sym:");
    if (!n || !is_symbol_node(n)) return NULL;
    *weight = path_weight(n->file);
    hola_sb_t b = {0};
    hola_sb_addf(&b, "%s %s", n->type == HOLA_GRAPH_NODE_STRUCT ? "struct" : "fn", display_name(n));
    if (n->file) hola_sb_addf(&b, "  %s:%u", n->file, n->line);
    buf_sig(&b, n->sig);
    return hola_sb_take(&b);
}

static char *fmt_file_hit(const char *id, double *weight) {
    const hola_graph_node_t *n = node_from_id(id, "file:");
    if (!n || !n->name) return NULL;
    *weight = path_weight(n->name);
    hola_sb_t b = {0};
    hola_sb_addf(&b, "file %s  (%zu symbols)", n->name, defined_symbols(n, NULL, 0));
    return hola_sb_take(&b);
}

static char *fmt_doc_hit(const char *id, double *weight) {
    *weight = path_weight(id + 4);
    const kb_doc_chunk_t *c = NULL;
    for (size_t i = 0; i < g_docs.n && !c; i++)
        if (strcmp(g_docs.v[i].id, id) == 0) c = &g_docs.v[i];
    if (!c) return NULL;
    hola_sb_t b = {0};
    hola_sb_addf(&b, "doc %s  \"", c->id + 4);
    buf_clip(&b, c->heading, KB_HEADING_MAX);
    hola_sb_add(&b, "\"  ");
    char *snip = collapse_ws(c->body, strlen(c->body));
    if (snip) {
        buf_clip(&b, snip, KB_DOC_SNIPPET);
        free(snip);
    }
    return hola_sb_take(&b);
}

static void run_query(const hola_rag_index_t *idx, const char *q, kb_hits_t *hits, kb_fmt_fn fmt) {
    if (!idx) return;
    hola_rag_result_t *res = NULL;
    size_t n = 0;
    if (hola_rag_query(idx, q, KB_SEARCH_POOL, &res, &n) != HOLA_RAG_OK) return;
    for (size_t i = 0; i < n; i++) {
        double w = 1.0;
        char *line = fmt(res[i].id, &w);
        if (line) hits_push(hits, res[i].score * w, line);
    }
    hola_rag_free_results(res, n);
}

static void buf_partial_note(hola_sb_t *b) {
    if (g_complete) return;
    hola_sb_addf(b, "\n(index partial: %zu source files scanned so far, the rest of this large project is still being "
               "indexed; a file missing here may exist, so confirm with list_dir or search_code)", g_cache.count);
}

static hola_tool_result_t *search_locked(const char *query, bool want_sym, bool want_file,
                                         bool want_doc, size_t limit) {
    char *q = expand_identifiers(query);
    kb_hits_t hits = {0};
    if (want_sym) run_query(g_sym_idx, q, &hits, fmt_sym_hit);
    if (want_file) run_query(g_file_idx, q, &hits, fmt_file_hit);
    if (want_doc) run_query(g_doc_idx, q, &hits, fmt_doc_hit);
    free(q);
    if (hits.n > 1) qsort(hits.v, hits.n, sizeof(*hits.v), cmp_hit);

    hola_sb_t out = {0};
    if (hits.n == 0) {
        hola_sb_add(&out, "no matches for \"");
        buf_clip(&out, query, 200);
        hola_sb_add(&out, "\" (the symbol index covers C-family sources; try search_code for other text)");
    } else {
        size_t shown = 0;
        for (size_t i = 0; i < hits.n && shown < limit; i++) {
            size_t need = strlen(hits.v[i].line) + 1;
            if (out.len + need > KB_OUTPUT_MAX - 64) break;
            if (shown) hola_sb_add(&out, "\n");
            hola_sb_add(&out, hits.v[i].line);
            shown++;
        }
        if (hits.n > shown)
            hola_sb_addf(&out, "%s+%zu more, narrow the query", shown ? "\n" : "", hits.n - shown);
    }
    buf_partial_note(&out);
    hits_free(&hits);
    hola_tool_result_t *res = hola_tool_result_new_success(out.data ? out.data : "");
    hola_sb_free(&out);
    return res;
}

static const char *g_outline_rel;

static bool is_local(const hola_graph_node_t *n) {
    return n->file && g_outline_rel && strcmp(n->file, g_outline_rel) == 0;
}

static int cmp_sym_line(const void *a, const void *b) {
    const hola_graph_node_t *x = *(const hola_graph_node_t *const *)a;
    const hola_graph_node_t *y = *(const hola_graph_node_t *const *)b;
    bool lx = is_local(x), ly = is_local(y);
    if (lx != ly) return lx ? -1 : 1;
    if (lx && x->line != y->line) return x->line < y->line ? -1 : 1;
    return strcmp(x->name ? x->name : "", y->name ? y->name : "");
}

typedef struct {
    char **v;
    size_t n;
    size_t cap;
} kb_names_t;

static void names_free(kb_names_t *s) {
    for (size_t i = 0; i < s->n; i++) free(s->v[i]);
    free(s->v);
    memset(s, 0, sizeof(*s));
}

static void names_add(kb_names_t *s, const char *name) {
    if (!name || !*name) return;
    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 32;
        char **p = realloc(s->v, nc * sizeof(*p));
        if (!p) return;
        s->v = p;
        s->cap = nc;
    }
    char *d = strdup(name);
    if (d) s->v[s->n++] = d;
}

static int cmp_name(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void names_line(hola_sb_t *b, kb_names_t *s) {
    if (s->n > 1) qsort(s->v, s->n, sizeof(*s->v), cmp_name);
    size_t shown = 0, uniq = 0;
    const char *prev = NULL;
    for (size_t i = 0; i < s->n; i++) {
        if (prev && strcmp(prev, s->v[i]) == 0) continue;
        prev = s->v[i];
        uniq++;
        if (shown < KB_INCLUDE_MAX) {
            if (shown) hola_sb_add(b, ", ");
            hola_sb_add(b, s->v[i]);
            shown++;
        }
    }
    if (uniq == 0) hola_sb_add(b, "(none)");
    else if (uniq > shown) hola_sb_addf(b, ", +%zu more", uniq - shown);
}

static bool include_matches(const char *inc, const char *rel) {
    const char *s = inc;
    for (;;) {
        if (strncmp(s, "./", 2) == 0) s += 2;
        else if (strncmp(s, "../", 3) == 0) s += 3;
        else break;
    }
    if (!*s) return false;
    if (strcmp(s, rel) == 0) return true;
    size_t ls = strlen(s), lr = strlen(rel);
    if (lr > ls && strcmp(rel + lr - ls, s) == 0 && rel[lr - ls - 1] == '/') return true;
    if (ls > lr && strcmp(s + ls - lr, rel) == 0 && s[ls - lr - 1] == '/') return true;
    return false;
}

static const char *project_path_for_include(const char *inc) {
    for (size_t i = 0; i < g_graph->node_count; i++) {
        const hola_graph_node_t *n = &g_graph->nodes[i];
        if (n->type == HOLA_GRAPH_NODE_FILE && n->name && n->hash[0] && include_matches(inc, n->name)) return n->name;
    }
    return inc;
}

static hola_tool_result_t *error_result(const char *msg) {
    return hola_tool_result_new_error(msg, 0);
}

static const char *arg_string(const cJSON *args, const char *key) {
    const cJSON *j = args ? cJSON_GetObjectItemCaseSensitive(args, key) : NULL;
    return cJSON_IsString(j) && j->valuestring ? j->valuestring : NULL;
}

static hola_tool_result_t *tool_project_search(const char *name, const cJSON *args,
                                               const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *query = arg_string(args, "query");
    if (!query || !*query) return error_result("Error: query is required");

    const char *kind = arg_string(args, "kind");
    if (!kind) kind = "all";
    bool want_sym = false, want_file = false, want_doc = false;
    if (strcmp(kind, "all") == 0) want_sym = want_file = want_doc = true;
    else if (strcmp(kind, "symbol") == 0) want_sym = true;
    else if (strcmp(kind, "file") == 0) want_file = true;
    else if (strcmp(kind, "doc") == 0) want_doc = true;
    else return error_result("Error: kind must be symbol, file, doc or all");

    double lim = 10.0;
    const cJSON *limj = args ? cJSON_GetObjectItemCaseSensitive(args, "limit") : NULL;
    if (cJSON_IsNumber(limj)) lim = limj->valuedouble;
    if (lim < 1.0) lim = 1.0;
    if (lim > 30.0) lim = 30.0;

    pthread_mutex_lock(&g_lock);
    const char *msg = refresh_locked();
    hola_tool_result_t *res = msg ? error_result(msg)
        : search_locked(query, want_sym, want_file, want_doc, (size_t)lim);
    pthread_mutex_unlock(&g_lock);
    return res;
}

static hola_tool_result_t *tool_file_outline(const char *name, const cJSON *args,
                                             const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *path = arg_string(args, "path");
    if (!path || !*path) return error_result("Error: path is required");

    pthread_mutex_lock(&g_lock);
    hola_tool_result_t *res = NULL;
    const char *msg = refresh_locked();
    char *rel = NULL;
    if (msg) {
        res = error_result(msg);
    } else {
        char *err = resolve_file_locked(path, &rel);
        if (err) {
            res = error_result(err);
            free(err);
        }
    }

    if (!res) {
        const hola_graph_node_t *file = hola_graph_find_node(g_graph, HOLA_GRAPH_NODE_FILE, rel);
        size_t count = file ? defined_symbols(file, NULL, 0) : 0;
        if (!file || count == 0) {
            hola_sb_t b = {0};
            hola_sb_addf(&b, "no symbols indexed for %s (the scanner covers C-family files); use read_file", path);
            buf_partial_note(&b);
            res = hola_tool_result_new_success(b.data ? b.data : "");
            hola_sb_free(&b);
        } else {
            hola_graph_node_t **syms = malloc(count * sizeof(*syms));
            size_t got = syms ? defined_symbols(file, syms, count) : 0;
            g_outline_rel = rel;
            if (syms) qsort(syms, got, sizeof(*syms), cmp_sym_line);
            hola_sb_t b = {0};
            for (size_t i = 0; i < got && i < KB_OUTLINE_MAX; i++) {
                const hola_graph_node_t *n = syms[i];
                const char *kind = n->type == HOLA_GRAPH_NODE_STRUCT ? "struct" : "fn";
                if (is_local(n)) {
                    hola_sb_addf(&b, "%sL%u %s %s", i ? "\n" : "", n->line, kind, display_name(n));
                    buf_sig(&b, n->sig);
                } else {

                    hola_sb_addf(&b, "%sdecl %s %s", i ? "\n" : "", kind, display_name(n));
                    buf_sig(&b, n->sig);
                    if (n->file) hola_sb_addf(&b, "  (defined at %s:%u)", n->file, n->line);
                }
            }
            g_outline_rel = NULL;
            if (got > KB_OUTLINE_MAX)
                hola_sb_addf(&b, "\n+%zu more", got - KB_OUTLINE_MAX);
            res = hola_tool_result_new_success(b.data ? b.data : "");
            hola_sb_free(&b);
            free(syms);
        }
    }
    free(rel);
    pthread_mutex_unlock(&g_lock);
    return res;
}

static hola_tool_result_t *tool_includes(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *path = arg_string(args, "path");
    if (!path || !*path) return error_result("Error: path is required");

    pthread_mutex_lock(&g_lock);
    hola_tool_result_t *res = NULL;
    const char *msg = refresh_locked();
    char *rel = NULL;
    if (msg) {
        res = error_result(msg);
    } else {
        char *err = resolve_file_locked(path, &rel);
        if (err) {
            res = error_result(err);
            free(err);
        }
    }

    if (!res) {
        const hola_graph_node_t *file = hola_graph_find_node(g_graph, HOLA_GRAPH_NODE_FILE, rel);
        hola_sb_t b = {0};
        if (!file) {
            hola_sb_addf(&b, "no include data for %s (the scanner covers C-family files); use read_file", path);
        } else {
            kb_names_t out_names = {0}, in_names = {0};
            for (size_t e = 0; e < g_graph->edge_count; e++) {
                const hola_graph_edge_t *ed = &g_graph->edges[e];
                if (ed->predicate != HOLA_GRAPH_PRED_IMPORTS) continue;
                if (ed->subject == file->id) {
                    const hola_graph_node_t *obj = hola_graph_get_node(g_graph, ed->object);
                    if (obj && obj->name) names_add(&out_names, project_path_for_include(obj->name));
                }
                const hola_graph_node_t *obj = hola_graph_get_node(g_graph, ed->object);
                if (obj && obj->name && include_matches(obj->name, rel)) {
                    const hola_graph_node_t *sub = hola_graph_get_node(g_graph, ed->subject);
                    if (sub) names_add(&in_names, sub->name);
                }
            }
            hola_sb_add(&b, "includes: ");
            names_line(&b, &out_names);
            hola_sb_add(&b, "\nincluded by: ");
            names_line(&b, &in_names);
            names_free(&out_names);
            names_free(&in_names);
        }
        res = hola_tool_result_new_success(b.data ? b.data : "");
        hola_sb_free(&b);
    }
    free(rel);
    pthread_mutex_unlock(&g_lock);
    return res;
}

#define META_KNOWLEDGE_READ \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false)

static bool check_always(void) { return true; }

static int reg(const char *name, const char *desc, const char *params_json,
               hola_tool_handler_fn handler, hola_tool_registry_t *registry) {
    cJSON *params = cJSON_Parse(params_json);
    if (!params) {
        fprintf(stderr, "Warning: bad schema for tool %s\n", name);
        return -1;
    }
    hola_tool_schema_t schema = {
        .name = (char *)name,
        .description = (char *)desc,
        .parameters = params
    };
    hola_tool_metadata_t meta = META_KNOWLEDGE_READ;
    int rc = hola_tool_registry_register(registry, name, "knowledge", &schema, &meta,
                                         handler, check_always, false, "📚", 0);
    cJSON_Delete(params);
    return rc;
}

__attribute__((destructor)) static void knowledge_teardown(void) {
    pthread_mutex_lock(&g_lock);
    reset_state_locked();
    pthread_mutex_unlock(&g_lock);
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "knowledge-tools";
    out_desc->version = "0.1.0";
    out_desc->description = "Read-only project lookup: ranked symbol and doc search, file outlines, include graph";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    const char *gate = getenv("HOLA_KNOWLEDGE");
    if (gate && strcmp(gate, "0") == 0) return 0;

    int rc = 0;
    rc |= reg("project_search",
        "Find where a function, type, struct or file is defined, or which project doc covers a topic. "
        "One call returns ranked matches with file:line and the signature, e.g. query \"resolve_agent\" -> "
        "\"fn resolve_agent src/gen.c:375 static void resolve_agent(adef *a)\". "
        "Use it before search_code, list_dir or reading files.",
        "{\"type\":\"object\",\"properties\":{"
        "\"query\":{\"type\":\"string\",\"description\":\"Words or identifier to find\"},"
        "\"kind\":{\"type\":\"string\",\"enum\":[\"symbol\",\"file\",\"doc\",\"all\"],\"description\":\"Index to search\"},"
        "\"limit\":{\"type\":\"integer\",\"description\":\"Max results, 1-30\"}},"
        "\"required\":[\"query\"]}",
        tool_project_search, registry);
    rc |= reg("file_outline",
        "List every function and struct in a source file with its line number. "
        "Use it instead of reading the whole file, then read only the lines you need with read_file.",
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Project-relative file path\"}},"
        "\"required\":[\"path\"]}",
        tool_file_outline, registry);
    rc |= reg("includes",
        "Show which project files a source file #includes and which files include it.",
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\",\"description\":\"Project-relative file path\"}},"
        "\"required\":[\"path\"]}",
        tool_includes, registry);
    return rc == 0 ? 0 : -1;
}
