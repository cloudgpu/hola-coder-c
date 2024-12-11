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

#include "workflow.h"
#include <stdarg.h>
#include "cJSON.h"
#include "hola/hola_dir.h"
#include "hola/strbuf.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define WF_RESULT_CAP 6000

static const char ARCHITECT_PROMPT[] =
    "ROLE: ARCHITECT. You engineer the user's request into a spec. You change no files.\n"
    "Read the project as far as you need (list, search, read). Then reply with ONE JSON "
    "object and nothing else:\n"
    "{\"kind\":\"answer\"|\"change\",\n"
    " \"answer\":\"text for the user (kind=answer only)\",\n"
    " \"goal\":\"one sentence\",\n"
    " \"acceptance\":[\"observable, checkable criteria\"],\n"
    " \"constraints\":[\"what must not change, conventions to follow\"],\n"
    " \"steps\":[{\"title\":\"short\",\"work\":\"exactly what to do\","
    "\"files\":[\"paths\"],\"done_when\":\"how to tell it is done\"}],\n"
    " \"risks\":[\"what could go wrong\"]}\n"
    "Use kind=answer ONLY when the user asks a question and wants no file written. Any request "
    "to create, write, produce, generate, save, update or fix a file (a document, an md file, "
    "a report, code, config) is kind=change, even when the content comes from reading the "
    "project: the deliverable is the file, not a chat reply. Name the output path in the step. "
    "Read no more than you need: stop exploring once you can write the spec. "
    "Keep the spec to what the user asked: no extra features. 1 to 6 steps, each small enough "
    "for one focused edit session, in dependency order.";

static const char CODER_PROMPT[] =
    "ROLE: CODER. A project manager gives you ONE step of an approved spec. Do exactly that "
    "step with the file tools, nothing beyond it. Follow the project's conventions. Do not "
    "ask questions. End with a short report: files changed and what you did.";

static const char QA_PROMPT[] =
    "ROLE: QA. You verify, you do not fix. You may read files and run commands (tests, "
    "build, the program itself). Judge the work only against the criteria you are given. "
    "Run things; do not trust the coder's report. Reply with ONE JSON object and nothing "
    "else: {\"passed\":true|false,\"unmet\":[\"each unmet criterion, with the evidence\"],"
    "\"notes\":\"one or two sentences\"}. passed is true only when every criterion holds.";

static char g_role_buf[256];

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (1 << 20)) { fclose(f); return NULL; }
    char *buf = malloc((size_t)n + 1);
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    if (buf) buf[n] = '\0';
    fclose(f);
    return buf;
}

static cJSON *load_acl(const char *project_root) {
    char path[1024];
    const char *home = hola_home_dir();
    const char *tries[3] = {NULL, "acl.json", NULL};
    char a[1024], c[1024];
    if (project_root) { snprintf(a, sizeof(a), "%s/.hola/acl.json", project_root); tries[0] = a; }
    if (home) { snprintf(c, sizeof(c), "%s/acl.json", home); tries[2] = c; }
    for (int i = 0; i < 3; i++) {
        if (!tries[i]) continue;
        snprintf(path, sizeof(path), "%s", tries[i]);
        char *txt = read_file(path);
        if (!txt) continue;
        cJSON *j = cJSON_Parse(txt);
        free(txt);
        if (j) return j;
    }
    return NULL;
}

const char *hola_workflow_role_profile(const hola_workflow_opts_t *opts, const char *role) {
    cJSON *acl = load_acl(opts->project_root);
    g_role_buf[0] = '\0';
    if (acl) {
        cJSON *roles = cJSON_GetObjectItemCaseSensitive(acl, "roles");
        cJSON *r = roles ? cJSON_GetObjectItemCaseSensitive(roles, role) : NULL;
        cJSON *d = cJSON_GetObjectItemCaseSensitive(acl, "default");
        if (cJSON_IsString(r) && *r->valuestring) snprintf(g_role_buf, sizeof(g_role_buf), "%s", r->valuestring);
        else if (!(opts->forced_profile && *opts->forced_profile) && cJSON_IsString(d) && *d->valuestring)
            snprintf(g_role_buf, sizeof(g_role_buf), "%s", d->valuestring);
        cJSON_Delete(acl);
    }
    if (g_role_buf[0]) return g_role_buf;
    if (opts->forced_profile && *opts->forced_profile) return opts->forced_profile;
    return opts->default_profile;
}

cJSON *hola_workflow_extract_json(const char *text) {
    if (!text) return NULL;
    for (const char *p = strchr(text, '{'); p; p = strchr(p + 1, '{')) {
        int depth = 0;
        bool in_str = false, esc = false;
        for (const char *q = p; *q; q++) {
            char ch = *q;
            if (in_str) {
                if (esc) esc = false;
                else if (ch == '\\') esc = true;
                else if (ch == '"') in_str = false;
                continue;
            }
            if (ch == '"') in_str = true;
            else if (ch == '{') depth++;
            else if (ch == '}' && --depth == 0) {
                char *slice = strndup(p, (size_t)(q - p) + 1);
                cJSON *j = slice ? cJSON_Parse(slice) : NULL;
                free(slice);
                if (j) return j;
                break;
            }
        }
    }
    return NULL;
}

static const char *jstr(const cJSON *o, const char *key) {
    cJSON *v = o ? cJSON_GetObjectItemCaseSensitive((cJSON *)o, key) : NULL;
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

static void add_list(hola_sb_t *sb, const char *label, const cJSON *arr) {
    if (!cJSON_IsArray(arr) || cJSON_GetArraySize(arr) == 0) return;
    hola_sb_addf(sb, "%s:\n", label);
    cJSON *it;
    cJSON_ArrayForEach(it, arr)
        if (cJSON_IsString(it)) hola_sb_addf(sb, "- %s\n", it->valuestring);
}

static char *spec_text(const cJSON *spec) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    hola_sb_addf(&sb, "Goal: %s\n", jstr(spec, "goal"));
    add_list(&sb, "Acceptance", cJSON_GetObjectItemCaseSensitive((cJSON *)spec, "acceptance"));
    add_list(&sb, "Constraints", cJSON_GetObjectItemCaseSensitive((cJSON *)spec, "constraints"));
    add_list(&sb, "Risks", cJSON_GetObjectItemCaseSensitive((cJSON *)spec, "risks"));
    return hola_sb_take(&sb);
}

typedef struct {
    int ok;
    char *text;
    char *error;
    unsigned tokens;
    unsigned files;
} role_run_t;

static void role_free(role_run_t *r) { free(r->text); free(r->error); memset(r, 0, sizeof(*r)); }

static void say(const hola_workflow_opts_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(const hola_workflow_opts_t *o, const char *fmt, ...) {
    FILE *f = o->log ? o->log : stderr;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fflush(f);
}

static int run_role(const hola_subagent_parent_t *parent, const hola_workflow_opts_t *opts,
                    const char *role, const char *brief, const char *task,
                    hola_subagent_mode_t mode, unsigned max_turns, role_run_t *out) {
    memset(out, 0, sizeof(*out));
    const char *profile = hola_workflow_role_profile(opts, role);
    say(opts, "\n\xe2\x97\x86 %s \xc2\xb7 %s\n", role, profile ? profile : "default");
    unsigned master_turns = parent->cfg ? (unsigned)parent->cfg->max_turns : max_turns;
    if (master_turns == 0) max_turns = 100000;
    else if (master_turns > max_turns) max_turns = master_turns;
    hola_subagent_request_t req = {
        .profile = profile, .task = task, .context = brief, .mode = mode, .max_turns = max_turns,
    };
    hola_subagent_result_t res;
    int rc = hola_subagent_run(parent, &req, &res);
    if (rc != 0 || res.rc != 0) {
        out->error = strdup(res.error ? res.error : "worker failed");
        say(opts, "  %s failed: %s\n", role, out->error);
    } else {
        out->ok = 1;
        out->text = res.summary ? strdup(res.summary) : strdup("");
        out->tokens = res.prompt_tokens + res.completion_tokens;
        for (char **f = res.files_touched; f && *f; f++) out->files++;
    }
    hola_subagent_result_free(&res);
    return out->ok ? 0 : -1;
}

static char *tail_str(const char *s, size_t cap) {
    size_t n = s ? strlen(s) : 0;
    if (n <= cap) return strdup(s ? s : "");
    return strdup(s + (n - cap));
}

static void save_spec(const char *root, const char *request, const cJSON *spec) {
    if (!root) return;
    char dir[1024], path[1100];
    snprintf(dir, sizeof(dir), "%s/.hola/workflow", root);
    snprintf(path, sizeof(path), "%s/.hola", root);
    mkdir(path, 0755);
    mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/spec-%ld.json", dir, (long)time(NULL));
    cJSON *o = cJSON_Duplicate(spec, 1);
    if (!o) return;
    cJSON_AddStringToObject(o, "request", request);
    char *s = cJSON_Print(o);
    FILE *f = s ? fopen(path, "w") : NULL;
    if (f) { fputs(s, f); fputc('\n', f); fclose(f); }
    free(s);
    cJSON_Delete(o);
}

static int qa_check(const hola_subagent_parent_t *parent, const hola_workflow_opts_t *opts,
                    const char *what, const char *criteria, const char *verify_note,
                    char **findings) {
    hola_sb_t sb;
    hola_sb_init(&sb);
    hola_sb_addf(&sb, "Check this work.\n\n%s\n\nCriteria:\n%s\n", what, criteria);
    if (verify_note && *verify_note) hola_sb_addf(&sb, "\nProject verify command result:\n%s\n", verify_note);
    char *task = hola_sb_take(&sb);
    role_run_t r;
    run_role(parent, opts, "qa", QA_PROMPT, task, HOLA_SUBAGENT_MODE_TEST, 30, &r);
    free(task);
    int passed = 0;
    *findings = NULL;
    if (!r.ok) {
        *findings = strdup(r.error ? r.error : "QA could not run");
        role_free(&r);
        return -1;
    }
    cJSON *j = hola_workflow_extract_json(r.text);
    if (j) {
        cJSON *p = cJSON_GetObjectItemCaseSensitive(j, "passed");
        passed = cJSON_IsTrue(p);
        hola_sb_t fb;
        hola_sb_init(&fb);
        add_list(&fb, "Unmet", cJSON_GetObjectItemCaseSensitive(j, "unmet"));
        const char *notes = jstr(j, "notes");
        if (*notes) hola_sb_addf(&fb, "Notes: %s\n", notes);
        *findings = hola_sb_take(&fb);
        cJSON_Delete(j);
    } else {
        *findings = tail_str(r.text, 1500);
    }
    role_free(&r);
    return passed;
}

int hola_workflow_run(const hola_subagent_parent_t *parent, const hola_workflow_opts_t *opts,
                      const char *request, hola_workflow_result_t *out) {
    memset(out, 0, sizeof(*out));
    out->rc = -1;
    if (!parent || !opts || !request || !*request) { out->text = strdup("workflow: empty request"); return -1; }
    unsigned max_attempts = opts->max_attempts ? opts->max_attempts : 3;

    role_run_t ar;
    char *arch_task = NULL;
    if (opts->history && *opts->history) {
        hola_sb_t h;
        hola_sb_init(&h);
        hola_sb_addf(&h, "Earlier in this session (do not redo it or re-read what it already tells you):\n%s\n"
                         "New request:\n%s", opts->history, request);
        arch_task = hola_sb_take(&h);
    }
    int arch_rc = run_role(parent, opts, "architect", ARCHITECT_PROMPT, arch_task ? arch_task : request,
                 HOLA_SUBAGENT_MODE_EXPLORE, 40, &ar);
    free(arch_task);
    if (arch_rc != 0) {
        char msg[512];
        snprintf(msg, sizeof(msg), "workflow: architect failed: %s", ar.error ? ar.error : "unknown");
        out->text = strdup(msg);
        role_free(&ar);
        return -1;
    }
    cJSON *spec = hola_workflow_extract_json(ar.text);
    if (!spec) {
        out->rc = 0;
        out->text = strdup(ar.text && *ar.text ? ar.text : "workflow: the architect returned nothing");
        role_free(&ar);
        return 0;
    }
    role_free(&ar);

    if (strcmp(jstr(spec, "kind"), "change") != 0) {
        const char *ans = jstr(spec, "answer");
        out->rc = 0;
        out->text = strdup(*ans ? ans : jstr(spec, "goal"));
        cJSON_Delete(spec);
        return 0;
    }

    cJSON *steps = cJSON_GetObjectItemCaseSensitive(spec, "steps");
    int nsteps = cJSON_IsArray(steps) ? cJSON_GetArraySize(steps) : 0;
    if (nsteps == 0) {
        out->text = strdup("workflow: the architect planned no steps");
        cJSON_Delete(spec);
        return -1;
    }
    out->steps_total = (unsigned)nsteps;
    save_spec(opts->project_root, request, spec);

    char *spec_head = spec_text(spec);
    say(opts, "\n\xe2\x97\x86 spec\n%s", spec_head);
    int i = 0;
    cJSON *step;
    cJSON_ArrayForEach(step, steps) {
        i++;
        const char *title = jstr(step, "title");
        say(opts, "  %d. %s\n", i, title);
    }

    hola_sb_t report;
    hola_sb_init(&report);
    int failed = 0;
    i = 0;
    cJSON_ArrayForEach(step, steps) {
        i++;
        const char *title = jstr(step, "title");
        const char *done_when = jstr(step, "done_when");
        say(opts, "\n\xe2\x97\x86 PM \xc2\xb7 step %d/%d: %s\n", i, nsteps, title);

        hola_sb_t files;
        hola_sb_init(&files);
        cJSON *fl = cJSON_GetObjectItemCaseSensitive(step, "files");
        cJSON *f;
        cJSON_ArrayForEach(f, fl)
            if (cJSON_IsString(f)) hola_sb_addf(&files, "%s%s", files.len ? ", " : "", f->valuestring);
        char *files_s = hola_sb_take(&files);

        char *feedback = NULL;
        int accepted = 0;
        for (unsigned attempt = 1; attempt <= max_attempts && !accepted; attempt++) {
            hola_sb_t t;
            hola_sb_init(&t);
            hola_sb_addf(&t, "Spec\n%s\nStep %d of %d: %s\nWork: %s\n", spec_head, i, nsteps, title, jstr(step, "work"));
            if (files_s && *files_s) hola_sb_addf(&t, "Files: %s\n", files_s);
            if (*done_when) hola_sb_addf(&t, "Done when: %s\n", done_when);
            if (feedback) hola_sb_addf(&t, "\nYour previous attempt was rejected. Fix exactly this:\n%s\n", feedback);
            char *task = hola_sb_take(&t);
            role_run_t cr;
            run_role(parent, opts, "coder", CODER_PROMPT, task, HOLA_SUBAGENT_MODE_EDIT, 60, &cr);
            free(task);
            if (!cr.ok) {
                free(feedback);
                feedback = strdup(cr.error ? cr.error : "coder failed");
                role_free(&cr);
                continue;
            }
            unsigned touched = cr.files;
            role_free(&cr);

            char *vout = NULL;
            int vrc = touched && opts->verify ? opts->verify(opts->verify_ud, &vout) : -1;
            if (!touched) say(opts, "  no files changed, verify skipped\n");
            else if (vrc > 0) say(opts, "  verify failed (exit %d), QA will judge whether this step caused it\n", vrc);
            else say(opts, vrc == 0 ? "  verify passed\n" : "  verify: nothing to run\n");
            char *vnote = NULL;
            if (vrc > 0) {
                char *tail = tail_str(vout, 3000);
                hola_sb_t vb;
                hola_sb_init(&vb);
                hola_sb_addf(&vb, "FAILED with exit %d. Decide from the output whether this step caused the failure; "
                                  "a failure that was already there or is unrelated does not count against the step:\n%s",
                             vrc, tail);
                free(tail);
                vnote = hola_sb_take(&vb);
            }

            char *findings = NULL;
            hola_sb_t what;
            hola_sb_init(&what);
            hola_sb_addf(&what, "Step %d: %s\nWork: %s", i, title, jstr(step, "work"));
            char *what_s = hola_sb_take(&what);
            char *crit = done_when && *done_when ? strdup(done_when) : strdup("The step's work is done and nothing else broke.");
            int q = qa_check(parent, opts, what_s, crit, vnote ? vnote : (vrc == 0 ? "passed" : NULL), &findings);
            free(what_s);
            free(crit);
            free(vout);
            free(vnote);
            if (q > 0) {
                accepted = 1;
                say(opts, "  \xe2\x9c\x93 QA accepted step %d\n", i);
                free(findings);
            } else {
                say(opts, "  \xe2\x9c\x97 QA rejected step %d (attempt %u/%u)\n", i, attempt, max_attempts);
                free(feedback);
                feedback = findings ? findings : strdup("QA rejected the step");
            }
        }
        free(files_s);
        if (accepted) {
            out->steps_passed++;
            hola_sb_addf(&report, "\xe2\x9c\x93 %d. %s\n", i, title);
        } else {
            failed = 1;
            hola_sb_addf(&report, "\xe2\x9c\x97 %d. %s\n    %s\n", i, title, feedback ? feedback : "not accepted");
            free(feedback);
            break;
        }
        free(feedback);
    }

    if (!failed) {
        const cJSON *acc = cJSON_GetObjectItemCaseSensitive(spec, "acceptance");
        hola_sb_t crit;
        hola_sb_init(&crit);
        add_list(&crit, "Acceptance", acc);
        char *crit_s = hola_sb_take(&crit);
        char *findings = NULL;
        char *vout = NULL;
        int vrc = out->steps_passed && opts->verify ? opts->verify(opts->verify_ud, &vout) : -1;
        say(opts, "\n\xe2\x97\x86 PM \xc2\xb7 final acceptance\n");
        char *vnote = NULL;
        if (vrc > 0) {
            char *tail = tail_str(vout, 3000);
            hola_sb_t vb;
            hola_sb_init(&vb);
            hola_sb_addf(&vb, "FAILED with exit %d. Decide whether the changes caused it; a failure that was "
                              "already there does not count against the spec:\n%s", vrc, tail);
            free(tail);
            vnote = hola_sb_take(&vb);
        }
        int q = qa_check(parent, opts, spec_head, crit_s && *crit_s ? crit_s : "The goal is met.",
                         vnote ? vnote : (vrc == 0 ? "passed" : NULL), &findings);
        free(crit_s);
        free(vout);
        free(vnote);
        if (q > 0) {
            hola_sb_addf(&report, "\nAccepted against the spec.\n");
        } else {
            failed = 1;
            hola_sb_addf(&report, "\nFinal acceptance failed:\n%s\n", findings ? findings : "");
        }
        free(findings);
    }

    out->rc = failed ? 1 : 0;
    hola_sb_t fin;
    hola_sb_init(&fin);
    hola_sb_addf(&fin, "Workflow %s: %u/%u steps accepted.\n%s", failed ? "stopped" : "done",
                 out->steps_passed, out->steps_total, report.data ? report.data : "");
    out->text = hola_sb_take(&fin);
    hola_sb_free(&report);
    free(spec_head);
    cJSON_Delete(spec);
    return out->rc;
}

void hola_workflow_result_free(hola_workflow_result_t *r) {
    if (!r) return;
    free(r->text);
    memset(r, 0, sizeof(*r));
}
