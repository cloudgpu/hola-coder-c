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

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "hola/env.h"
#include "hola/command_safety.h"

static bool check_always(void) { return true; }

#define META_READ \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, true, false, false)
#define META_WRITE \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false)
#define META_EXEC \
    HOLA_TOOL_META(HOLA_TOOL_EFFECT_SHELL_EXEC, HOLA_TOOL_RISK_MEDIUM, true, false, true)

#define CAP_SMALL  6000
#define CAP_MED    12000
#define CAP_LARGE  20000

static void lower_copy(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    size_t i = 0;
    if (src) {
        for (; src[i] && i + 1 < dst_sz; i++) {
            dst[i] = (char)tolower((unsigned char)src[i]);
        }
    }
    dst[i] = '\0';
}

static int contains_any(const char *haystack, const char *const *needles) {
    if (!haystack || !*haystack) return 0;
    for (size_t i = 0; needles[i]; i++) {
        if (strstr(haystack, needles[i])) return 1;
    }
    return 0;
}

static const char *first_env(const char *a, const char *b, const char *c) {
    const char *v = getenv(a);
    if (v && *v) return v;
    v = getenv(b);
    if (v && *v) return v;
    v = getenv(c);
    return (v && *v) ? v : NULL;
}

static int local16g_should_register(void) {
    if (hola_env_bool("HOLA_LOCAL16G", false)) return 1;

    if (hola_env_bool("HOLA_LOCAL16G_DISABLE", false) || !hola_env_bool("HOLA_LOCAL16G", true)) return 0;

    const char *provider = first_env("HOLA_ACTIVE_PROVIDER", "HOLA_PROVIDER", "HOLA_PROFILE");
    const char *model = first_env("HOLA_ACTIVE_MODEL", "HOLA_MODEL", "OPENAI_MODEL");
    if (!model) model = getenv("OLLAMA_MODEL");
    const char *base_url = first_env("HOLA_ACTIVE_BASE_URL", "OPENAI_BASE_URL", "OLLAMA_BASE_URL");
    const char *api_mode = getenv("HOLA_ACTIVE_API_MODE");

    char p[128], m[256], b[512], mode[128];
    lower_copy(p, sizeof(p), provider);
    lower_copy(m, sizeof(m), model);
    lower_copy(b, sizeof(b), base_url);
    lower_copy(mode, sizeof(mode), api_mode);

    const char *const remote_providers[] = {
        "codex", "claude", "anthropic", "openai", "chatgpt", "glm",
        "gemini", "google", "xai", "grok", "groq", "openrouter", "deepinfra",
        "together", "mistral", "fireworks", "perplexity", NULL
    };
    const char *const remote_model_markers[] = {
        ":cloud", "claude", "gpt-", "codex", "gemini", "grok", "glm", NULL
    };
    const char *const local_markers[] = {
        "127.0.0.1", "localhost", "0.0.0.0", "[::1]", "ollama",
        "lmstudio", "llama", "vllm", "kobold", NULL
    };
    const char *const local_providers[] = {
        "local", "bitnet", "ollama", "llama", "llama.cpp", "lmstudio", "vllm", NULL
    };

    if (contains_any(b, local_markers) || contains_any(p, local_providers) ||
        contains_any(mode, local_providers)) {
        return 1;
    }

    if (contains_any(p, remote_providers) || contains_any(b, remote_providers) ||
        contains_any(m, remote_model_markers)) {
        return 0;
    }

    if (!provider && !base_url) {
        return 1;
    }

    return 0;
}

static const char *json_str(const cJSON *args, const char *key) {
    if (!args) return NULL;
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(args, key);
    return (cJSON_IsString(j) && j->valuestring && j->valuestring[0]) ? j->valuestring : NULL;
}

static int json_int(const cJSON *args, const char *key, int def) {
    if (!args) return def;
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(args, key);
    return cJSON_IsNumber(j) ? j->valueint : def;
}

static void sanitize_text(char *s) {
    if (!s) return;
    for (unsigned char *p = (unsigned char *)s; *p; p++) {
        if (*p == '\n' || *p == '\t' || *p == '\r') continue;
        if (*p < 0x20 || *p == 0x7f) *p = '?';

    }
}

static char *slurp_cmd_capped(const char *cmd, size_t cap) {
    FILE *p = popen(cmd, "r");
    if (!p) return NULL;
    char *out = malloc(cap + 128);
    if (!out) { pclose(p); return NULL; }
    size_t off = 0;
    int c = EOF;
    while ((c = fgetc(p)) != EOF && off < cap) {
        unsigned char ch = (unsigned char)c;

        if (ch == 0) continue;
        out[off++] = (char)ch;
    }
    int truncated = (c != EOF);
    while (c != EOF) c = fgetc(p);
    int st = pclose(p);
    out[off] = '\0';
    if (truncated && off + 48 < cap + 128) {
        off += (size_t)snprintf(out + off, 64, "\n…[truncated at %zu bytes]", cap);
    }
    if (WIFEXITED(st) && WEXITSTATUS(st) != 0 && off + 32 < cap + 128) {
        off += (size_t)snprintf(out + off, 64, "\n[exit=%d]", WEXITSTATUS(st));
    }
    out[off] = '\0';
    sanitize_text(out);
    return out;
}

static int ensure_dir(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -1;
    return mkdir(path, 0755);
}

static char *checkpoint_path(void) {
    const char *cwd = getenv("PWD");
    if (!cwd) cwd = ".";
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s/.hola", cwd);
    ensure_dir(dir);
    char *p = malloc(1100);
    if (!p) return NULL;
    snprintf(p, 1100, "%s/l16_checkpoint.md", dir);
    return p;
}

static const char *PLAYBOOK =
"LOCAL16G PLAYBOOK (16 GB VRAM baseline — Qwen3-Coder MoE / llama.cpp)\n"
"\n"
"Hardware reality\n"
"- Single ~16 GB GPU. Prefer hybrid offload; never assume full-GPU Q4/Q5 dense 30B+.\n"
"- Context is scarce. Prefer 16–32k ctx. Keep tool results SHORT.\n"
"- Prefer these tools: l16_outline, l16_read, l16_rg, l16_run, l16_verify, l16_checkpoint.\n"
"- Avoid dumping whole large files; avoid unbounded shell output.\n"
"\n"
"Frontier-task loop (Fable-style)\n"
"1) Scout cheaply: l16_outline + l16_rg (max 20 hits), not full-tree reads.\n"
"2) Plan in 3–7 bullets via l16_checkpoint (not long prose).\n"
"3) Edit smallest surface: search_replace/edit_file over full rewrites.\n"
"4) Verify often: l16_verify or l16_run with capped output after each meaningful change.\n"
"5) On failure: read only the failing region (l16_read lines), fix, re-verify.\n"
"6) Checkpoint progress every ~5 tool turns so recovery is possible if context fills.\n"
"\n"
"Token budget rules\n"
"- One tool call ≈ better than a monologue. Do not narrate plans without acting.\n"
"- Cap command output; if truncated, re-run with a narrower command.\n"
"- Never paste multi-kB blobs into chat; write files and reference paths.\n"
"- If tests fail, quote ≤30 lines of failure context.\n"
"\n"
"When stuck\n"
"- l16_status (VRAM / server health).\n"
"- Shrink scope: one failing test, one function.\n"
"- Re-read TASK/SPEC, not the entire repo.\n";

static hola_tool_result_t *tool_playbook(const char *name, const cJSON *args,
                                         const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;
    return hola_tool_result_new_success(PLAYBOOK);
}

static hola_tool_result_t *tool_status(const char *name, const cJSON *args,
                                       const char *task_id, void *userdata) {
    (void)name; (void)args; (void)task_id; (void)userdata;

    char buf[CAP_SMALL];
    size_t off = 0;

    off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                            "## local16g status\n");

    FILE *g = popen("nvidia-smi --query-gpu=name,memory.total,memory.used,memory.free "
                    "--format=csv,noheader 2>/dev/null", "r");
    if (g) {
        char line[256];
        if (fgets(line, sizeof(line), g)) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "GPU: %s", line);
        } else {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off, "GPU: (nvidia-smi unavailable)\n");
        }
        pclose(g);
    }

    const char *bases[] = {
        "http://127.0.0.1:8083",
        "http://127.0.0.1:8081",
        "http://127.0.0.1:11434",
        NULL
    };
    for (int i = 0; bases[i]; i++) {
        char cmd[512];
        snprintf(cmd, sizeof(cmd),
                 "curl -sS --max-time 1 %s/health 2>/dev/null || "
                 "curl -sS --max-time 1 %s/v1/models 2>/dev/null | head -c 200",
                 bases[i], bases[i]);
        char *out = slurp_cmd_capped(cmd, 300);
        if (out && out[0] && strstr(out, "error") == NULL && strstr(out, "Failed") == NULL) {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                                    "server %s: %s\n", bases[i], out);
        } else {
            off += (size_t)snprintf(buf + off, sizeof(buf) - off,
                                    "server %s: down/unknown\n", bases[i]);
        }
        free(out);
    }

    off += (size_t)snprintf(buf + off, sizeof(buf) - off,
        "\nBudget tips (16 GB):\n"
        "- Prefer l16_* tools for read/search/run (hard-capped output).\n"
        "- Keep edits small; verify after each change.\n"
        "- If context overflows: checkpoint, start a fresh session, continue from .hola/l16_checkpoint.md\n"
        "- Free competing GPU processes (e.g. sd-server) for more layers on-GPU.\n");

    return hola_tool_result_new_success(buf);
}

static hola_tool_result_t *tool_outline(const char *name, const cJSON *args,
                                        const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *path = json_str(args, "path");
    if (!path) return hola_tool_result_new_error("path required", 0);

    FILE *f = fopen(path, "r");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof(msg), "cannot open %s: %s", path, strerror(errno));
        return hola_tool_result_new_error(msg, 0);
    }

    char *out = malloc(CAP_MED);
    if (!out) { fclose(f); return hola_tool_result_new_error("oom", 0); }

    size_t off = 0;
    {
        int hw = snprintf(out, CAP_MED, "outline %s\n", path);
        off = (hw < 0) ? 0 : ((size_t)hw >= CAP_MED ? CAP_MED - 1 : (size_t)hw);
    }

    char line[2048];
    int lineno = 0;
    int hits = 0;
    int max_hits = json_int(args, "max_hits", 80);
    if (max_hits < 1) max_hits = 80;
    if (max_hits > 200) max_hits = 200;

    while (fgets(line, sizeof(line), f) && hits < max_hits && off + 200 < CAP_MED) {
        lineno++;

        const char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        int interesting = 0;
        if (strncmp(s, "def ", 4) == 0 || strncmp(s, "class ", 6) == 0 ||
            strncmp(s, "async def ", 10) == 0 ||
            strncmp(s, "function ", 9) == 0 || strncmp(s, "export ", 7) == 0 ||
            strncmp(s, "pub fn ", 7) == 0 || strncmp(s, "fn ", 3) == 0 ||
            strncmp(s, "func ", 5) == 0 || strncmp(s, "type ", 5) == 0 ||
            strncmp(s, "impl ", 5) == 0 || strncmp(s, "struct ", 7) == 0 ||
            strncmp(s, "interface ", 10) == 0 || strncmp(s, "enum ", 5) == 0 ||
            (strncmp(s, "pub ", 4) == 0 && strstr(s, " fn ")) ||
            strncmp(s, "#include", 8) == 0 ||
            (s[0] == '#' && (strncmp(s, "## ", 3) == 0 || strncmp(s, "# ", 2) == 0))) {
            interesting = 1;
        }
        if (interesting) {

            size_t len = strlen(line);
            while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
            if (len > 160) { line[157] = '.'; line[158] = '.'; line[159] = '.'; line[160] = 0; }
            off += (size_t)snprintf(out + off, CAP_MED - off, "%6d: %s\n", lineno, line);
            hits++;
        }
    }
    fclose(f);
    if (hits == 0) {
        off += (size_t)snprintf(out + off, CAP_MED - off, "(no defs matched; try l16_read)\n");
    }
    hola_tool_result_t *res = hola_tool_result_new_success(out);
    free(out);
    return res;
}

static hola_tool_result_t *tool_read(const char *name, const cJSON *args,
                                     const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *path = json_str(args, "path");
    if (!path) return hola_tool_result_new_error("path required", 0);
    int start = json_int(args, "start_line", 1);
    int end = json_int(args, "end_line", start + 120);
    int max_chars = json_int(args, "max_chars", CAP_MED);
    if (start < 1) start = 1;
    if (end < start) end = start;
    if (end - start > 400) end = start + 400;
    if (max_chars < 500) max_chars = 500;
    if (max_chars > CAP_LARGE) max_chars = CAP_LARGE;

    FILE *f = fopen(path, "r");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof(msg), "cannot open %s: %s", path, strerror(errno));
        return hola_tool_result_new_error(msg, 0);
    }

    char *out = malloc((size_t)max_chars + 256);
    if (!out) { fclose(f); return hola_tool_result_new_error("oom", 0); }
    const size_t cap = (size_t)max_chars + 256;

    char hdr[256];
    int hw = snprintf(hdr, sizeof(hdr), "=== %s [%d-%d] ===\n", path, start, end);
    size_t off = 0;
    if (hw > 0) {
        size_t n = (size_t)hw;
        if (n > sizeof(hdr) - 1) n = sizeof(hdr) - 1;
        if (n > cap - 1) n = cap - 1;
        memcpy(out, hdr, n);
        off = n;
    }
    out[off] = '\0';

    char line[4096];
    int lineno = 0;
    int truncated = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        if (lineno < start) continue;
        if (lineno > end) break;
        size_t remain = off < (size_t)max_chars ? (size_t)max_chars - off : 0;
        if (remain < 32) { truncated = 1; break; }
        int wr = snprintf(out + off, remain, "%6d|%s", lineno, line);
        if (wr < 0) break;
        if ((size_t)wr >= remain) {

            off += remain - 1;
            truncated = 1;
            break;
        }
        off += (size_t)wr;
    }
    fclose(f);
    if (truncated) {
        size_t room = cap - off;
        if (room > 32) {
            off += (size_t)snprintf(out + off, room < 64 ? room : 64,
                                    "\n…[max_chars reached]\n");
        }
    }
    hola_tool_result_t *res = hola_tool_result_new_success(out);
    free(out);
    return res;
}

static hola_tool_result_t *tool_rg(const char *name, const cJSON *args,
                                   const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *pattern = json_str(args, "pattern");
    if (!pattern) return hola_tool_result_new_error("pattern required", 0);
    const char *path = json_str(args, "path");
    if (!path) path = ".";
    int max_matches = json_int(args, "max_matches", 20);
    if (max_matches < 1) max_matches = 1;
    if (max_matches > 50) max_matches = 50;

    char *qpat = hola_shell_quote(pattern);
    char *qpath = hola_shell_quote(path);
    if (!qpat || !qpath) {
        free(qpat);
        free(qpath);
        return hola_tool_result_new_error("oom", 0);
    }
    const char *fmt = "if command -v rg >/dev/null 2>&1; then "
                      "rg -n --no-heading -m %d -S -- %s %s 2>/dev/null; "
                      "else grep -RIn -- %s %s 2>/dev/null | head -n %d; fi";
    int need = snprintf(NULL, 0, fmt, max_matches, qpat, qpath, qpat, qpath, max_matches);
    char *cmd = need > 0 ? malloc((size_t)need + 1) : NULL;
    if (!cmd) {
        free(qpat);
        free(qpath);
        return hola_tool_result_new_error("oom", 0);
    }
    snprintf(cmd, (size_t)need + 1, fmt, max_matches, qpat, qpath, qpat, qpath, max_matches);
    free(qpat);
    free(qpath);

    char *out = slurp_cmd_capped(cmd, CAP_MED);
    free(cmd);
    if (!out) return hola_tool_result_new_error("search failed", 0);
    if (!out[0]) {
        free(out);
        return hola_tool_result_new_success("(no matches)");
    }
    hola_tool_result_t *res = hola_tool_result_new_success(out);
    free(out);
    return res;
}

static hola_tool_result_t *tool_run(const char *name, const cJSON *args,
                                    const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *command = json_str(args, "command");
    if (!command) return hola_tool_result_new_error("command required", 0);
    int max_chars = json_int(args, "max_chars", 8000);
    if (max_chars < 200) max_chars = 200;
    if (max_chars > CAP_LARGE) max_chars = CAP_LARGE;
    int timeout_sec = json_int(args, "timeout_sec", 60);
    if (timeout_sec < 1) timeout_sec = 1;
    if (timeout_sec > 300) timeout_sec = 300;

    hola_command_options_t opt = hola_command_options_default();
    opt.timeout_ms = (unsigned)timeout_sec * 1000;
    opt.max_output_bytes = (size_t)max_chars;
    opt.risk = HOLA_RISK_LOW;
    opt.block_dangerous = false;

    hola_command_result_t *cres = hola_command_run(command, &opt);
    if (!cres) return hola_tool_result_new_error("run failed", 0);

    char *out = cres->output ? strdup(cres->output) : strdup("");
    if (!out) { hola_command_result_free(cres); return hola_tool_result_new_error("oom", 0); }
    sanitize_text(out);

    size_t n = strlen(out);
    char *wrapped = malloc(n + 192);
    if (!wrapped) { free(out); hola_command_result_free(cres); return hola_tool_result_new_error("oom", 0); }
    int off = snprintf(wrapped, n + 192, "$ %s\n%s", command, out);
    free(out);
    if (off > 0 && (size_t)off < n + 192) {
        if (cres->truncated)
            off += snprintf(wrapped + off, n + 192 - (size_t)off,
                            "\n…[truncated at %d bytes]", max_chars);
        if (cres->timed_out)
            off += snprintf(wrapped + off, n + 192 - (size_t)off,
                            "\n[timed out after %ds - the command (or something it started "
                            "in the background) was still running and was killed]",
                            timeout_sec);
        else if (cres->exit_code != 0)
            snprintf(wrapped + off, n + 192 - (size_t)off, "\n[exit=%d]", cres->exit_code);
    }
    hola_command_result_free(cres);
    hola_tool_result_t *res = hola_tool_result_new_success(wrapped);
    free(wrapped);
    return res;
}

static hola_tool_result_t *tool_verify(const char *name, const cJSON *args,
                                       const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *command = json_str(args, "command");
    if (!command) return hola_tool_result_new_error("command required", 0);
    int tail_lines = json_int(args, "tail_lines", 40);
    if (tail_lines < 5) tail_lines = 5;
    if (tail_lines > 80) tail_lines = 80;

    hola_command_options_t opt = hola_command_options_default();
    opt.timeout_ms = 120000;
    opt.max_output_bytes = CAP_MED;
    opt.risk = HOLA_RISK_LOW;
    opt.block_dangerous = false;

    hola_command_result_t *cres = hola_command_run(command, &opt);
    if (!cres) return hola_tool_result_new_error("run failed", 0);

    const char *full = cres->output ? cres->output : "";
    size_t full_len = strlen(full);
    int lines_seen = 0;
    size_t tail_start = full_len;
    for (size_t i = full_len; i > 0; i--) {
        if (full[i - 1] == '\n') {
            lines_seen++;
            if (lines_seen > tail_lines) { tail_start = i; break; }
        }
        if (i == 1) tail_start = 0;
    }
    const char *tail = full + tail_start;

    char *msg = malloc(strlen(tail) + 256);
    if (!msg) { hola_command_result_free(cres); return hola_tool_result_new_error("oom", 0); }
    int off = snprintf(msg, strlen(tail) + 256,
             "VERIFY %s\ncommand: %s\nexit: %d%s%s\n--- tail ---\n%s",
             (!cres->timed_out && cres->exit_code == 0) ? "PASS" : "FAIL",
             command, cres->exit_code,
             cres->timed_out ? " [TIMED OUT - the command (or something it started in the "
                                "background) was still running and was killed]" : "",
             cres->truncated ? " [output truncated]" : "",
             tail);
    (void)off;
    hola_command_result_free(cres);
    hola_tool_result_t *res = hola_tool_result_new_success(msg);
    free(msg);
    return res;
}

static hola_tool_result_t *tool_checkpoint(const char *name, const cJSON *args,
                                           const char *task_id, void *userdata) {
    (void)name; (void)task_id; (void)userdata;
    const char *action = json_str(args, "action");
    if (!action) action = "get";
    char *path = checkpoint_path();
    if (!path) return hola_tool_result_new_error("checkpoint path failed", 0);

    if (strcmp(action, "get") == 0) {
        FILE *f = fopen(path, "r");
        if (!f) {
            free(path);
            return hola_tool_result_new_success("(no checkpoint yet — call l16_checkpoint action=set)");
        }
        char *buf = malloc(CAP_MED);
        if (!buf) { fclose(f); free(path); return hola_tool_result_new_error("oom", 0); }
        size_t n = fread(buf, 1, CAP_MED - 1, f);
        buf[n] = 0;
        fclose(f);
        char *msg = malloc(n + 128);
        snprintf(msg, n + 128, "checkpoint %s\n%s", path, buf);
        free(buf);
        free(path);
        hola_tool_result_t *res = hola_tool_result_new_success(msg);
        free(msg);
        return res;
    }

    if (strcmp(action, "set") == 0 || strcmp(action, "append") == 0) {
        const char *note = json_str(args, "note");
        if (!note) { free(path); return hola_tool_result_new_error("note required for set/append", 0); }
        const char *mode = (strcmp(action, "append") == 0) ? "a" : "w";
        FILE *f = fopen(path, mode);
        if (!f) {
            char msg[256];
            snprintf(msg, sizeof(msg), "cannot write %s: %s", path, strerror(errno));
            free(path);
            return hola_tool_result_new_error(msg, 0);
        }
        time_t now = time(NULL);
        fprintf(f, "\n## %s\n%s\n", ctime(&now), note);
        fclose(f);
        char msg[512];
        snprintf(msg, sizeof(msg), "checkpoint %s (%s) ok", path, action);
        free(path);
        return hola_tool_result_new_success(msg);
    }

    free(path);
    return hola_tool_result_new_error("action must be get|set|append", 0);
}

static int reg(const char *name, const char *toolset, const char *desc,
               const char *params_json, hola_tool_metadata_t meta,
               hola_tool_handler_fn handler, size_t max_result,
               hola_tool_registry_t *registry) {
    cJSON *params = cJSON_Parse(params_json);
    if (!params) {
        fprintf(stderr, "local16g: bad schema for %s\n", name);
        return -1;
    }
    hola_tool_schema_t schema = {
        .name = (char *)name,
        .description = (char *)desc,
        .parameters = params
    };
    int rc = hola_tool_registry_register(registry, name, toolset, &schema, &meta,
                                         handler, check_always, false, "💾", max_result);
    cJSON_Delete(params);
    return rc;
}

int hola_plugin_register(hola_tool_registry_t *registry, hola_plugin_desc_t *out_desc) {
    if (!registry || !out_desc) return -1;
    out_desc->name = "local16g";
    out_desc->version = "0.1.0";
    out_desc->description =
        "16 GB VRAM local-coding optimizers: capped read/search/run, checkpoints, playbook";
    out_desc->api_version = HOLA_PLUGIN_API_VERSION;

    if (!local16g_should_register()) {
        if (hola_env_bool("HOLA_LOCAL16G_DEBUG", false)) {
            fprintf(stderr, "local16g: skipped for non-local active provider/model\n");
        }
        return 0;
    }

    int rc = 0;
    rc |= reg("l16_playbook", "local16g",
              "Load the 16GB-local frontier coding playbook. Call once at task start.",
              "{\"type\":\"object\",\"properties\":{},\"required\":[]}",
              META_READ, tool_playbook, CAP_SMALL, registry);

    rc |= reg("l16_status", "local16g",
              "GPU VRAM + local model server health + budget tips for 16GB hosts.",
              "{\"type\":\"object\",\"properties\":{},\"required\":[]}",
              META_READ, tool_status, CAP_SMALL, registry);

    rc |= reg("l16_outline", "local16g",
              "Structural outline of a source file (defs/classes) with line numbers. Prefer before full reads.",
              "{\"type\":\"object\",\"properties\":{"
              "\"path\":{\"type\":\"string\"},"
              "\"max_hits\":{\"type\":\"integer\"}"
              "},\"required\":[\"path\"]}",
              META_READ, tool_outline, CAP_MED, registry);

    rc |= reg("l16_read", "local16g",
              "Read a line range from a file with hard char cap. Prefer over full-file reads.",
              "{\"type\":\"object\",\"properties\":{"
              "\"path\":{\"type\":\"string\"},"
              "\"start_line\":{\"type\":\"integer\"},"
              "\"end_line\":{\"type\":\"integer\"},"
              "\"max_chars\":{\"type\":\"integer\"}"
              "},\"required\":[\"path\"]}",
              META_READ, tool_read, CAP_LARGE, registry);

    rc |= reg("l16_rg", "local16g",
              "Search code with a hard match cap (default 20). Prefer over unbounded grep.",
              "{\"type\":\"object\",\"properties\":{"
              "\"pattern\":{\"type\":\"string\"},"
              "\"path\":{\"type\":\"string\"},"
              "\"max_matches\":{\"type\":\"integer\"}"
              "},\"required\":[\"pattern\"]}",
              META_READ, tool_rg, CAP_MED, registry);

    rc |= reg("l16_run", "local16g",
              "Run a shell command with timeout and hard output cap (default 8k chars).",
              "{\"type\":\"object\",\"properties\":{"
              "\"command\":{\"type\":\"string\"},"
              "\"max_chars\":{\"type\":\"integer\"},"
              "\"timeout_sec\":{\"type\":\"integer\"}"
              "},\"required\":[\"command\"]}",
              META_EXEC, tool_run, CAP_LARGE, registry);

    rc |= reg("l16_verify", "local16g",
              "Run a verify/test command; returns PASS/FAIL + short tail. Ideal after each edit.",
              "{\"type\":\"object\",\"properties\":{"
              "\"command\":{\"type\":\"string\"},"
              "\"tail_lines\":{\"type\":\"integer\"}"
              "},\"required\":[\"command\"]}",
              META_EXEC, tool_verify, CAP_MED, registry);

    rc |= reg("l16_checkpoint", "local16g",
              "Get/set durable task progress at .hola/l16_checkpoint.md (survives context pressure).",
              "{\"type\":\"object\",\"properties\":{"
              "\"action\":{\"type\":\"string\",\"description\":\"get|set|append\"},"
              "\"note\":{\"type\":\"string\"}"
              "},\"required\":[]}",
              META_WRITE, tool_checkpoint, CAP_MED, registry);

    if (getenv("HOLA_VERBOSE"))
        fprintf(stderr, "local16g: registered 8 tools for 16GB-local frontier coding\n");
    return rc == 0 ? 0 : -1;
}
