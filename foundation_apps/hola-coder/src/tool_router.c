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

#include "tool_router.h"
#include "hola/profile.h"
#include "hola/provider.h"
#include "hola/message.h"
#include "hola/str.h"
#include "hola/strbuf.h"
#include "hola/env.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct hola_tool_router {
    hola_provider_t *provider;
    char *model;
    char *extra_body;
    bool quiet;
};

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    bool done;
    unsigned timeout_ms;
    volatile sig_atomic_t cancel;
} router_timer_t;

static const char k_prompt[] =
    "You choose the tools a coding agent needs for a user's request.\n"
    "Pick every tool the agent will plausibly need to finish the whole request (finding code, reading, "
    "editing, running tests or commands), and nothing else.\n"
    "A request to fix, change or add code needs tools to find code, read files, edit files and run tests. "
    "A question that must not change files needs no edit tools.\n"
    "Fewer is better, but a missing tool makes the task fail, so when unsure about a core tool, include it.\n"
    "Answer with a JSON array of tool names only, chosen from the catalog.\n\n"
    "Catalog:\n";

hola_tool_router_t *hola_tool_router_open(const char *profile_name, const char *project_root, bool quiet) {
    if (!profile_name || !*profile_name) return NULL;
    hola_profile_t p = {0};
    if (hola_profile_load(profile_name, project_root, &p) != 0) {
        hola_profile_free(&p);
        fprintf(stderr, "hola-coder: tool router profile '%s' not found; sending every tool\n", profile_name);
        return NULL;
    }
    hola_tool_router_t *r = calloc(1, sizeof(*r));
    if (!r) { hola_profile_free(&p); return NULL; }
    r->provider = hola_provider_create(p.provider_name, p.model, p.base_url, p.api_key, p.api_mode);
    r->model = p.model ? strdup(p.model) : NULL;
    r->extra_body = p.extra_body ? strdup(p.extra_body) : NULL;
    r->quiet = quiet;
    hola_profile_free(&p);
    if (!r->provider) {
        fprintf(stderr, "hola-coder: tool router profile '%s' has no usable provider; sending every tool\n", profile_name);
        hola_tool_router_close(r);
        return NULL;
    }
    r->provider->extra_body = r->extra_body;
    return r;
}

void hola_tool_router_close(hola_tool_router_t *r) {
    if (!r) return;
    hola_provider_destroy(r->provider);
    free(r->model);
    free(r->extra_body);
    free(r);
}

static void first_sentence(hola_sb_t *sb, const char *d) {
    size_t n = 0;
    while (d[n] && n < 140) {
        char c = d[n];
        n++;
        if ((c == '.' || c == '!' || c == '?') && (d[n] == ' ' || d[n] == '\n' || !d[n])) break;
    }
    for (size_t i = 0; i < n; i++) hola_sb_addn(sb, d[i] == '\n' ? " " : d + i, 1);
}

char *hola_tool_router_prompt(const char *request, const cJSON *catalog) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    hola_sb_add(&sb, k_prompt);
    const cJSON *it;
    cJSON_ArrayForEach(it, catalog) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)it, "name");
        const cJSON *ds = cJSON_GetObjectItemCaseSensitive((cJSON *)it, "description");
        if (!cJSON_IsString(nm)) continue;
        hola_sb_add(&sb, "- ");
        hola_sb_add(&sb, nm->valuestring);
        hola_sb_add(&sb, ": ");
        if (cJSON_IsString(ds)) first_sentence(&sb, ds->valuestring);
        hola_sb_add(&sb, "\n");
    }
    hola_sb_add(&sb, "\nUser request:\n");
    size_t len = strlen(request);
    hola_sb_addn(&sb, request, len > 4000 ? 4000 : len);
    return hola_sb_take(&sb);
}

static bool catalog_has(const cJSON *catalog, const char *name) {
    const cJSON *it;
    cJSON_ArrayForEach(it, catalog) {
        const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)it, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0) return true;
    }
    return false;
}

char **hola_tool_router_parse(const char *reply, const cJSON *catalog, unsigned *invented) {
    if (invented) *invented = 0;
    if (!reply) return NULL;
    const char *a = strchr(reply, '[');
    const char *b = strrchr(reply, ']');
    if (!a || !b || b < a) return NULL;
    char *json = strndup(a, (size_t)(b - a + 1));
    cJSON *arr = json ? cJSON_Parse(json) : NULL;
    free(json);
    char **out = NULL;
    const cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (!cJSON_IsString(it)) continue;
        if (catalog_has(catalog, it->valuestring)) hola_str_array_add(&out, it->valuestring);
        else if (invented) (*invented)++;
    }
    cJSON_Delete(arr);
    return out;
}

static void *router_timer_main(void *arg) {
    router_timer_t *t = arg;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += t->timeout_ms / 1000;
    until.tv_nsec += (long)(t->timeout_ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&t->lock);
    while (!t->done)
        if (pthread_cond_timedwait(&t->cond, &t->lock, &until) != 0) break;
    if (!t->done) t->cancel = 1;
    pthread_mutex_unlock(&t->lock);
    return NULL;
}

char **hola_tool_router_select(const char *request, const cJSON *catalog, void *ud) {
    hola_tool_router_t *r = ud;
    if (!r || !request || !catalog) return NULL;
    char *prompt = hola_tool_router_prompt(request, catalog);
    hola_message_t *msg = prompt ? hola_message_new(HOLA_ROLE_USER, prompt) : NULL;
    free(prompt);
    if (!msg) return NULL;

    router_timer_t t = { .done = false, .cancel = 0,
                         .timeout_ms = hola_env_uint_range("HOLA_TOOL_ROUTER_TIMEOUT_MS", 10000, 500, 120000) };
    pthread_mutex_init(&t.lock, NULL);
    pthread_cond_init(&t.cond, NULL);
    pthread_t th;
    bool timer = pthread_create(&th, NULL, router_timer_main, &t) == 0;
    r->provider->cancel_flag = &t.cancel;

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    hola_response_t *resp = NULL;
    int rc = hola_provider_chat(r->provider, r->model, msg, NULL, 0.0f, 600, &resp);
    clock_gettime(CLOCK_MONOTONIC, &t1);

    pthread_mutex_lock(&t.lock);
    t.done = true;
    pthread_cond_signal(&t.cond);
    pthread_mutex_unlock(&t.lock);
    if (timer) pthread_join(th, NULL);
    r->provider->cancel_flag = NULL;
    pthread_mutex_destroy(&t.lock);
    pthread_cond_destroy(&t.cond);
    hola_message_free(msg);

    unsigned invented = 0;
    char **picks = rc == 0 && resp ? hola_tool_router_parse(resp->content, catalog, &invented) : NULL;
    long ms = (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L;
    if (!r->quiet) {
        hola_sb_t sb;
        hola_sb_init(&sb);
        for (size_t i = 0; picks && picks[i]; i++) {
            if (i) hola_sb_add(&sb, ",");
            hola_sb_add(&sb, picks[i]);
        }
        char *names = hola_sb_take(&sb);
        fprintf(stderr, "hola-coder: tool router %s in %ldms%s%s%s (invented %u)\n",
                picks ? "picked" : (t.cancel ? "timed out" : "failed"), ms,
                picks ? " [" : "", picks && names ? names : "", picks ? "]" : "", invented);
        free(names);
    }
    hola_response_free(resp);
    return picks;
}
