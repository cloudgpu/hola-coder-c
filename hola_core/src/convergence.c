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

#include "hola/convergence.h"
#include "hola/agent_config.h"
#include "hola/tool_registry.h"
#include "hola/rag.h"
#include "cJSON.h"
#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "hola/fs.h"
#include "hola/str.h"
#include "hola/env.h"

hola_convergence_policy_t hola_convergence_policy_default(void) {
    hola_convergence_policy_t p = {0};
    p.mode = HOLA_CONVERGENCE_LIGHT;
    p.max_visible_tools = 0;
    p.max_discovery_turns = 0;
    p.max_consecutive_readonly_turns = 8;
    p.max_convergence_nudges = 3;
    p.max_schema_repair_attempts = 0;
    p.max_unrelated_paths = 0;
    p.phase_enforcement = false;
    p.dynamic_tool_filtering = false;
    p.stable_tool_selection = false;
    p.auto_schema_repair = false;
    p.project_grounding = true;
    p.include_project_manifest = false;
    p.restrict_unrelated_paths = false;
    p.prefer_task_effect_tools = true;
    p.allow_all_tools_when_relevant = true;
    p.require_completing_action = true;
    return p;
}

static hola_convergence_mode_t parse_mode(const char *s) {
    if (!s) return HOLA_CONVERGENCE_LIGHT;
    if (strcmp(s, "off") == 0) return HOLA_CONVERGENCE_OFF;
    if (strcmp(s, "light") == 0) return HOLA_CONVERGENCE_LIGHT;
    if (strcmp(s, "balanced") == 0) return HOLA_CONVERGENCE_BALANCED;
    if (strcmp(s, "strict") == 0) return HOLA_CONVERGENCE_STRICT;
    return HOLA_CONVERGENCE_LIGHT;
}

bool hola_convergence_policy_from_json(cJSON *obj,
                                       hola_convergence_policy_t *out) {
    if (!obj || !out) return false;
    *out = hola_convergence_policy_default();

    cJSON *mode = cJSON_GetObjectItemCaseSensitive(obj, "mode");
    if (cJSON_IsString(mode)) out->mode = parse_mode(mode->valuestring);

    cJSON *item;
#define SET_UINT(f, k) \
    item = cJSON_GetObjectItemCaseSensitive(obj, k); \
    if (cJSON_IsNumber(item)) out->f = (unsigned)item->valuedouble;
    SET_UINT(max_visible_tools, "max_visible_tools");
    SET_UINT(max_discovery_turns, "max_discovery_turns");
    SET_UINT(max_consecutive_readonly_turns, "max_consecutive_readonly_turns");
    SET_UINT(max_convergence_nudges, "max_convergence_nudges");
    SET_UINT(max_schema_repair_attempts, "max_schema_repair_attempts");
    SET_UINT(max_unrelated_paths, "max_unrelated_paths");
#undef SET_UINT

#define SET_BOOL(f, k) \
    item = cJSON_GetObjectItemCaseSensitive(obj, k); \
    if (cJSON_IsBool(item)) out->f = cJSON_IsTrue(item);
    SET_BOOL(phase_enforcement, "phase_enforcement");
    SET_BOOL(dynamic_tool_filtering, "dynamic_tool_filtering");
    SET_BOOL(stable_tool_selection, "stable_tool_selection");
    SET_BOOL(defer_mcp_tools, "defer_mcp_tools");
    SET_BOOL(auto_schema_repair, "auto_schema_repair");
    SET_BOOL(project_grounding, "project_grounding");
    SET_BOOL(include_project_manifest, "include_project_manifest");
    SET_BOOL(restrict_unrelated_paths, "restrict_unrelated_paths");
    SET_BOOL(prefer_task_effect_tools, "prefer_task_effect_tools");
    SET_BOOL(allow_all_tools_when_relevant, "allow_all_tools_when_relevant");
    SET_BOOL(require_completing_action, "require_completing_action");
#undef SET_BOOL

    return true;
}

const char *hola_convergence_phase_name(hola_agent_phase_t phase) {
    switch (phase) {
        case HOLA_AGENT_PHASE_DISCOVER: return "DISCOVER";
        case HOLA_AGENT_PHASE_ACT: return "ACT";
        case HOLA_AGENT_PHASE_VERIFY: return "VERIFY";
        case HOLA_AGENT_PHASE_FINAL: return "FINAL";
    }
    return "UNKNOWN";
}

static bool is_word_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool text_has_word(const char *text, const char *word) {
    static const char *const suffixes[] = {"", "s", "es", "d", "ed", "ing", "ings", NULL};
    if (!text || !word) return false;
    size_t wl = strlen(word);
    for (const char *p = strcasestr(text, word); p; p = strcasestr(p + 1, word)) {
        if (p > text && is_word_char(p[-1])) continue;
        for (const char *const *s = suffixes; *s; s++) {
            size_t sl = strlen(*s);
            if (strncasecmp(p + wl, *s, sl) == 0 && !is_word_char(p[wl + sl]))
                return true;
        }
    }
    return false;
}

static bool task_has_any(const char *task, const char **words) {
    if (!task) return false;
    for (const char **w = words; *w; w++) {
        if (text_has_word(task, *w)) return true;
    }
    return false;
}

static bool token_is_one_of(const char *tok, size_t n, const char *const *words) {
    for (const char *const *w = words; *w; w++)
        if (strlen(*w) == n && strncasecmp(tok, *w, n) == 0) return true;
    return false;
}

static const char *const NEGATION_WORDS[] = {
    "not", "don't", "dont", "doesn't", "doesnt", "didn't", "didnt",
    "without", "no", "never", NULL
};
static const char *const NEGATABLE_VERBS[] = {
    "run", "use", "change", "edit", "write", "modify", "fix", "create", "commit", NULL
};

static const char *const WRITE_VERBS[] = {
    "change", "edit", "write", "modify", "fix", "create", "commit", NULL
};

bool hola_convergence_task_is_explicit_read_only(const char *task_text) {
    static const char *markers[] = {
        "don't fix", "do not fix", "dont fix",
        "don't change", "do not change", "dont change",
        "don't edit", "do not edit", "dont edit",
        "don't modify", "do not modify", "dont modify",
        "without changing", "without modifying",
        "report only", "report back don't", "report back, don't",
        "no code changes", "no changes", NULL
    };
    if (!task_text) return false;
    if (task_has_any(task_text, markers)) return true;

    bool negated = false, positive_write = false;
    const char *ring[3] = {NULL, NULL, NULL};
    size_t ring_len[3] = {0, 0, 0};
    size_t seen = 0;
    const char *p = task_text;
    while (*p) {
        if (*p == '\n' || *p == ';' || *p == '!' || *p == '?' ||
            (*p == '.' && (p[1] == '\0' || isspace((unsigned char)p[1])))) {
            seen = 0;
            p++;
            continue;
        }
        if (!is_word_char(*p) && *p != '\'') {
            p++;
            continue;
        }
        const char *tok = p;
        while (*p && (is_word_char(*p) || *p == '\'')) p++;
        size_t n = (size_t)(p - tok);
        if (token_is_one_of(tok, n, NEGATABLE_VERBS)) {
            bool neg = false;
            size_t back = seen < 3 ? seen : 3;

            for (size_t i = 1; i <= back && !neg; i++) {
                size_t k = (seen - i) % 3;
                if (token_is_one_of(ring[k], ring_len[k], NEGATABLE_VERBS)) break;
                neg = token_is_one_of(ring[k], ring_len[k], NEGATION_WORDS);
            }
            if (neg) negated = true;
            else if (token_is_one_of(tok, n, WRITE_VERBS)) positive_write = true;
        }
        ring[seen % 3] = tok;
        ring_len[seen % 3] = n;
        seen++;
    }
    return negated && !positive_write;
}

hola_agent_phase_t hola_convergence_guess_initial_phase(
    const char *task_text,
    hola_tool_effect_mask_t acceptable_completion_effects) {
    if (!task_text || !*task_text) return HOLA_AGENT_PHASE_DISCOVER;
    if (hola_convergence_task_is_explicit_read_only(task_text))
        return HOLA_AGENT_PHASE_DISCOVER;

    static const char *action_words[] = {
        "write", "add", "fix", "update", "create", "implement", "delete",
        "edit", "apply", "patch", "insert", "remove", "change", "build",
        "run", "test", "commit", "push", "install", "configure", "deploy",
        "visualize", "redesign", "refactor", "style", "polish", "improve",
        NULL
    };

    if (task_has_any(task_text, action_words))
        return HOLA_AGENT_PHASE_ACT;

    if (acceptable_completion_effects == 0)
        return HOLA_AGENT_PHASE_FINAL;

    return HOLA_AGENT_PHASE_DISCOVER;
}

#define EXPLORATION_SIGNATURE_WINDOW 12
#define READ_COVERAGE_WINDOW 64
#define READ_REDUNDANCY_WINDOW 16

typedef struct {
    char *path;
    unsigned first, last;
} read_coverage_t;

#define MCP_USAGE_MAX_TOOLS 200

typedef struct {
    char *name;
    unsigned count;
    long last;
} mcp_usage_entry_t;

struct hola_convergence_run {
    hola_convergence_policy_t policy;
    hola_agent_phase_t phase;
    char **pinned_toolsets;
    bool routed;
    char **route_names;
    size_t route_count;

    unsigned turn_count;
    unsigned discovery_turns;
    unsigned consecutive_readonly_turns;
    unsigned nudge_count;

    unsigned readonly_loop_nudge_count;

    unsigned readonly_since_loop_nudge;

    unsigned readonly_since_progress;
    unsigned stagnation_nudge_count;

    bool explicit_read_only;

    bool plan_complete;
    bool plan_done_nudged;

    uint64_t recent_exploration_signatures[EXPLORATION_SIGNATURE_WINDOW];
    unsigned recent_exploration_count;
    unsigned recent_exploration_next;
    read_coverage_t read_coverage[READ_COVERAGE_WINDOW];
    unsigned read_coverage_count;
    unsigned read_coverage_next;

    unsigned char recent_redundant_reads[READ_REDUNDANCY_WINDOW];
    unsigned recent_read_count;
    unsigned recent_read_next;
    unsigned redundant_reads_in_window;
    unsigned redundant_reads_after_nudge;
    bool redundant_read_nudged;
    unsigned schema_repair_count;
    unsigned unrelated_path_count;

    bool saw_progress;
    bool saw_completion;
    bool saw_project_write;
    bool saw_external_write;
    bool verification_required;
    bool runtime_verification;
    bool runtime_verified;

    hola_tool_effect_mask_t acceptable_completion_effects;
    char *task_text;
    char *project_root;
    bool confine_to_project_root;

    char **read_paths;
    size_t read_paths_count;
    char **written_paths;
    size_t written_paths_count;

    char **stable_tool_names;
    size_t stable_tool_count;

    bool tool_search_requested;
    bool tool_search_active;

    bool mcp_defer_requested;
    bool mcp_only;
    char **deferred_tool_names;
    size_t deferred_tool_count;
    size_t deferred_seed_count;
    unsigned deferred_search_lease_builds;

    mcp_usage_entry_t *mcp_usage;
    size_t mcp_usage_count;
    bool mcp_usage_loaded;
    bool usage_dirty;
    char **mcp_seed_names;
    size_t mcp_seed_count;

    bool mcp_window_adopted;

    hola_rag_index_t *card_index;
    size_t card_index_tools;
};

static char *strdup_nullsafe(const char *s) {
    return s ? strdup(s) : NULL;
}

static void string_array_append(char ***arr, size_t *count, const char *value) {
    if (!value || !*value) return;
    char **tmp = realloc(*arr, (*count + 2) * sizeof(char *));
    if (!tmp) return;
    *arr = tmp;
    (*arr)[*count] = strdup(value);
    (*count)++;
    (*arr)[*count] = NULL;
}

static void string_array_truncate(char ***arr, size_t *count, size_t keep) {
    if (!arr || !count || !*arr) return;
    if (keep > *count) keep = *count;
    for (size_t i = keep; i < *count; i++) free((*arr)[i]);
    (*arr)[keep] = NULL;
    *count = keep;
}

static bool tool_name_is_mcp(const char *name);

static mcp_usage_entry_t *mcp_usage_find(hola_convergence_run_t *run, const char *name) {
    for (size_t i = 0; i < run->mcp_usage_count; i++) {
        if (strcmp(run->mcp_usage[i].name, name) == 0) return &run->mcp_usage[i];
    }
    return NULL;
}

static mcp_usage_entry_t *mcp_usage_add(hola_convergence_run_t *run, const char *name) {
    mcp_usage_entry_t *tmp = realloc(run->mcp_usage,
                                     (run->mcp_usage_count + 1) * sizeof(*tmp));
    if (!tmp) return NULL;
    run->mcp_usage = tmp;
    mcp_usage_entry_t *e = &tmp[run->mcp_usage_count];
    e->name = strdup(name);
    if (!e->name) return NULL;
    e->count = 0;
    e->last = 0;
    run->mcp_usage_count++;
    return e;
}

static int mcp_usage_rank_cmp(const void *a, const void *b) {
    const mcp_usage_entry_t *x = a;
    const mcp_usage_entry_t *y = b;
    if (x->count != y->count) return x->count > y->count ? -1 : 1;
    if (x->last != y->last) return x->last > y->last ? -1 : 1;
    return strcmp(x->name, y->name);
}

static void mcp_usage_load(hola_convergence_run_t *run) {
    if (run->mcp_usage_loaded || !run->project_root) return;
    run->mcp_usage_loaded = true;

    char path[4096];
    if (snprintf(path, sizeof(path), "%s/.hola/mcp_usage.json", run->project_root)
        >= (int)sizeof(path))
        return;
    char *buf = hola_read_file(path, 1024 * 1024, NULL);
    if (!buf) return;
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) return;

    cJSON *tools = cJSON_GetObjectItemCaseSensitive(root, "tools");
    cJSON *row = NULL;
    if (cJSON_IsObject(tools)) cJSON_ArrayForEach(row, tools) {
        cJSON *count = cJSON_GetObjectItemCaseSensitive(row, "count");
        cJSON *last = cJSON_GetObjectItemCaseSensitive(row, "last");
        if (!row->string || !tool_name_is_mcp(row->string)) continue;
        if (!cJSON_IsNumber(count) || count->valuedouble < 1) continue;
        if (mcp_usage_find(run, row->string)) continue;
        mcp_usage_entry_t *e = mcp_usage_add(run, row->string);
        if (!e) break;
        e->count = count->valuedouble > UINT_MAX ? UINT_MAX : (unsigned)count->valuedouble;
        e->last = cJSON_IsNumber(last) ? (long)last->valuedouble : 0;
    }
    cJSON_Delete(root);
}

static void mcp_usage_record(hola_convergence_run_t *run, const char *name) {
    mcp_usage_load(run);
    mcp_usage_entry_t *e = mcp_usage_find(run, name);
    if (!e) e = mcp_usage_add(run, name);
    if (!e) return;
    if (e->count < UINT_MAX) e->count++;
    e->last = (long)time(NULL);
    run->usage_dirty = true;
}

static void mcp_usage_save(hola_convergence_run_t *run) {
    if (!run->usage_dirty || !run->project_root) return;

    char dir[4096];
    if (snprintf(dir, sizeof(dir), "%s/.hola", run->project_root) >= (int)sizeof(dir))
        return;
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) return;

    if (run->mcp_usage_count > MCP_USAGE_MAX_TOOLS) {

        qsort(run->mcp_usage, run->mcp_usage_count, sizeof(*run->mcp_usage), mcp_usage_rank_cmp);
        for (size_t i = MCP_USAGE_MAX_TOOLS; i < run->mcp_usage_count; i++)
            free(run->mcp_usage[i].name);
        run->mcp_usage_count = MCP_USAGE_MAX_TOOLS;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON *tools = cJSON_AddObjectToObject(root, "tools");
    for (size_t i = 0; i < run->mcp_usage_count; i++) {
        cJSON *row = cJSON_AddObjectToObject(tools, run->mcp_usage[i].name);
        cJSON_AddNumberToObject(row, "count", run->mcp_usage[i].count);
        cJSON_AddNumberToObject(row, "last", (double)run->mcp_usage[i].last);
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (!text) return;

    char final_path[4096 + 32];
    char tmp_path[4096 + 32];
    snprintf(final_path, sizeof(final_path), "%s/mcp_usage.json", dir);
    snprintf(tmp_path, sizeof(tmp_path), "%s/mcp_usage.json.tmp", dir);
    FILE *f = fopen(tmp_path, "wb");
    if (f) {
        bool ok = fputs(text, f) >= 0 && fputc('\n', f) != EOF;
        ok = fclose(f) == 0 && ok;
        if (ok && rename(tmp_path, final_path) == 0)
            run->usage_dirty = false;
        else
            remove(tmp_path);
    }
    free(text);
}

static void mcp_usage_free(hola_convergence_run_t *run) {
    for (size_t i = 0; i < run->mcp_usage_count; i++)
        free(run->mcp_usage[i].name);
    free(run->mcp_usage);
    hola_str_array_free(run->mcp_seed_names);
}

static bool tool_search_requested(void) {
    return hola_env_bool("HOLA_TOKEN_EFFICIENT", true) && hola_env_bool("HOLA_TOOL_SEARCH", false);
}

bool hola_convergence_mcp_deferred(const hola_convergence_policy_t *policy) {
    return tool_search_requested() ||
           hola_env_bool("HOLA_MCP_DEFER", policy ? policy->defer_mcp_tools : false);
}

hola_convergence_run_t *hola_convergence_run_start(
    const hola_convergence_policy_t *policy,
    const hola_agent_config_t *cfg,
    const char *task_text) {
    hola_convergence_run_t *run = calloc(1, sizeof(*run));
    if (!run) return NULL;

    run->policy = policy ? *policy : hola_convergence_policy_default();
    if (run->policy.mode == HOLA_CONVERGENCE_OFF) {
        run->policy.max_visible_tools = 0;
        run->policy.max_discovery_turns = 0;
        run->policy.max_unrelated_paths = 0;
        run->policy.phase_enforcement = false;
        run->policy.dynamic_tool_filtering = false;
        run->policy.stable_tool_selection = false;
        run->policy.project_grounding = false;
        run->policy.include_project_manifest = false;
        run->policy.restrict_unrelated_paths = false;
        run->policy.prefer_task_effect_tools = false;
        run->policy.allow_all_tools_when_relevant = true;
    }
    run->acceptable_completion_effects = cfg ? cfg->acceptable_completion_effects
                                              : HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_PROJECT_WRITE);
    run->task_text = strdup_nullsafe(task_text);
    if (hola_convergence_task_is_explicit_read_only(task_text)) {
        run->explicit_read_only = true;
        run->policy.require_completing_action = false;
        run->acceptable_completion_effects = 0;
    }
    run->project_root = strdup_nullsafe(cfg ? cfg->project_root : NULL);
    run->pinned_toolsets = cfg ? hola_str_array_dup((const char *const *)cfg->pinned_toolsets) : NULL;
    run->confine_to_project_root = cfg ? cfg->confine_to_project_root : false;
    run->phase = hola_convergence_guess_initial_phase(task_text,
                                                       run->acceptable_completion_effects);
    run->tool_search_requested = tool_search_requested();
    run->mcp_defer_requested = !run->tool_search_requested &&
        hola_env_bool("HOLA_MCP_DEFER", run->policy.defer_mcp_tools);
    return run;
}

void hola_convergence_run_free(hola_convergence_run_t *run) {
    if (!run) return;
    mcp_usage_save(run);
    for (unsigned i = 0; i < run->read_coverage_count; i++)
        free(run->read_coverage[i].path);
    free(run->task_text);
    hola_str_array_free(run->pinned_toolsets);
    hola_str_array_free(run->route_names);
    free(run->project_root);
    hola_str_array_free(run->read_paths);
    hola_str_array_free(run->written_paths);
    hola_str_array_free(run->stable_tool_names);
    hola_str_array_free(run->deferred_tool_names);
    mcp_usage_free(run);
    hola_rag_index_free(run->card_index);
    free(run);
}

hola_agent_phase_t hola_convergence_phase(const hola_convergence_run_t *run) {
    return run ? run->phase : HOLA_AGENT_PHASE_DISCOVER;
}

void hola_convergence_enter_phase(hola_convergence_run_t *run,
                                  hola_agent_phase_t phase) {
    if (run) run->phase = phase;
}

bool hola_convergence_run_made_progress(const hola_convergence_run_t *run) {
    return run && run->saw_progress;
}
void hola_convergence_set_plan_complete(hola_convergence_run_t *run, bool complete) {
    if (!run) return;
    run->plan_complete = complete;
}
bool hola_convergence_run_completed_action(const hola_convergence_run_t *run) {
    return run && run->saw_completion;
}
bool hola_convergence_run_project_changed(const hola_convergence_run_t *run) {
    return run && run->saw_project_write;
}
bool hola_convergence_run_external_changed(const hola_convergence_run_t *run) {
    return run && run->saw_external_write;
}
bool hola_convergence_run_verification_required(const hola_convergence_run_t *run) {
    return run && run->verification_required;
}
void hola_convergence_require_runtime_verification(hola_convergence_run_t *run) {
    if (!run) return;
    run->runtime_verification = true;
    run->runtime_verified = false;
    run->verification_required = true;

}
bool hola_convergence_run_runtime_verified(const hola_convergence_run_t *run) {
    return run && run->runtime_verified;
}
static bool passed_browser_check(const hola_tool_entry_t *entry,
                                 const cJSON *arguments,
                                 const hola_tool_result_t *result) {
    if (!entry || !arguments || !result ||
        entry->metadata.effect != HOLA_TOOL_EFFECT_SHELL_EXEC ||
        result->status != HOLA_TOOL_STATUS_SUCCESS) return false;
    const cJSON *command = cJSON_GetObjectItemCaseSensitive(arguments, "command");
    if (!cJSON_IsString(command)) return false;
    const char *cmd = command->valuestring;
    if (!(strcasestr(cmd, "playwright test") || strcasestr(cmd, "cypress run") ||
          strcasestr(cmd, "vitest --browser") || strcasestr(cmd, "test:e2e")))
        return false;
    const char *body = result->content ? result->content : "";
    if (strcasestr(body, "state: running") || strcasestr(body, "STILL RUNNING") ||
        strcasestr(body, "state: failed") || strcasestr(body, "state: timed_out"))
        return false;
    const char *exit_marker = strcasestr(body, "exit: ");
    if (exit_marker && strtol(exit_marker + 6, NULL, 10) != 0) return false;
    return strcasestr(body, "passed") != NULL;
}
bool hola_convergence_requires_completing_action(const hola_convergence_run_t *run) {
    return run ? run->policy.require_completing_action : true;
}

static const char *PATH_KEYS[] = { "path", "file", "filename", "directory", NULL };

static char *extract_path_arg(const cJSON *arguments) {
    if (!arguments) return NULL;
    for (const char **k = PATH_KEYS; *k; k++) {
        cJSON *item = cJSON_GetObjectItemCaseSensitive(arguments, *k);
        if (cJSON_IsString(item) && item->valuestring && *item->valuestring) {
            return strdup(item->valuestring);
        }
    }
    return NULL;
}

static bool path_is_within_project(const char *path, const char *root) {
    if (!path || !root) return false;
    char real_path[4096];
    char real_root[4096];
    if (!realpath(path, real_path)) strncpy(real_path, path, sizeof(real_path) - 1);
    if (!realpath(root, real_root)) strncpy(real_root, root, sizeof(real_root) - 1);
    real_path[sizeof(real_path) - 1] = '\0';
    real_root[sizeof(real_root) - 1] = '\0';
    size_t len = strlen(real_root);
    return strncmp(real_path, real_root, len) == 0 &&
           (real_path[len] == '/' || real_path[len] == '\0');
}

static void track_tool_paths(hola_convergence_run_t *run,
                             const hola_tool_entry_t *entry,
                             const hola_tool_result_t *result,
                             const cJSON *arguments) {
    if (!run || !entry) return;
    (void)result;

    char *path = extract_path_arg(arguments);
    if (!path) return;

    if (entry->metadata.effect == HOLA_TOOL_EFFECT_READ) {
        if (!hola_str_array_contains((const char *const *)run->read_paths, path))
            string_array_append(&run->read_paths, &run->read_paths_count, path);
    } else if (entry->metadata.effect == HOLA_TOOL_EFFECT_PROJECT_WRITE ||
               entry->metadata.effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE) {
        bool related = hola_str_array_contains((const char *const *)run->read_paths, path);
        if (!related && run->project_root)
            related = path_is_within_project(path, run->project_root);
        if (!related && run->unrelated_path_count < UINT_MAX)
            run->unrelated_path_count++;
        if (!hola_str_array_contains((const char *const *)run->written_paths, path))
            string_array_append(&run->written_paths, &run->written_paths_count, path);
    }

    free(path);
}

static bool response_has_tools(const hola_response_t *resp) {
    return resp && resp->tools != NULL;
}

static bool response_is_empty(const hola_response_t *resp) {
    if (!resp) return true;
    const char *content = resp->content ? resp->content : "";
    while (*content) {
        if (!isspace((unsigned char)*content)) return false;
        content++;
    }
    return true;
}

char *hola_convergence_after_response(hola_convergence_run_t *run,
                                      const hola_response_t *resp) {
    if (!run) return NULL;
    run->turn_count++;

    if (run->phase == HOLA_AGENT_PHASE_FINAL) return NULL;

    if (response_has_tools(resp) || !response_is_empty(resp)) return NULL;

    if (run->policy.max_convergence_nudges > 0 &&
        run->nudge_count >= run->policy.max_convergence_nudges)
        return NULL;
    run->consecutive_readonly_turns++;
    run->nudge_count++;
    return strdup("Your last reply was empty. Reply now with your final answer.");
}

static uint64_t exploration_signature(const hola_tool_entry_t *entry,
                                      const cJSON *arguments) {

    uint64_t h = UINT64_C(1469598103934665603);
    const unsigned char *p = (const unsigned char *)(entry && entry->name ? entry->name : "");
    for (; *p; p++) { h ^= *p; h *= UINT64_C(1099511628211); }
    h ^= (unsigned char)'|'; h *= UINT64_C(1099511628211);

    char *json = arguments ? cJSON_PrintUnformatted((cJSON *)arguments) : NULL;
    const char *arg_text = json ? json : "{}";
    for (p = (const unsigned char *)arg_text; *p; p++) {
        h ^= *p;
        h *= UINT64_C(1099511628211);
    }
    free(json);
    return h ? h : UINT64_C(1);
}

static bool exploration_signature_seen_recently(hola_convergence_run_t *run,
                                                const hola_tool_entry_t *entry,
                                                const cJSON *arguments) {
    if (!run || !entry) return false;
    uint64_t sig = exploration_signature(entry, arguments);
    for (unsigned i = 0; i < run->recent_exploration_count; i++) {
        if (run->recent_exploration_signatures[i] == sig)
            return true;
    }

    if (run->recent_exploration_count < EXPLORATION_SIGNATURE_WINDOW) {
        run->recent_exploration_signatures[run->recent_exploration_count++] = sig;
        if (run->recent_exploration_count == EXPLORATION_SIGNATURE_WINDOW)
            run->recent_exploration_next = 0;
    } else {
        run->recent_exploration_signatures[run->recent_exploration_next] = sig;
        run->recent_exploration_next =
            (run->recent_exploration_next + 1) % EXPLORATION_SIGNATURE_WINDOW;
    }
    return false;
}

static void reset_exploration_cycle(hola_convergence_run_t *run,
                                    bool clear_recent_signatures) {
    if (!run) return;
    run->consecutive_readonly_turns = 0;
    if (clear_recent_signatures) {
        for (unsigned i = 0; i < run->read_coverage_count; i++) {
            free(run->read_coverage[i].path);
            run->read_coverage[i].path = NULL;
        }
        run->read_coverage_count = run->read_coverage_next = 0;
        memset(run->recent_redundant_reads, 0,
               sizeof(run->recent_redundant_reads));
        run->recent_read_count = 0;
        run->recent_read_next = 0;
        run->redundant_reads_in_window = 0;
        run->redundant_reads_after_nudge = 0;
        run->redundant_read_nudged = false;
        memset(run->recent_exploration_signatures, 0,
               sizeof(run->recent_exploration_signatures));
        run->recent_exploration_count = 0;
        run->recent_exploration_next = 0;
    }
}

static void record_read_redundancy(hola_convergence_run_t *run, bool redundant) {
    unsigned slot = run->recent_read_next;
    if (run->recent_read_count < READ_REDUNDANCY_WINDOW)
        run->recent_read_count++;
    else
        run->redundant_reads_in_window -= run->recent_redundant_reads[slot];
    run->recent_redundant_reads[slot] = redundant ? 1 : 0;
    run->redundant_reads_in_window += redundant ? 1 : 0;
    run->recent_read_next = (slot + 1) % READ_REDUNDANCY_WINDOW;
    if (redundant && run->redundant_read_nudged &&
        run->redundant_reads_after_nudge < UINT_MAX)
        run->redundant_reads_after_nudge++;
}

static void observe_read_coverage(hola_convergence_run_t *run,
                                  const hola_tool_entry_t *entry,
                                  const hola_tool_result_t *result,
                                  const cJSON *arguments) {
    if (!entry || strcmp(entry->name, "read_file") != 0 ||
        !result || !result->content || !arguments) return;
    const cJSON *path = cJSON_GetObjectItemCaseSensitive(arguments, "path");
    if (!cJSON_IsString(path) || !path->valuestring) return;
    const char *range = strstr(result->content, " (lines ");
    unsigned first = 0, last = 0;
    if (!range || sscanf(range, " (lines %u-%u", &first, &last) != 2 ||
        first == 0 || last < first) return;

    uint64_t covered = (uint64_t)first - 1;
    bool advanced;
    do {
        advanced = false;
        for (unsigned i = 0; i < run->read_coverage_count; i++) {
            read_coverage_t *r = &run->read_coverage[i];
            if (r->path && strcmp(r->path, path->valuestring) == 0 &&
                r->first <= covered + 1 && r->last > covered) {
                covered = r->last;
                advanced = true;
            }
        }
    } while (advanced && covered < last);
    if (covered >= last) {
        record_read_redundancy(run, true);
        return;
    }

    record_read_redundancy(run, false);
    unsigned slot;
    if (run->read_coverage_count < READ_COVERAGE_WINDOW) {
        slot = run->read_coverage_count++;
    } else {
        slot = run->read_coverage_next;
        free(run->read_coverage[slot].path);
        run->read_coverage_next = (slot + 1) % READ_COVERAGE_WINDOW;
    }
    run->read_coverage[slot] = (read_coverage_t){
        .path = strdup(path->valuestring), .first = first, .last = last
    };
}

static const char *const SHELL_TASK_OPS[] = {
    "git", "commit", "push", "pull", "merge", "rebase", "install", "deploy",
    "restart", "docker", "systemctl", "npm", "pip", "cargo", "make", NULL
};
static const char *const FILE_EDIT_VERBS[] = {
    "write", "edit", "fix", "update", "implement", "refactor", "patch",
    "modify", "rewrite", "rename", "change", NULL
};

static bool shell_task_completed_by(const hola_convergence_run_t *run,
                                    const hola_tool_metadata_t *meta,
                                    const cJSON *arguments) {
    if (!run || !run->task_text || !meta || !arguments) return false;
    if (meta->effect != HOLA_TOOL_EFFECT_SHELL_EXEC || !meta->counts_as_progress) return false;
    if (task_has_any(run->task_text, (const char **)FILE_EDIT_VERBS)) return false;
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(arguments, "command");
    if (!cJSON_IsString(cmd) || !cmd->valuestring) return false;
    for (const char *const *op = SHELL_TASK_OPS; *op; op++)
        if (strcasestr(run->task_text, *op) && strcasestr(cmd->valuestring, *op))
            return true;
    return false;
}

static bool completion_matches_task(const hola_convergence_run_t *run,
                                    const hola_tool_metadata_t *meta) {
    if (!run || !meta) return false;
    if (!meta->counts_as_completion) return false;
    return (run->acceptable_completion_effects & HOLA_EFFECT_MASK(meta->effect)) != 0;
}

static unsigned tool_search_lease_builds(void);

static void clear_progress_budget(hola_convergence_run_t *run) {
    run->readonly_since_progress = 0;
    run->stagnation_nudge_count = 0;
    run->readonly_loop_nudge_count = 0;
    run->readonly_since_loop_nudge = 0;
}

void hola_convergence_after_tool(hola_convergence_run_t *run,
                                 const hola_tool_entry_t *entry,
                                 const hola_tool_result_t *result,
                                 const cJSON *arguments) {
    if (!run || !entry || !result) return;

    if (entry->name && tool_name_is_mcp(entry->name) && run->project_root)
        mcp_usage_record(run, entry->name);
    if (result->status != HOLA_TOOL_STATUS_SUCCESS) return;

    const hola_tool_metadata_t *meta = &entry->metadata;

    switch (meta->effect) {
        case HOLA_TOOL_EFFECT_PROJECT_WRITE:
        case HOLA_TOOL_EFFECT_EXTERNAL_WRITE:
            clear_progress_budget(run);
            break;
        case HOLA_TOOL_EFFECT_READ:
        case HOLA_TOOL_EFFECT_UNKNOWN:
        case HOLA_TOOL_EFFECT_SHELL_EXEC:
            if (meta->counts_as_completion) {
                clear_progress_budget(run);
            } else if (run->readonly_since_progress < UINT_MAX) {
                run->readonly_since_progress++;
            }
            break;
        default:
            break;
    }

    if (run->tool_search_active && run->deferred_tool_count > run->deferred_seed_count) {
        for (size_t i = run->deferred_seed_count; i < run->deferred_tool_count; i++) {
            if (run->deferred_tool_names[i] &&
                !strcmp(run->deferred_tool_names[i], entry->name)) {
                run->deferred_search_lease_builds = tool_search_lease_builds();
                break;
            }
        }
    }

    if (meta->counts_as_progress)
        run->saw_progress = true;

    if (completion_matches_task(run, meta) ||
        shell_task_completed_by(run, meta, arguments))
        run->saw_completion = true;

    if (meta->effect == HOLA_TOOL_EFFECT_PROJECT_WRITE)
        run->saw_project_write = true;
    if (meta->effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE)
        run->saw_external_write = true;

    if (meta->requires_verification &&
        (meta->effect == HOLA_TOOL_EFFECT_PROJECT_WRITE ||
         meta->effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE))
        run->verification_required = true;

    if (run->policy.restrict_unrelated_paths)
        track_tool_paths(run, entry, result, arguments);

    bool changed_state =
        meta->effect == HOLA_TOOL_EFFECT_PROJECT_WRITE ||
        meta->effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE ||
        meta->effect == HOLA_TOOL_EFFECT_SKILL_WRITE;
    if (changed_state) {
        reset_exploration_cycle(run, true);
    } else if (meta->effect == HOLA_TOOL_EFFECT_READ ||
               meta->effect == HOLA_TOOL_EFFECT_UNKNOWN) {
        observe_read_coverage(run, entry, result, arguments);
        bool repeated = exploration_signature_seen_recently(run, entry, arguments);
        if (repeated) {
            if (run->consecutive_readonly_turns < UINT_MAX)
                run->consecutive_readonly_turns++;
        } else {
            reset_exploration_cycle(run, false);
        }
        if (run->readonly_since_loop_nudge < UINT_MAX)
            run->readonly_since_loop_nudge++;
        if (meta->effect == HOLA_TOOL_EFFECT_READ) run->discovery_turns++;
    } else {

        reset_exploration_cycle(run, false);
    }

    if (run->phase == HOLA_AGENT_PHASE_DISCOVER) {
        if (meta->effect != HOLA_TOOL_EFFECT_READ ||
            (run->policy.max_discovery_turns > 0 &&
             run->discovery_turns >= run->policy.max_discovery_turns)) {
            run->phase = HOLA_AGENT_PHASE_ACT;
        }
    }

    bool mutation =
        meta->effect == HOLA_TOOL_EFFECT_PROJECT_WRITE ||
        meta->effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE;

    if (mutation && meta->requires_verification) {
        run->verification_required = true;
        if (run->runtime_verification) run->runtime_verified = false;
        run->phase = HOLA_AGENT_PHASE_VERIFY;
        return;
    }

    bool verification_candidate = run->verification_required &&
        meta->counts_as_progress &&
        (meta->effect == HOLA_TOOL_EFFECT_SHELL_EXEC ||
         meta->effect == HOLA_TOOL_EFFECT_READ);
    if (verification_candidate) {
        const char *body = result->content ? result->content : "";
        bool still_running =
            strcasestr(body, "state: running") != NULL ||
            strcasestr(body, "STILL RUNNING") != NULL;
        bool terminal_failure =
            strcasestr(body, "state: failed") != NULL ||
            strcasestr(body, "state: timed_out") != NULL ||
            strcasestr(body, "HARD TIMEOUT") != NULL;
        bool nonzero_exit = false;
        const char *exit_marker = strcasestr(body, "exit: " );
        if (exit_marker) {
            char *end = NULL;
            long code = strtol(exit_marker + 6, &end, 10);
            if (end != exit_marker + 6 && code != 0) nonzero_exit = true;
        }

        if (still_running) {

            run->phase = HOLA_AGENT_PHASE_VERIFY;
        } else if (terminal_failure || nonzero_exit) {

            run->phase = HOLA_AGENT_PHASE_ACT;
        } else if (run->runtime_verification &&
                   !passed_browser_check(entry, arguments, result)) {

            run->phase = HOLA_AGENT_PHASE_VERIFY;
        } else {
            run->verification_required = false;
            if (run->runtime_verification) run->runtime_verified = true;
            run->phase = run->saw_completion
                ? HOLA_AGENT_PHASE_FINAL : HOLA_AGENT_PHASE_ACT;
        }
        return;
    }

    if (run->phase == HOLA_AGENT_PHASE_ACT &&
        run->saw_completion && !run->verification_required)
        run->phase = HOLA_AGENT_PHASE_FINAL;
}

typedef struct {
    const hola_tool_entry_t *entry;
    int score;
} ranked_tool_t;

static bool is_exploration_toolset(const hola_tool_entry_t *entry) {
    return entry->toolset &&
           (strcmp(entry->toolset, "fs") == 0 ||
            strcmp(entry->toolset, "search") == 0);
}

static int score_tool_for_phase(const hola_tool_entry_t *entry,
                                hola_agent_phase_t phase) {
    switch (phase) {
        case HOLA_AGENT_PHASE_DISCOVER:
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_READ) {
                return is_exploration_toolset(entry) ? 5 : 3;
            }
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_PLAN_WRITE) return 1;
            return 0;
        case HOLA_AGENT_PHASE_ACT:
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_PROJECT_WRITE) return 4;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_SHELL_EXEC) return 3;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_EXTERNAL_WRITE) return 3;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_MEMORY_WRITE) return 2;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_PLAN_WRITE) return 1;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_READ) return 0;
            return 1;
        case HOLA_AGENT_PHASE_VERIFY:
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_SHELL_EXEC) return 4;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_READ) return 2;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_PROJECT_WRITE) return 1;
            return 0;
        case HOLA_AGENT_PHASE_FINAL:
            return 0;
    }
    return 0;
}

static int score_tool_for_stable_run(const hola_tool_entry_t *entry,
                                     hola_agent_phase_t phase) {
    static const char *names[] = {
        "project_search", "file_outline", "read_file", "list_dir", "search_code",
        "run_command", "edit_file", "write_file", "apply_patch", "git_diff"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (entry->name && strcmp(entry->name, names[i]) == 0)
            return 100 - (int)i;
    }
    return score_tool_for_phase(entry, phase);
}

static bool task_contains(const hola_convergence_run_t *run, const char *word) {
    return run && run->task_text && word && strcasestr(run->task_text, word);
}

static int score_tool_for_task(const hola_convergence_run_t *run,
                               const hola_tool_entry_t *entry) {
    if (!run || !entry || !entry->name) return 0;
    int bonus = 0;
    const char *set = entry->toolset ? entry->toolset : "";
    const char *name = entry->name;

    if ((task_contains(run, "bug") || task_contains(run, "code") ||
         task_contains(run, "file") || task_contains(run, "source") ||
         task_contains(run, "function")) &&
        (strcmp(set, "fs") == 0 || strcmp(set, "search") == 0))
        bonus += 5;
    if ((task_contains(run, "test") || task_contains(run, "build") ||
         task_contains(run, "run") || task_contains(run, "command")) &&
        (strstr(set, "shell") || strcmp(name, "run_command") == 0))
        bonus += 4;
    if ((task_contains(run, "git") || task_contains(run, "branch") ||
         task_contains(run, "commit") || task_contains(run, "diff")) &&
        (strstr(set, "git") || strstr(name, "git_")))
        bonus += 5;
    if ((task_contains(run, "github") || task_contains(run, "pull request") ||
         task_contains(run, "issue") || task_contains(run, " pr ")) &&
        (strstr(set, "github") || strstr(name, "github")))
        bonus += 6;
    if ((task_contains(run, "web") || task_contains(run, "url") ||
         task_contains(run, "latest") || task_contains(run, "documentation")) &&
        (strstr(set, "web") || strstr(name, "web") || strstr(name, "fetch")))
        bonus += 4;
    if ((task_contains(run, "binance") || task_contains(run, "position") ||
         task_contains(run, "order") || task_contains(run, "market")) &&
        (strcasestr(set, "binance") || strcasestr(name, "binance")))
        bonus += 6;
    if ((task_contains(run, "image") || task_contains(run, "photo")) &&
        (strcasestr(set, "image") || strcasestr(set, "foto") ||
         strcasestr(name, "image")))
        bonus += 5;
    return bonus;
}

static unsigned tool_search_env_uint(const char *name, unsigned fallback,
                                     unsigned min_value, unsigned max_value) {
    const char *v = getenv(name);
    if (!v || !*v) return fallback;
    char *end = NULL;
    unsigned long n = strtoul(v, &end, 10);
    if (end == v || *end != '\0' || n < min_value || n > max_value)
        return fallback;
    return (unsigned)n;
}

static unsigned tool_search_threshold(void) {
    return tool_search_env_uint("HOLA_TOOL_SEARCH_THRESHOLD", 32, 1, 10000);
}

static unsigned tool_search_seed_limit(void) {
    return tool_search_env_uint("HOLA_TOOL_SEARCH_SEED_TOOLS", 8, 2, 32);
}

static unsigned tool_search_lease_builds(void) {

    return tool_search_env_uint("HOLA_TOOL_SEARCH_LEASE_TURNS", 32, 1, 1000);
}

static bool tool_is_mcp(const cJSON *item) {
    const cJSON *ts = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "x-toolset");
    return cJSON_IsString(ts) && strncmp(ts->valuestring, "mcp:", 4) == 0;
}

static bool tool_name_is_mcp(const char *name) {
    return name && strncmp(name, "mcp_", 4) == 0;
}

static unsigned mcp_defer_threshold(void) {
    return tool_search_env_uint("HOLA_MCP_DEFER_THRESHOLD", 8, 1, 10000);
}

static const cJSON *find_tool_item(const cJSON *tools, const char *name) {
    const cJSON *item;
    cJSON_ArrayForEach(item, tools) {
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "function");
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) return item;
    }
    return NULL;
}

static const char *const k_lookup_tools_first[] = {
    "project_search", "file_outline", "includes", NULL
};

static bool is_lookup_tool_first(const cJSON *item) {
    const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "function");
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name");
    if (!cJSON_IsString(nm)) return false;
    for (size_t i = 0; k_lookup_tools_first[i]; i++)
        if (strcmp(nm->valuestring, k_lookup_tools_first[i]) == 0) return true;
    return false;
}

static void add_local_tools_in_order(cJSON *out, const cJSON *all) {
    for (size_t i = 0; k_lookup_tools_first[i]; i++) {
        const cJSON *it = find_tool_item(all, k_lookup_tools_first[i]);
        if (it && !tool_is_mcp(it)) cJSON_AddItemToArray(out, cJSON_Duplicate(it, 1));
    }
    const cJSON *it;
    cJSON_ArrayForEach(it, all) {
        if (tool_is_mcp(it) || is_lookup_tool_first(it)) continue;
        cJSON_AddItemToArray(out, cJSON_Duplicate(it, 1));
    }
}

static cJSON *order_tools_for_request(cJSON *all) {
    cJSON *out = cJSON_CreateArray();
    add_local_tools_in_order(out, all);
    const cJSON *it;
    cJSON_ArrayForEach(it, all) {
        if (tool_is_mcp(it)) cJSON_AddItemToArray(out, cJSON_Duplicate(it, 1));
    }
    cJSON_Delete(all);
    return out;
}

static const cJSON *find_mcp_catalog_item(const cJSON *all, const char *name) {
    const cJSON *item = find_tool_item(all, name);
    return item && tool_is_mcp(item) ? item : NULL;
}

void hola_convergence_adopt_mcp_window(hola_convergence_run_t *run,
                                       const char *const *names) {
    if (!run || !names || !names[0]) return;
    for (size_t i = 0; names[i]; i++) {
        if (!hola_str_array_contains((const char *const *)run->mcp_seed_names, names[i]))
            string_array_append(&run->mcp_seed_names, &run->mcp_seed_count, names[i]);
    }
    run->mcp_window_adopted = true;
}

static const char *const k_route_always[] = { "ask_user", "project_search", "file_outline", NULL };

void hola_convergence_route(hola_convergence_run_t *run, hola_tool_registry_t *registry,
                            const char *const *window, const char *const *picks) {
    if (!run || !registry) return;
    hola_str_array_free(run->route_names);
    run->route_names = NULL;
    run->route_count = 0;
    if (window && window[0]) {
        for (size_t i = 0; window[i]; i++)
            if (!hola_str_array_contains((const char *const *)run->route_names, window[i]))
                string_array_append(&run->route_names, &run->route_count, window[i]);
    } else {
        for (size_t i = 0; k_route_always[i]; i++)
            if (hola_tool_registry_lookup(registry, k_route_always[i]))
                string_array_append(&run->route_names, &run->route_count, k_route_always[i]);
    }
    if (run->pinned_toolsets && run->pinned_toolsets[0]) {
        size_t n = 0;
        hola_tool_entry_t **snap = hola_tool_registry_snapshot(registry, &n);
        for (size_t i = 0; snap && i < n; i++) {
            const hola_tool_entry_t *e = snap[i];
            if (e->toolset && hola_toolset_allowed(e->toolset, (const char **)run->pinned_toolsets, NULL) &&
                !hola_str_array_contains((const char *const *)run->route_names, e->name))
                string_array_append(&run->route_names, &run->route_count, e->name);
        }
        hola_tool_registry_snapshot_free(snap);
    }
    for (size_t i = 0; picks && picks[i]; i++)
        if (hola_tool_registry_lookup(registry, picks[i]) &&
            !hola_str_array_contains((const char *const *)run->route_names, picks[i]))
            string_array_append(&run->route_names, &run->route_count, picks[i]);
    run->routed = true;
    run->tool_search_active = true;
}

bool hola_convergence_routed(const hola_convergence_run_t *run) {
    return run && run->routed;
}

char **hola_convergence_route_window(const hola_convergence_run_t *run) {
    if (!run || !run->routed) return NULL;
    char **out = NULL;
    size_t n = 0;
    for (size_t i = 0; i < run->route_count; i++)
        string_array_append(&out, &n, run->route_names[i]);
    for (size_t i = 0; i < run->deferred_tool_count; i++)
        if (!hola_str_array_contains((const char *const *)out, run->deferred_tool_names[i]))
            string_array_append(&out, &n, run->deferred_tool_names[i]);
    return out;
}

unsigned hola_convergence_route_misses(const hola_convergence_run_t *run) {
    if (!run || !run->routed) return 0;
    unsigned misses = 0;
    for (size_t i = 0; i < run->deferred_tool_count; i++)
        if (!hola_str_array_contains((const char *const *)run->route_names, run->deferred_tool_names[i]))
            misses++;
    return misses;
}

char **hola_convergence_mcp_window(const hola_convergence_run_t *run) {
    if (!run || !run->mcp_only) return NULL;
    char **out = NULL;
    size_t n = 0;
    for (size_t i = 0; i < run->mcp_seed_count; i++)
        string_array_append(&out, &n, run->mcp_seed_names[i]);
    for (size_t i = 0; i < run->deferred_tool_count; i++) {
        if (!hola_str_array_contains((const char *const *)out, run->deferred_tool_names[i]))
            string_array_append(&out, &n, run->deferred_tool_names[i]);
    }
    return out;
}

static void mcp_seeds_compute(hola_convergence_run_t *run, const cJSON *all) {
    unsigned limit = tool_search_env_uint("HOLA_MCP_SEED", 3, 0, 8);
    unsigned min_count = tool_search_env_uint("HOLA_MCP_SEED_MIN", 2, 1, 10000);
    if (limit == 0 || !run->project_root) return;

    mcp_usage_load(run);
    if (run->mcp_usage_count == 0) return;
    qsort(run->mcp_usage, run->mcp_usage_count, sizeof(*run->mcp_usage), mcp_usage_rank_cmp);
    for (size_t i = 0; i < run->mcp_usage_count && run->mcp_seed_count < limit; i++) {
        const mcp_usage_entry_t *e = &run->mcp_usage[i];
        if (e->count < min_count) break;
        if (find_mcp_catalog_item(all, e->name))
            string_array_append(&run->mcp_seed_names, &run->mcp_seed_count, e->name);
    }
}

static cJSON *build_mcp_search_schema(const cJSON *all) {
    char servers[512] = "";
    size_t used = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, all) {
        if (!tool_is_mcp(item)) continue;
        const cJSON *ts = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "x-toolset");
        const char *server = ts->valuestring + 4;
        size_t n = strlen(server);
        bool seen = false;
        for (const char *p = servers; (p = strstr(p, server)) != NULL; p++) {
            bool start = p == servers || p[-1] == ' ';
            if (start && (p[n] == ',' || p[n] == '\0')) { seen = true; break; }
        }
        if (seen || used + n + 3 >= sizeof(servers)) continue;
        used += (size_t)snprintf(servers + used, sizeof(servers) - used, "%s%s", used ? ", " : "", server);
    }
    cJSON *schema = cJSON_CreateObject();
    cJSON *fn = cJSON_AddObjectToObject(schema, "function");
    cJSON_AddStringToObject(schema, "type", "function");
    cJSON_AddStringToObject(fn, "name", "tool_search");
    char desc[900];
    snprintf(desc, sizeof(desc),
             "MCP tools are not listed to save tokens. Search them by capability or server name to load their schemas "
             "for this task; a tool whose exact name you know can also be called directly. MCP servers: %s.",
             used ? servers : "none");
    cJSON_AddStringToObject(fn, "description", desc);
    cJSON *params = cJSON_AddObjectToObject(fn, "parameters");
    cJSON_AddStringToObject(params, "type", "object");
    cJSON *props = cJSON_AddObjectToObject(params, "properties");
    cJSON *q = cJSON_AddObjectToObject(props, "query");
    cJSON_AddStringToObject(q, "type", "string");
    cJSON_AddStringToObject(q, "description", "Capability or tool to find, for example market data, pull request, or image generation");
    cJSON *l = cJSON_AddObjectToObject(props, "limit");
    cJSON_AddStringToObject(l, "type", "integer");
    cJSON_AddNumberToObject(l, "minimum", 1);
    cJSON_AddNumberToObject(l, "maximum", 12);
    cJSON_AddStringToObject(l, "description", "Maximum matching tools to load; default 6");
    cJSON *req = cJSON_AddArrayToObject(params, "required");
    cJSON_AddItemToArray(req, cJSON_CreateString("query"));
    return schema;
}

static cJSON *build_tool_search_schema(void) {
    return cJSON_Parse(
        "{\"type\":\"function\",\"function\":{"
        "\"name\":\"tool_search\","
        "\"description\":\"Search the deferred tool catalog by capability, name, or toolset and load matching tools for this task. Use this when the capability you need is not currently loaded. Loaded tools remain available for the rest of the task.\","
        "\"parameters\":{\"type\":\"object\",\"properties\":{"
        "\"query\":{\"type\":\"string\",\"description\":\"Capability or tool to find, for example github pull request, binance market data, or image generation\"},"
        "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":12,\"description\":\"Maximum matching tools to load; default 6\"}"
        "},\"required\":[\"query\"]}}}");
}

bool hola_convergence_tool_search_enabled(const hola_convergence_run_t *run) {
    return run && run->tool_search_active;
}

bool hola_convergence_tool_is_loaded(const hola_convergence_run_t *run,
                                     const char *tool_name) {
    if (!run || !tool_name) return false;
    if (!run->tool_search_active) return true;
    if (strcmp(tool_name, "tool_search") == 0) return true;
    if (run->routed && hola_str_array_contains((const char *const *)run->route_names, tool_name)) return true;
    if (run->mcp_only && !tool_name_is_mcp(tool_name)) return true;
    if (run->mcp_only && hola_str_array_contains((const char *const *)run->mcp_seed_names, tool_name)) return true;
    return hola_str_array_contains((const char *const *)run->deferred_tool_names, tool_name);
}

bool hola_convergence_tool_load_exact(hola_convergence_run_t *run,
                                      const char *tool_name) {
    if (!run || !tool_name || !*tool_name) return false;
    if (!run->tool_search_active || strcmp(tool_name, "tool_search") == 0)
        return true;
    if (!hola_str_array_contains((const char *const *)run->deferred_tool_names, tool_name))
        string_array_append(&run->deferred_tool_names,
                            &run->deferred_tool_count, tool_name);
    if (!hola_str_array_contains((const char *const *)run->deferred_tool_names, tool_name))
        return false;
    run->deferred_search_lease_builds = tool_search_lease_builds();
    return true;
}

typedef struct tool_search_hit {
    cJSON *item;
    const char *name;
    int score;
} tool_search_hit_t;

static int compare_tool_search_hits(const void *a, const void *b) {
    const tool_search_hit_t *ha = a;
    const tool_search_hit_t *hb = b;
    if (hb->score != ha->score) return hb->score - ha->score;
    return strcmp(ha->name ? ha->name : "", hb->name ? hb->name : "");
}

typedef struct tool_synonym {
    const char *word;
    const char *expansion;
} tool_synonym_t;

static const tool_synonym_t tool_synonyms[] = {
    { "active", "open outstanding pending current" },
    { "outstanding", "open interest contracts" },
    { "stop", "cancel" },
    { "abort", "cancel" },
    { "revoke", "cancel" },
    { "canceled", "cancel" },
    { "cancelled", "cancel" },
    { "remove", "delete cancel" },
    { "delete", "remove cancel" },
    { "create", "place new add" },
    { "place", "create new submit" },
    { "add", "create new" },
    { "buy", "order new" },
    { "sell", "order new" },
    { "update", "modify change edit" },
    { "modify", "update change edit" },
    { "set", "update configure" },
    { "send", "transfer" },
    { "move", "transfer" },
    { "transfer", "move send" },
    { "payback", "repay" },
    { "repay", "payback loan" },
    { "borrow", "loan credit" },
    { "loan", "borrow credit" },
    { "credit", "loan borrow" },
    { "leverage", "leverage margin" },
    { "margin", "margin type" },
    { "deposit", "deposit address" },
    { "receive", "deposit address" },
    { "address", "deposit" },
    { "withdrawal", "withdraw transfer" },
    { "fee", "commission rate cost" },
    { "commission", "fee rate" },
    { "cost", "fee commission" },
    { "rate", "price ticker" },
    { "price", "ticker latest quote" },
    { "quote", "price ticker latest" },
    { "latest", "current price" },
    { "liquidity", "depth order book bids asks" },
    { "book", "depth order bids asks" },
    { "depth", "order book bids asks" },
    { "bids", "depth book" },
    { "asks", "depth book" },
    { "pair", "symbol exchange info" },
    { "pairs", "symbol exchange info" },
    { "instruments", "symbol exchange info" },
    { "market", "symbol exchange info" },
    { "markets", "symbol exchange info" },
    { "symbol", "exchange info" },
    { "tickers", "symbol exchange info" },
    { "candle", "klines candlestick ohlc" },
    { "candlestick", "klines ohlc chart" },
    { "chart", "klines candlestick ohlc" },
    { "ohlc", "candlestick klines open high low close" },
    { "klines", "candlestick ohlc" },
    { "history", "log past records" },
    { "balance", "account wallet funds" },
    { "equity", "balance account" },
    { "funds", "balance wallet" },
    { "holdings", "balance wallet asset" },
    { "wallet", "balance account" },
    { "positions", "position risk" },
    { "position", "risk exposure" },
    { "exposure", "position risk" },
    { "pnl", "income history realized" },
    { "profit", "income realized pnl" },
    { "loss", "income realized pnl" },
    { "income", "profit loss pnl" },
    { "dividend", "income distribution" },
    { "trades", "trade history executions fills" },
    { "executions", "trades fills" },
    { "fills", "trades executions history" },
    { "filled", "trades fills executions" },
    { "ratio", "long short" },
    { "sentiment", "ratio long short bias" },
    { "bias", "ratio long short" },
    { "contracts", "open interest" },
    { "contract", "open interest futures" },
    { "futures", "perpetual contract" },
    { "perpetual", "futures funding" },
    { "funding", "funding rate" },
    { "ping", "connectivity latency" },
    { "latency", "ping connectivity status time" },
    { "reachable", "ping connectivity status" },
    { "alive", "ping status" },
    { "health", "ping status uptime" },
    { "connectivity", "ping status" },
    { "status", "health ping" },
    { "clock", "server time" },
    { "time", "server clock" },
    { "user", "account" },
    { "account", "user profile" },
    { "permissions", "api key permissions" },
    { "key", "api key credentials" },
    { "subaccount", "sub account" },
    { "info", "information details" },
    { "summary", "snapshot account" },
    { "snapshot", "summary account" },
    { "size", "quantity amount" },
    { "quantity", "amount size" },
};

static const char *tool_stop_words[] = {
    "a", "an", "the", "my", "of", "for", "me", "what", "is", "are", "to", "i",
    "can", "please", "show", "give", "list", "get", "fetch", "view", "display",
    "check", "do", "does", "how", "which", "that", "this", "on", "in", "with",
    "it", "we", "you", "your", "our", "at", "by", "or", "and", "from", NULL,
};

#define TOOL_EXPAND_MAX 400
#define TOOL_WORD_MAX 64

static const char *tool_next_word(const char *p, size_t *len) {
    while (*p && !isalnum((unsigned char)*p)) p++;
    if (!*p) {
        *len = 0;
        return NULL;
    }
    const char *start = p;
    while (isalnum((unsigned char)*p)) p++;
    *len = (size_t)(p - start);
    return start;
}

static bool tool_word_is(const char *word, size_t len, const char *want) {
    return strlen(want) == len && strncasecmp(word, want, len) == 0;
}

static bool tool_stop_word(const char *word, size_t len) {
    for (const char **s = tool_stop_words; *s; s++) {
        if (tool_word_is(word, len, *s)) return true;
    }
    return false;
}

static const char *tool_synonym_for(const char *word, size_t len) {
    for (size_t i = 0; i < sizeof(tool_synonyms) / sizeof(tool_synonyms[0]); i++) {
        if (tool_word_is(word, len, tool_synonyms[i].word)) return tool_synonyms[i].expansion;
    }
    return NULL;
}

static bool tool_text_has_word(const char *text, const char *word, size_t len) {
    const char *w;
    size_t wl;
    for (const char *p = text; (w = tool_next_word(p, &wl)) != NULL; p = w + wl) {
        if (wl == len && strncasecmp(w, word, len) == 0) return true;
    }
    return false;
}

static char *tool_query_expand(const char *query) {
    if (!query) return NULL;
    size_t qlen = strlen(query);
    char *out = malloc(qlen + TOOL_EXPAND_MAX + 2);
    if (!out) return NULL;
    memcpy(out, query, qlen + 1);
    size_t used = qlen;
    size_t added = 0;
    const char *w;
    size_t wl;
    for (const char *p = query; (w = tool_next_word(p, &wl)) != NULL; p = w + wl) {
        if (wl > TOOL_WORD_MAX || tool_stop_word(w, wl)) continue;
        const char *exp = tool_synonym_for(w, wl);
        if (!exp && wl > 3 && (w[wl - 1] == 's' || w[wl - 1] == 'S'))
            exp = tool_synonym_for(w, wl - 1);
        if (!exp) continue;
        const char *e;
        size_t el;
        for (const char *q = exp; (e = tool_next_word(q, &el)) != NULL; q = e + el) {
            if (tool_text_has_word(out, e, el)) continue;
            if (added + el + 1 > TOOL_EXPAND_MAX) break;
            out[used++] = ' ';
            memcpy(out + used, e, el);
            used += el;
            out[used] = '\0';
            added += el + 1;
        }
    }
    out[used] = '\0';
    return out;
}

static int tool_token_score(const char *tok, const char *name,
                            const char *toolset, const char *description) {
    int score = 0;
    if (name && strcasestr(name, tok)) score += 12;
    if (toolset && strcasestr(toolset, tok)) score += 9;
    if (description && strcasestr(description, tok)) score += 3;
    return score;
}

static int tool_search_match_score(const char *query, const char *expanded,
                                   const char *name, const char *toolset,
                                   const char *description) {
    if (!query || !*query) return 0;
    int score = 0;
    if (name && strcasestr(name, query)) score += 40;
    if (toolset && strcasestr(toolset, query)) score += 30;
    if (description && strcasestr(description, query)) score += 15;

    char *copy = strdup(query);
    if (!copy) return score;
    for (char *p = copy; *p; p++) {
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-') *p = ' ';
    }
    char *save = NULL;
    for (char *tok = strtok_r(copy, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
        if (strlen(tok) < 2) continue;
        score += tool_token_score(tok, name, toolset, description);
    }
    free(copy);

    if (expanded && strlen(expanded) > strlen(query)) {
        const char *w;
        size_t wl;
        for (const char *p = expanded + strlen(query);
             (w = tool_next_word(p, &wl)) != NULL; p = w + wl) {
            if (wl < 2 || wl >= TOOL_WORD_MAX || tool_stop_word(w, wl)) continue;
            char tok[TOOL_WORD_MAX];
            memcpy(tok, w, wl);
            tok[wl] = '\0';
            score += tool_token_score(tok, name, toolset, description);
        }
    }
    return score;
}

static cJSON *find_mcp_server_row(cJSON *servers, const char *name) {
    cJSON *row;
    cJSON_ArrayForEach(row, servers) {
        cJSON *n = cJSON_GetObjectItemCaseSensitive(row, "name");
        if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0) return row;
    }
    return NULL;
}

static bool mcp_directory_query(const char *query) {
    return query && strcasestr(query, "mcp") && strcasestr(query, "server");
}

static void add_mcp_server_match(cJSON *servers, const char *server,
                                 const char *tool_name) {
    if (!servers || !server || !*server) return;
    cJSON *row = find_mcp_server_row(servers, server);
    if (!row) {
        row = cJSON_CreateObject();
        cJSON_AddStringToObject(row, "name", server);
        char toolset[256];
        snprintf(toolset, sizeof(toolset), "mcp:%s", server);
        cJSON_AddStringToObject(row, "toolset", toolset);
        cJSON_AddNumberToObject(row, "tool_count", 0);
        cJSON_AddItemToObject(row, "sample_tools", cJSON_CreateArray());
        cJSON_AddItemToArray(servers, row);
    }
    cJSON *count = cJSON_GetObjectItemCaseSensitive(row, "tool_count");
    if (cJSON_IsNumber(count)) cJSON_SetNumberValue(count, count->valuedouble + 1);
    cJSON *samples = cJSON_GetObjectItemCaseSensitive(row, "sample_tools");
    if (cJSON_IsArray(samples) && cJSON_GetArraySize(samples) < 3 && tool_name)
        cJSON_AddItemToArray(samples, cJSON_CreateString(tool_name));
}

#define TOOL_CARD_SCORE_FLOOR 2.0
#define TOOL_CARD_MAX_BONUS 60
#define TOOL_CARD_PARAM_MAX 12

#define TOOL_SUGGEST_MAX 5

static void tool_card_append(char *out, size_t cap, size_t *used,
                             const char *s, size_t max, bool split) {
    if (!s || *used + 2 >= cap) return;
    for (size_t i = 0; s[i] && i < max && *used + 2 < cap; i++) {
        char c = s[i];
        if (split && (c == '_' || c == '-' || c == ':')) c = ' ';
        out[(*used)++] = c;
    }
    out[(*used)++] = ' ';
    out[*used] = '\0';
}

static void tool_card_text(char *out, size_t cap, const char *name,
                           const char *toolset, const char *description,
                           const cJSON *parameters) {
    size_t used = 0;
    out[0] = '\0';
    tool_card_append(out, cap, &used, name, 256, true);
    tool_card_append(out, cap, &used, name, 256, false);
    tool_card_append(out, cap, &used, toolset, 128, true);
    tool_card_append(out, cap, &used, description, 400, false);
    const cJSON *props = parameters ? cJSON_GetObjectItemCaseSensitive((cJSON *)parameters, "properties") : NULL;
    const cJSON *prop;
    unsigned params = 0;
    cJSON_ArrayForEach(prop, props) {
        if (params++ >= TOOL_CARD_PARAM_MAX) break;
        tool_card_append(out, cap, &used, prop->string, 64, true);
        const cJSON *pd = cJSON_GetObjectItemCaseSensitive((cJSON *)prop, "description");
        if (cJSON_IsString(pd)) tool_card_append(out, cap, &used, pd->valuestring, 120, false);
    }
}

static bool tool_card_searchable(const cJSON *item, bool mcp_only) {
    const cJSON *func = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "function");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive((cJSON *)func, "name");
    if (!cJSON_IsString(name)) return false;
    return !mcp_only || tool_is_mcp(item);
}

static hola_rag_index_t *tool_card_index_for(hola_convergence_run_t *run,
                                             const cJSON *all, size_t indexed) {
    if (run->card_index && run->card_index_tools == indexed) return run->card_index;
    hola_rag_index_free(run->card_index);
    run->card_index = NULL;
    run->card_index_tools = 0;
    hola_rag_index_t *idx = hola_rag_index_new();
    if (!idx) return NULL;
    char text[4096];
    const cJSON *item;
    cJSON_ArrayForEach(item, all) {
        if (!tool_card_searchable(item, run->mcp_only)) continue;
        const cJSON *func = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "function");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive((cJSON *)func, "name");
        const cJSON *desc = cJSON_GetObjectItemCaseSensitive((cJSON *)func, "description");
        const cJSON *params = cJSON_GetObjectItemCaseSensitive((cJSON *)func, "parameters");
        const cJSON *ts = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "x-toolset");
        tool_card_text(text, sizeof(text), name->valuestring,
                       cJSON_IsString(ts) ? ts->valuestring : "default",
                       cJSON_IsString(desc) ? desc->valuestring : "", params);
        if (hola_rag_add_text(idx, name->valuestring, text) != HOLA_RAG_OK) {
            hola_rag_index_free(idx);
            return NULL;
        }
    }
    run->card_index = idx;
    run->card_index_tools = indexed;
    return idx;
}

static double *tool_card_scores(hola_convergence_run_t *run, const cJSON *all,
                                const char *query, size_t count_all) {
    size_t indexed = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, all) {
        if (tool_card_searchable(item, run->mcp_only)) indexed++;
    }
    if (indexed == 0) return NULL;
    hola_rag_index_t *idx = tool_card_index_for(run, all, indexed);
    if (!idx) return NULL;
    hola_rag_result_t *results = NULL;
    size_t result_count = 0;
    if (hola_rag_query(idx, query, indexed, &results, &result_count) != HOLA_RAG_OK) {
        hola_rag_free_results(results, result_count);
        return NULL;
    }
    double *scores = calloc(count_all ? count_all : 1, sizeof(double));
    if (scores) {
        size_t i = 0;
        cJSON_ArrayForEach(item, all) {
            const cJSON *func = cJSON_GetObjectItemCaseSensitive((cJSON *)item, "function");
            const cJSON *name = cJSON_GetObjectItemCaseSensitive((cJSON *)func, "name");
            if (cJSON_IsString(name)) {
                for (size_t r = 0; r < result_count; r++) {
                    if (strcmp(results[r].id, name->valuestring) == 0) {
                        scores[i] = results[r].score;
                        break;
                    }
                }
            }
            i++;
        }
    }
    hola_rag_free_results(results, result_count);
    return scores;
}

static size_t tool_search_rank(hola_convergence_run_t *run, cJSON *all,
                               const char *query, size_t count_all,
                               tool_search_hit_t *hits, cJSON *mcp_servers,
                               bool directory_only, bool with_builtin) {
    size_t hit_count = 0;
    char *expanded = tool_query_expand(query);
    const char *scored = expanded ? expanded : query;
    double *card_scores = tool_card_scores(run, all, scored, count_all);
    size_t item_no = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, all) {
        size_t slot = item_no++;
        cJSON *func = cJSON_GetObjectItemCaseSensitive(item, "function");
        cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
        cJSON *desc = cJSON_GetObjectItemCaseSensitive(func, "description");
        cJSON *ts = cJSON_GetObjectItemCaseSensitive(item, "x-toolset");
        if (!cJSON_IsString(name)) continue;
        if (run->mcp_only && !tool_is_mcp(item) && !with_builtin) continue;
        const char *toolset = cJSON_IsString(ts) ? ts->valuestring : "default";
        const char *description = cJSON_IsString(desc) ? desc->valuestring : "";
        int score = tool_search_match_score(query, scored, name->valuestring,
                                            toolset, description);
        if (card_scores && card_scores[slot] >= TOOL_CARD_SCORE_FLOOR) {
            int bonus = (int)(card_scores[slot] * 10.0);
            score += bonus > TOOL_CARD_MAX_BONUS ? TOOL_CARD_MAX_BONUS : bonus;
        }
        if (mcp_servers && strncmp(toolset, "mcp:", 4) == 0 && (directory_only || score > 0))
            add_mcp_server_match(mcp_servers, toolset + 4, name->valuestring);
        if (directory_only || score <= 0) continue;
        hits[hit_count].item = item;
        hits[hit_count].name = name->valuestring;
        hits[hit_count].score = score;
        hit_count++;
    }
    free(card_scores);
    free(expanded);
    return hit_count;
}

char *hola_convergence_tool_suggest(hola_convergence_run_t *run,
                                    hola_tool_registry_t *registry,
                                    const char **enabled_toolsets,
                                    const char **disabled_toolsets,
                                    const char *bad_name,
                                    unsigned limit) {
    if (!run || !registry || !bad_name || !*bad_name || limit == 0) return NULL;
    if (limit > TOOL_SUGGEST_MAX) limit = TOOL_SUGGEST_MAX;

    const char *words = tool_name_is_mcp(bad_name) ? bad_name + 4 : bad_name;
    char *query = strdup(words);
    if (!query) return NULL;
    for (char *p = query; *p; p++) {
        if (*p == '_' || *p == '-') *p = ' ';
    }

    cJSON *all = hola_tool_registry_build_tools_filtered(registry,
                                                          enabled_toolsets,
                                                          disabled_toolsets);
    if (!all) {
        free(query);
        return NULL;
    }
    size_t count_all = (size_t)cJSON_GetArraySize(all);
    tool_search_hit_t *hits = calloc(count_all ? count_all : 1, sizeof(*hits));
    size_t hit_count = hits ? tool_search_rank(run, all, query, count_all,
                                               hits, NULL, false, false) : 0;
    free(query);
    qsort(hits, hit_count, sizeof(*hits), compare_tool_search_hits);

    size_t emit = hit_count < limit ? hit_count : limit;
    size_t total = 1;
    for (size_t i = 0; i < emit; i++) total += strlen(hits[i].name) + 2;
    char *out = emit ? malloc(total) : NULL;
    if (out) {
        out[0] = '\0';
        for (size_t i = 0; i < emit; i++) {
            if (i) strcat(out, ", ");
            strcat(out, hits[i].name);
        }
    }
    free(hits);
    cJSON_Delete(all);
    return out;
}

char *hola_convergence_tool_search(hola_convergence_run_t *run,
                                   hola_tool_registry_t *registry,
                                   const char **enabled_toolsets,
                                   const char **disabled_toolsets,
                                   const cJSON *arguments) {
    if (!run || !registry || !run->tool_search_active)
        return strdup("Tool search is not active for this task.");

    cJSON *query = arguments ? cJSON_GetObjectItemCaseSensitive(arguments, "query") : NULL;
    if (!cJSON_IsString(query) || !query->valuestring || !*query->valuestring)
        return strdup("tool_search requires a non-empty 'query' string.");

    unsigned limit = 6;
    cJSON *limit_json = cJSON_GetObjectItemCaseSensitive(arguments, "limit");
    if (cJSON_IsNumber(limit_json) && limit_json->valueint > 0)
        limit = (unsigned)limit_json->valueint;
    if (limit > 12) limit = 12;

    cJSON *all = hola_tool_registry_build_tools_filtered(registry,
                                                          enabled_toolsets,
                                                          disabled_toolsets);
    if (!all) return strdup("Tool catalog is unavailable.");
    size_t count_all = (size_t)cJSON_GetArraySize(all);
    tool_search_hit_t *hits = calloc(count_all ? count_all : 1, sizeof(*hits));
    if (!hits) {
        cJSON_Delete(all);
        return strdup("Tool search allocation failed.");
    }

    cJSON *mcp_servers = cJSON_CreateArray();
    bool directory_only = mcp_directory_query(query->valuestring);

    bool split_builtin = run->mcp_only;
    size_t hit_count = tool_search_rank(run, all, query->valuestring, count_all,
                                        hits, mcp_servers, directory_only, split_builtin);
    qsort(hits, hit_count, sizeof(*hits), compare_tool_search_hits);

    if (!run->mcp_only && !run->routed)
        string_array_truncate(&run->deferred_tool_names, &run->deferred_tool_count,
                              run->deferred_seed_count);

    cJSON *response = cJSON_CreateObject();
    cJSON_AddItemToObject(response, "mcp_servers", mcp_servers);
    cJSON_AddNumberToObject(response, "mcp_server_count", cJSON_GetArraySize(mcp_servers));
    cJSON *loaded = cJSON_AddArrayToObject(response, "loaded_tools");
    cJSON *already = cJSON_CreateArray();
    unsigned emitted = 0;
    unsigned shown_builtin = 0;
    for (size_t i = 0; i < hit_count; i++) {
        cJSON *func = cJSON_GetObjectItemCaseSensitive(hits[i].item, "function");
        cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
        cJSON *desc = cJSON_GetObjectItemCaseSensitive(func, "description");
        cJSON *ts = cJSON_GetObjectItemCaseSensitive(hits[i].item, "x-toolset");
        if (!cJSON_IsString(name)) continue;
        bool builtin = split_builtin && !tool_is_mcp(hits[i].item);
        if (builtin ? shown_builtin >= limit : emitted >= limit) continue;
        cJSON *row = cJSON_CreateObject();
        cJSON_AddStringToObject(row, "name", name->valuestring);
        if (builtin) {
            cJSON_AddStringToObject(row, "description",
                                    cJSON_IsString(desc) ? desc->valuestring : "");
            cJSON_AddItemToArray(already, row);
            shown_builtin++;
            continue;
        }
        cJSON_AddStringToObject(row, "toolset",
                                cJSON_IsString(ts) ? ts->valuestring : "default");
        cJSON_AddStringToObject(row, "description",
                                cJSON_IsString(desc) ? desc->valuestring : "");
        if (!hola_str_array_contains((const char *const *)run->deferred_tool_names, name->valuestring))
            string_array_append(&run->deferred_tool_names,
                                &run->deferred_tool_count, name->valuestring);
        cJSON_AddItemToArray(loaded, row);
        emitted++;
    }
    if (cJSON_GetArraySize(already) > 0)
        cJSON_AddItemToObject(response, "already_loaded", already);
    else
        cJSON_Delete(already);
    if (emitted > 0) run->deferred_search_lease_builds = tool_search_lease_builds();
    else run->deferred_search_lease_builds = 0;

    cJSON_AddNumberToObject(response, "loaded_count", emitted);
    cJSON_AddNumberToObject(response, "visible_catalog_size", run->deferred_tool_count + 1);
    cJSON_AddNumberToObject(response, "lease_turns", run->deferred_search_lease_builds);
    const char *note = NULL;
    if (shown_builtin && !emitted)
        note = "These tools are already available; call them directly.";
    else if (directory_only && cJSON_GetArraySize(mcp_servers) > 0)
        note = "MCP servers are listed without loading their full tool catalogs. Search again by server name or capability to load a small temporary tool window.";
    else if (emitted)
        note = "Matching schemas are loaded temporarily and expire after a few provider turns; a later tool_search replaces this window. Any tool can also be called directly by its exact name and loads automatically.";
    else if (cJSON_GetArraySize(mcp_servers) > 0)
        note = "Matching MCP servers were found. Search by server name or capability to load specific tools.";
    else
        note = "No matching tools found. Try broader capability keywords or a provider/toolset name.";
    cJSON_AddStringToObject(response, "note", note);

    char *out = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);
    free(hits);
    cJSON_Delete(all);
    return out ? out : strdup("Tool search completed.");
}

static int compare_ranked(const void *a, const void *b) {
    const ranked_tool_t *ra = a;
    const ranked_tool_t *rb = b;
    if (rb->score != ra->score) return rb->score - ra->score;

    return strcmp(ra->entry->name ? ra->entry->name : "",
                  rb->entry->name ? rb->entry->name : "");
}

static void add_selected_tool(hola_convergence_run_t *run, cJSON *out,
                              const hola_tool_entry_t *entry) {
    cJSON *tool = hola_tool_schema_to_json(entry->schema);
    if (!tool) return;
    cJSON_AddItemToArray(out, tool);
    if (run->policy.stable_tool_selection)
        string_array_append(&run->stable_tool_names, &run->stable_tool_count, entry->name);
}

cJSON *hola_convergence_build_tools(hola_convergence_run_t *run,
                                    hola_tool_registry_t *registry,
                                    const char **enabled_toolsets,
                                    const char **disabled_toolsets) {
    if (!run || !registry) return cJSON_CreateArray();

    cJSON *all = hola_tool_registry_build_tools_filtered(registry,
                                                         enabled_toolsets,
                                                         disabled_toolsets);
    if (!all) return cJSON_CreateArray();

    size_t catalog_count = (size_t)cJSON_GetArraySize(all);
    if (run->tool_search_requested &&
        (run->tool_search_active || catalog_count > tool_search_threshold()))
        run->tool_search_active = true;

    if (run->routed) {
        cJSON *out = cJSON_CreateArray();
        cJSON *search = build_tool_search_schema();
        if (search) cJSON_AddItemToArray(out, search);
        char **window = hola_convergence_route_window(run);
        for (size_t i = 0; window && window[i]; i++) {
            const cJSON *it = find_tool_item(all, window[i]);
            if (it) cJSON_AddItemToArray(out, cJSON_Duplicate(it, 1));
        }
        hola_str_array_free(window);
        cJSON_Delete(all);
        return out;
    }

    if (run->mcp_defer_requested && !run->tool_search_active) {
        unsigned mcp_count = 0;
        cJSON *probe;
        cJSON_ArrayForEach(probe, all) if (tool_is_mcp(probe)) mcp_count++;
        if (mcp_count > mcp_defer_threshold()) {
            run->tool_search_active = true;
            run->mcp_only = true;
            if (!run->mcp_window_adopted) mcp_seeds_compute(run, all);
        }
    }

    if (run->mcp_only) {
        cJSON *out = cJSON_CreateArray();
        cJSON *mcp_tools = cJSON_CreateArray();

        for (size_t i = 0; i < run->mcp_seed_count; i++) {
            const cJSON *seed = find_mcp_catalog_item(all, run->mcp_seed_names[i]);
            if (seed) cJSON_AddItemToArray(mcp_tools, cJSON_Duplicate(seed, 1));
        }

        for (size_t i = 0; i < run->deferred_tool_count; i++) {
            if (hola_str_array_contains((const char *const *)run->mcp_seed_names, run->deferred_tool_names[i])) continue;
            const cJSON *loaded = find_mcp_catalog_item(all, run->deferred_tool_names[i]);
            if (loaded) cJSON_AddItemToArray(mcp_tools, cJSON_Duplicate(loaded, 1));
        }
        if (run->pinned_toolsets && run->pinned_toolsets[0]) {
            const cJSON *pt;
            cJSON_ArrayForEach(pt, all) {
                if (!tool_is_mcp(pt)) continue;
                const cJSON *ts = cJSON_GetObjectItemCaseSensitive((cJSON *)pt, "x-toolset");
                if (!cJSON_IsString(ts) ||
                    !hola_toolset_allowed(ts->valuestring, (const char **)run->pinned_toolsets, NULL)) continue;
                const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)pt, "function");
                const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name");
                if (cJSON_IsString(nm) && !find_tool_item(mcp_tools, nm->valuestring))
                    cJSON_AddItemToArray(mcp_tools, cJSON_Duplicate(pt, 1));
            }
        }
        add_local_tools_in_order(out, all);
        cJSON *search = build_mcp_search_schema(all);
        if (search) cJSON_AddItemToArray(out, search);
        cJSON *lt;
        cJSON_ArrayForEach(lt, mcp_tools) cJSON_AddItemToArray(out, cJSON_Duplicate(lt, 1));
        cJSON_Delete(mcp_tools);
        if (run->deferred_search_lease_builds > 0) run->deferred_search_lease_builds--;
        cJSON_Delete(all);
        return out;
    }

    if ((!run->policy.dynamic_tool_filtering && !run->tool_search_active) ||
        (run->phase == HOLA_AGENT_PHASE_FINAL && !run->tool_search_active)) {
        return order_tools_for_request(all);
    }

    if (!run->tool_search_active &&
        run->policy.stable_tool_selection && run->stable_tool_count > 0) {
        cJSON *stable = cJSON_CreateArray();
        for (size_t i = 0; i < run->stable_tool_count; i++) {
            const hola_tool_entry_t *entry = hola_tool_registry_lookup(
                registry, run->stable_tool_names[i]);
            if (!entry) continue;
            cJSON *tool = hola_tool_schema_to_json(entry->schema);
            if (tool) cJSON_AddItemToArray(stable, tool);
        }
        cJSON_Delete(all);
        return stable;
    }

    size_t n = cJSON_GetArraySize(all);
    ranked_tool_t *ranked = calloc(n, sizeof(*ranked));
    if (!ranked) { cJSON_Delete(all); return cJSON_CreateArray(); }

    size_t j = 0;
    cJSON *item;
    cJSON_ArrayForEach(item, all) {
        cJSON *func = cJSON_GetObjectItemCaseSensitive(item, "function");
        cJSON *name = cJSON_GetObjectItemCaseSensitive(func, "name");
        if (!cJSON_IsString(name)) continue;
        const hola_tool_entry_t *entry = hola_tool_registry_lookup(registry,
                                                                    name->valuestring);
        if (!entry) continue;

        int task_score = score_tool_for_task(run, entry);
        int score;
        if (run->tool_search_active) {
            score = task_score * 100 + score_tool_for_stable_run(entry, run->phase);
        } else {
            score = run->policy.stable_tool_selection
                ? score_tool_for_stable_run(entry, run->phase)
                : score_tool_for_phase(entry, run->phase);
            score += task_score;
        }

        if (!run->policy.stable_tool_selection &&
            run->policy.prefer_task_effect_tools &&
            run->phase != HOLA_AGENT_PHASE_DISCOVER &&
            (run->acceptable_completion_effects &
             HOLA_EFFECT_MASK(entry->metadata.effect))) {
            score += 3;
        }
        if (!run->policy.stable_tool_selection) {
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_UNKNOWN) score -= 1;
            if (entry->metadata.effect == HOLA_TOOL_EFFECT_READ &&
                run->phase == HOLA_AGENT_PHASE_ACT) score -= 1;
        }

        ranked[j].entry = entry;
        ranked[j].score = score;
        j++;
    }

    qsort(ranked, j, sizeof(*ranked), compare_ranked);

    if (run->tool_search_active) {
        if (run->deferred_search_lease_builds == 0 &&
            run->deferred_tool_count > run->deferred_seed_count)
            string_array_truncate(&run->deferred_tool_names, &run->deferred_tool_count,
                                  run->deferred_seed_count);

        if (run->deferred_seed_count == 0) {
            unsigned seed_limit = tool_search_seed_limit();
            for (size_t i = 0; i < j && run->deferred_tool_count < seed_limit; i++)
                string_array_append(&run->deferred_tool_names,
                                    &run->deferred_tool_count,
                                    ranked[i].entry->name);
            run->deferred_seed_count = run->deferred_tool_count;
        }

        cJSON *deferred = cJSON_CreateArray();
        cJSON *search_schema = build_tool_search_schema();
        if (search_schema) cJSON_AddItemToArray(deferred, search_schema);
        for (size_t i = 0; i < run->deferred_tool_count; i++) {
            const hola_tool_entry_t *entry = hola_tool_registry_lookup(
                registry, run->deferred_tool_names[i]);
            if (!entry) continue;
            cJSON *tool = hola_tool_schema_to_json(entry->schema);
            if (tool) cJSON_AddItemToArray(deferred, tool);
        }
        if (run->deferred_search_lease_builds > 0)
            run->deferred_search_lease_builds--;
        free(ranked);
        cJSON_Delete(all);
        return deferred;
    }

    cJSON *out = cJSON_CreateArray();
    unsigned limit = run->policy.max_visible_tools;
    bool allow_all_relevant = run->policy.allow_all_tools_when_relevant;
    const int relevance_threshold = 1;

    for (size_t i = 0; i < j; i++) {
        bool include = false;
        if (limit == 0) {
            include = true;
        } else if (i < limit) {
            include = true;
        } else if (allow_all_relevant && ranked[i].score >= relevance_threshold) {
            include = true;
        }
        if (!include) continue;

        add_selected_tool(run, out, ranked[i].entry);
    }

    static const char *const families[][5] = {
        { "run_command", "job_status", "job_stop", "schedule_next_check", NULL },
        { "create_plan", "next_task", "mark_task_done", "list_tasks", NULL },
        { "list_snapshots", "rollback_snapshot", NULL },
        { "skills_list", "skill_view", "skill_manage", NULL },
        { "delegate", "delegate_parallel", "delegate_review", NULL },
    };
    for (size_t f = 0; f < sizeof(families) / sizeof(families[0]); f++) {
        bool present = false;
        for (size_t k = 0; k < 5 && families[f][k] && !present; k++)
            present = find_tool_item(out, families[f][k]) != NULL;
        if (!present) continue;
        for (size_t k = 0; k < 5 && families[f][k]; k++) {
            if (find_tool_item(out, families[f][k])) continue;
            const hola_tool_entry_t *e = hola_tool_registry_lookup(registry, families[f][k]);
            if (e) add_selected_tool(run, out, e);
        }
    }

    if (run->pinned_toolsets && run->pinned_toolsets[0]) {
        for (size_t i = 0; i < j; i++) {
            const hola_tool_entry_t *e = ranked[i].entry;
            if (!e->toolset || find_tool_item(out, e->name)) continue;
            if (hola_toolset_allowed(e->toolset, (const char **)run->pinned_toolsets, NULL))
                add_selected_tool(run, out, e);
        }
    }

    free(ranked);
    cJSON_Delete(all);
    return out;
}

static unsigned stagnation_limit(const hola_convergence_run_t *run) {
    unsigned base = run->policy.max_consecutive_readonly_turns;
    if (base == 0 ||
        (!run->policy.require_completing_action && !run->explicit_read_only))
        return 0;
    unsigned lim = base * 3;
    return lim < 12 ? 12 : lim;
}

#define STAGNATION_MAX_NUDGES 2

#define PLAN_DONE_READONLY_LIMIT 3

char *hola_convergence_decide_nudge(hola_convergence_run_t *run,
                                    const char *missing_param_hint) {
    if (!run) return NULL;
    if (run->policy.mode == HOLA_CONVERGENCE_OFF && !missing_param_hint) return NULL;

    if (missing_param_hint) {
        run->schema_repair_count++;
        if (!run->policy.auto_schema_repair) return NULL;

        size_t len = strlen(missing_param_hint) + 320;
        char *nudge = malloc(len);
        if (run->schema_repair_count <= run->policy.max_schema_repair_attempts) {
            snprintf(nudge, len,
                "The previous tool call was invalid: %s. "
                "Fix the parameters and call the tool again.",
                missing_param_hint);
        } else {
            snprintf(nudge, len,
                "The previous tool call was invalid: %s. "
                "This exact problem has now failed repeatedly. Re-read the "
                "required parameter names above and call the tool again with "
                "every one of them included in a single call.",
                missing_param_hint);
        }
        return nudge;
    }

    if (run->redundant_reads_in_window >= 4 && !run->redundant_read_nudged) {
        run->redundant_read_nudged = true;
        return strdup("Four recent read_file calls returned line ranges already "
                      "read from the same files. Stop rereading them and reply "
                      "now with what the evidence shows, noting what remains "
                      "unknown. Three more covered reads will end this turn.");
    }

    if (run->plan_complete && !run->plan_done_nudged &&
        run->readonly_since_progress >= PLAN_DONE_READONLY_LIMIT) {
        run->plan_done_nudged = true;
        return strdup("Every plan task is done. Stop calling tools. Reply now "
                      "with a brief summary of what you changed and verified.");
    }

    {
        unsigned lim = stagnation_limit(run);
        if (lim > 0 && run->readonly_since_progress >= lim &&
            run->stagnation_nudge_count < STAGNATION_MAX_NUDGES) {
            run->stagnation_nudge_count++;
            run->readonly_since_progress = lim / 2;
            char *nudge = malloc(320);
            if (nudge)
                snprintf(nudge, 320,
                    "You have made %u read-only calls without gaining new evidence. "
                    "Stop exploring and give your final answer now using what you "
                    "already know.", lim);
            return nudge;
        }
    }

    if (run->policy.max_consecutive_readonly_turns > 0 &&
        run->consecutive_readonly_turns >= run->policy.max_consecutive_readonly_turns) {
        if (run->policy.max_convergence_nudges > 0 &&
            run->readonly_loop_nudge_count >= run->policy.max_convergence_nudges)
            return NULL;
        run->nudge_count++;
        run->readonly_loop_nudge_count++;
        run->readonly_since_loop_nudge = 0;
        run->consecutive_readonly_turns = 0;

        return strdup("You are repeating recent read-only tool calls without "
                      "gaining new evidence. Stop reading and reply now with the "
                      "results you already have, noting anything still unknown.");
    }

    if (run->nudge_count >= run->policy.max_convergence_nudges &&
        run->policy.max_convergence_nudges > 0) {
        return NULL;
    }

    if (run->policy.restrict_unrelated_paths &&
        run->policy.max_unrelated_paths > 0 &&
        run->unrelated_path_count >= run->policy.max_unrelated_paths) {
        run->nudge_count++;
        return strdup("You are working on paths unrelated to the request. "
                      "Stop and reply now with what you have.");
    }

    return NULL;
}

bool hola_convergence_should_stop(hola_convergence_run_t *run,
                                  const char **out_reason) {
    if (!run || run->policy.mode == HOLA_CONVERGENCE_OFF) return false;

    if (run->redundant_read_nudged && run->redundant_reads_after_nudge >= 3) {
        if (out_reason) *out_reason = "rereading file ranges already seen";
        return true;
    }

    if (run->policy.max_convergence_nudges > 0 &&
        run->readonly_loop_nudge_count >= run->policy.max_convergence_nudges &&
        (run->consecutive_readonly_turns > 0 || run->readonly_since_loop_nudge > 0)) {
        if (out_reason)
            *out_reason = "repeating recent exploration without new evidence";
        return true;
    }

    if (run->plan_complete && run->plan_done_nudged &&
        run->readonly_since_progress > PLAN_DONE_READONLY_LIMIT) {
        if (out_reason)
            *out_reason = "read-only calls continued after every plan task was done";
        return true;
    }

    {
        unsigned lim = stagnation_limit(run);
        if (lim > 0 && run->stagnation_nudge_count >= STAGNATION_MAX_NUDGES &&
            run->readonly_since_progress >= lim) {
            if (out_reason)
                *out_reason = "long read-only investigation without producing output";
            return true;
        }
    }

    if (run->policy.max_unrelated_paths > 0 &&
        run->unrelated_path_count >= run->policy.max_unrelated_paths) {
        if (out_reason)
            *out_reason = "too many unrelated paths";
        return true;
    }

    return false;
}
