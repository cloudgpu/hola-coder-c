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

#include "cloud_cli.h"

#include "hola/hola_dir.h"
#include "hola/host.h"
#include "hola/host_cloud.h"
#include "hola/host_sandbox.h"
#include "host_service.h"

#include "cJSON.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "hola/fs.h"

static void hola_dir_path(char *out, size_t cap) {
    const char *home = hola_home_dir();
    snprintf(out, cap, "%.*s/.hola", (int)(cap > 16 ? cap - 16 : 0), home && *home ? home : ".");
}

static void host_dir_path(char *out, size_t cap) {
    char d[PATH_MAX];
    hola_dir_path(d, sizeof d);
    snprintf(out, cap, "%.*s/host", (int)(cap > 8 ? cap - 8 : 0), d);
}

static const char *env_or(const char *name, const char *dflt) {
    const char *v = getenv(name);
    return v && *v ? v : dflt;
}

typedef struct {
    const hola_cloud_env_t *env;
    char guc[300], app[300], relay[200];
    int relay_tls;
} cloud_target_t;

static void resolve_target(const hola_cloud_creds_t *stored, const hola_cloud_env_t *chosen, cloud_target_t *t) {
    const hola_cloud_env_t *env = chosen;
    if (!env && stored && stored->env[0]) env = hola_cloud_env_find(stored->env);
    if (!env) env = hola_cloud_env_default();
    t->env = env;
    int use_stored = stored && (!chosen || (stored->env[0] && strcmp(stored->env, chosen->name) == 0));
    snprintf(t->guc, sizeof t->guc, "%s", env_or("HOLA_CLOUD_URL", use_stored && stored->base_url[0] ? stored->base_url : env->guc_url));
    snprintf(t->app, sizeof t->app, "%s", env_or("HOLA_APP_URL", use_stored && stored->app_url[0] ? stored->app_url : env->app_url));
    snprintf(t->relay, sizeof t->relay, "%s", env_or("HOLA_RELAY", use_stored && stored->relay[0] ? stored->relay : env->relay));
    const char *tls = getenv("HOLA_RELAY_TLS");
    if (tls && *tls) t->relay_tls = strcmp(tls, "0") != 0;
    else t->relay_tls = use_stored && stored->relay_tls >= 0 ? stored->relay_tls : env->relay_tls;
}

static const char *const PLANS[] = {"hola-code-fast", "hola-code", "hola-code-pro", "hola-code-auto"};

static double plan_temperature(const char *plan) {
    if (strcmp(plan, "hola-code-pro") == 0) return 0.2;
    if (strcmp(plan, "hola-code-auto") == 0) return 0.5;
    return 0.7;
}

static cJSON *plan_profile(const char *plan, const hola_cloud_creds_t *c) {
    cJSON *p = cJSON_CreateObject();
    char api[400];
    snprintf(api, sizeof api, "%.*s/v1", 380, c->base_url[0] ? c->base_url : HOLA_CLOUD_DEFAULT_URL);
    if (c->api_base[0]) snprintf(api, sizeof api, "%s", c->api_base);
    cJSON_AddStringToObject(p, "model", plan);
    cJSON_AddStringToObject(p, "base_url", api);
    cJSON_AddStringToObject(p, "api_key", c->token);
    cJSON_AddNumberToObject(p, "max_tokens", 32768);
    cJSON_AddNumberToObject(p, "context_length", 131072);
    cJSON_AddStringToObject(p, "tool_call_parser", "openai");
    cJSON_AddNumberToObject(p, "temperature", plan_temperature(plan));
    cJSON_AddFalseToObject(p, "disable_thinking");
    cJSON_AddFalseToObject(p, "skip_context_files");
    cJSON *conv = cJSON_AddObjectToObject(p, "convergence");
    cJSON_AddStringToObject(conv, "mode", "balanced");
    cJSON_AddNumberToObject(conv, "max_visible_tools", 32);
    cJSON_AddNumberToObject(conv, "max_discovery_turns", 8);
    cJSON_AddNumberToObject(conv, "max_consecutive_readonly_turns", 8);
    cJSON_AddNumberToObject(conv, "max_convergence_nudges", 4);
    cJSON_AddNumberToObject(conv, "max_schema_repair_attempts", 2);
    cJSON_AddNumberToObject(conv, "max_unrelated_paths", 0);
    cJSON_AddFalseToObject(conv, "phase_enforcement");
    cJSON_AddFalseToObject(conv, "dynamic_tool_filtering");
    cJSON_AddTrueToObject(conv, "auto_schema_repair");
    cJSON_AddTrueToObject(conv, "project_grounding");
    cJSON_AddTrueToObject(conv, "include_project_manifest");
    cJSON_AddFalseToObject(conv, "restrict_unrelated_paths");
    cJSON_AddTrueToObject(conv, "prefer_task_effect_tools");
    cJSON_AddTrueToObject(conv, "allow_all_tools_when_relevant");
    return p;
}

static cJSON *read_json_file(const char *path) {

    char *b = hola_read_file(path, 8u * 1024 * 1024 - 1, NULL);
    if (!b) return NULL;
    cJSON *j = cJSON_Parse(b);
    free(b);
    return j;
}

static int write_private(const char *path, const char *text) {
    char tmp[PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text);
    if (fd >= 0 && close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) unlink(tmp);
    else chmod(path, 0600);
    return ok ? 0 : -1;
}

static int write_cloud_profiles(const hola_cloud_creds_t *c) {
    char dir[PATH_MAX], path[PATH_MAX + 32];
    hola_dir_path(dir, sizeof dir);
    hola_fs_mkdir_p(dir, 0700);
    snprintf(path, sizeof path, "%.*s/profiles.json", PATH_MAX - 1, dir);
    cJSON *root = read_json_file(path);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); root = cJSON_CreateObject(); }
    cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root, "profiles");
    if (!cJSON_IsObject(profiles)) {
        cJSON_DeleteItemFromObjectCaseSensitive(root, "profiles");
        profiles = cJSON_AddObjectToObject(root, "profiles");
    }
    for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++) {
        cJSON_DeleteItemFromObjectCaseSensitive(profiles, PLANS[i]);
        cJSON_AddItemToObject(profiles, PLANS[i], plan_profile(PLANS[i], c));
    }
    const cJSON *def = cJSON_GetObjectItemCaseSensitive(root, "default");
    if (!cJSON_IsString(def) || !cJSON_GetObjectItemCaseSensitive(profiles, def->valuestring)) {
        cJSON_DeleteItemFromObjectCaseSensitive(root, "default");
        cJSON_AddStringToObject(root, "default", PLANS[0]);
    }
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    int rc = text ? write_private(path, text) : -1;
    cJSON_free(text);
    return rc;
}

static void remove_cloud_profiles(const hola_cloud_creds_t *c) {
    char dir[PATH_MAX], path[PATH_MAX + 32];
    hola_dir_path(dir, sizeof dir);
    snprintf(path, sizeof path, "%.*s/profiles.json", PATH_MAX - 1, dir);
    cJSON *root = read_json_file(path);
    cJSON *profiles = root ? cJSON_GetObjectItemCaseSensitive(root, "profiles") : NULL;
    if (!cJSON_IsObject(profiles)) { cJSON_Delete(root); return; }
    char api[400];
    snprintf(api, sizeof api, "%.*s/v1", 380, c->base_url[0] ? c->base_url : HOLA_CLOUD_DEFAULT_URL);
    if (c->api_base[0]) snprintf(api, sizeof api, "%s", c->api_base);
    for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++) {
        cJSON *p = cJSON_GetObjectItemCaseSensitive(profiles, PLANS[i]);
        const cJSON *bu = p ? cJSON_GetObjectItemCaseSensitive(p, "base_url") : NULL;
        if (cJSON_IsString(bu) && strcmp(bu->valuestring, api) == 0) cJSON_DeleteItemFromObjectCaseSensitive(profiles, PLANS[i]);
    }
    const cJSON *def = cJSON_GetObjectItemCaseSensitive(root, "default");
    if (cJSON_IsString(def) && !cJSON_GetObjectItemCaseSensitive(profiles, def->valuestring)) cJSON_DeleteItemFromObjectCaseSensitive(root, "default");
    char *text = cJSON_Print(root);
    if (text) write_private(path, text);
    cJSON_free(text);
    cJSON_Delete(root);
}

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }
static int abort_cb(void *u) { (void)u; return g_stop; }

static void pid_path(char *out, size_t cap) {
    char d[PATH_MAX];
    host_dir_path(d, sizeof d);
    snprintf(out, cap, "%.*s/host.pid", (int)(cap > 12 ? cap - 12 : 0), d);
}

static pid_t read_pid(void) {
    char p[PATH_MAX + 16];
    pid_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    long pid = 0;
    if (f) { if (fscanf(f, "%ld", &pid) != 1) pid = 0; fclose(f); }
    return pid > 1 && kill((pid_t)pid, 0) == 0 ? (pid_t)pid : 0;
}

static void self_exe(char *out, size_t cap, const char *fallback) {
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    if (n > 0) { out[n] = '\0'; return; }
    snprintf(out, cap, "%s", fallback && *fallback ? fallback : "hola-coder");
}

static int print_root(void *ctx, const char *root) {
    int *n = ctx;
    printf("  %s\n", root);
    (*n)++;
    return 0;
}

static void print_sharing(const char *cdir) {
    char home[PATH_MAX];
    int n = 0;
    if (snprintf(home, sizeof home, "%s/home", cdir) >= (int)sizeof home) home[0] = '\0';
    printf("Hola home: %s\n", home);
    printf("Shared folders (the only folders the browser can open):\n");
    hola_host_roots_list(cdir, print_root, &n);
    if (n == 0) printf("  (none; run: hola-coder host allow <folder>)\n");
}

static int share_add(const char *cdir, const char *dir) {
    return hola_host_roots_add(cdir, dir);
}

static int share_folder(const char *dir, int allow) {
    char cdir[PATH_MAX], real[PATH_MAX];
    if (!dir || !*dir) {
        fprintf(stderr, "Usage: hola-coder host %s <folder>\n", allow ? "allow" : "deny");
        return 2;
    }
    hola_dir_path(cdir, sizeof cdir);
    if (allow) {
        if (share_add(cdir, dir) != 0) {
            fprintf(stderr, "hola-coder: %s is not a folder\n", dir);
            return 1;
        }
        printf("Shared: %s\n", realpath(dir, real) ? real : dir);
        printf("A running host picks this up at once.\n");
        return 0;
    }
    {
        int rc = hola_host_roots_remove(cdir, dir);
        if (rc == 1) { printf("%s was not shared.\n", dir); return 0; }
        if (rc != 0) { fprintf(stderr, "hola-coder: could not stop sharing %s\n", dir); return 1; }
        printf("No longer shared: %s\n", dir);
        return 0;
    }
}

#define NOT_A_PROJECT_MSG "Run this inside a project folder, not your home directory"

static int share_and_queue_open(const char *cdir, const char *dir, char real[PATH_MAX], const char **why) {
    char home[PATH_MAX] = "", hdir[PATH_MAX], queue[PATH_MAX + 32];
    const char *env_home = getenv("HOME");
    cJSON *arr, *item;
    char *text;
    int have = 0, rc;

    if (!dir || !realpath(dir, real)) { *why = "is not a folder"; return 2; }
    if (env_home && *env_home && !realpath(env_home, home)) home[0] = '\0';
    if (!hola_host_dir_is_project_candidate(real, home)) { *why = NOT_A_PROJECT_MSG; return 1; }
    if (share_add(cdir, real) != 0) { *why = "is not a folder"; return 2; }

    host_dir_path(hdir, sizeof hdir);
    hola_fs_mkdir_p(hdir, 0700);
    snprintf(queue, sizeof queue, "%s/open-requests.json", hdir);
    arr = read_json_file(queue);
    if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); arr = cJSON_CreateArray(); }
    cJSON_ArrayForEach(item, arr)
        if (cJSON_IsString(item) && item->valuestring && strcmp(item->valuestring, real) == 0) have = 1;
    if (!have) cJSON_AddItemToArray(arr, cJSON_CreateString(real));
    text = cJSON_Print(arr);
    cJSON_Delete(arr);
    rc = text ? write_private(queue, text) : -1;
    cJSON_free(text);
    if (rc != 0) { *why = "could not be queued for the host"; return 2; }
    return 0;
}

static int open_folder(const char *dir) {
    char cdir[PATH_MAX], real[PATH_MAX];
    const char *why = NULL;
    hola_dir_path(cdir, sizeof cdir);
    int rc = share_and_queue_open(cdir, dir, real, &why);
    if (rc == 0) {
        printf("Shared and opened: %s\n", real);
        printf("The host opens it within a second (at its next start if it is stopped).\n");
        return 0;
    }
    if (rc == 1) fprintf(stderr, "hola-coder: %s\n", why);
    else fprintf(stderr, "hola-coder: %s %s\n", dir, why);
    return 1;
}

static int run_host(const char *exe) {
    char hdir[PATH_MAX], cdir[PATH_MAX], home[PATH_MAX];
    hola_dir_path(cdir, sizeof cdir);
    host_dir_path(hdir, sizeof hdir);
    hola_cloud_creds_t creds;
    if (hola_cloud_creds_load(cdir, &creds) != 0) {
        fprintf(stderr, "hola-coder: this computer is not signed in. Run: hola-coder login\n");
        return 2;
    }
    char pidp[PATH_MAX + 16];
    pid_path(pidp, sizeof pidp);
    pid_t other = read_pid();
    if (other && other != getpid()) { fprintf(stderr, "[hola-host] already running (pid %ld)\n", (long)other); return 0; }
    hola_fs_mkdir_p(hdir, 0700);
    FILE *pf = fopen(pidp, "w");
    if (pf) { fprintf(pf, "%ld\n", (long)getpid()); fclose(pf); chmod(pidp, 0600); }
    if (hola_host_home_prepare(cdir, getenv("HOME"), home, sizeof home) != 0) {
        fprintf(stderr, "hola-coder: cannot prepare the Hola home in %s/home\n", cdir);
        return 1;
    }
    const char *agent_argv[] = {exe, "-d", NULL};
    cloud_target_t target;
    resolve_target(&creds, NULL, &target);
    hola_host_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.home_dir = hdir;
    cfg.relay_endpoint = target.relay;
    cfg.relay_use_tls = target.relay_tls;
    cfg.app_base_url = target.app;
    cfg.version = HOLA_CODER_VERSION;
    cfg.agent_argv = agent_argv;
    cfg.sandboxed = 1;
    hola_host_t *h = hola_host_create(&cfg);
    if (!h) { fprintf(stderr, "hola-coder: cannot set up the host in %s\n", hdir); return 1; }
    if (hola_host_start(h) != 0) { fprintf(stderr, "hola-coder: cannot reach the relay setup\n"); hola_host_destroy(h); return 1; }
    hola_host_process_open_requests(h);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    int registered = 0;
    time_t next_try = 0;
    fprintf(stderr, "[hola-host] running as %s (%s)\n", hola_host_server_id(h), hola_host_hostname(h));
    while (!g_stop) {
        time_t now = time(NULL);
        hola_host_process_open_requests(h);
        if (now >= next_try) {
            char err[200] = "";
            if (hola_cloud_register_host(&creds, hola_host_server_id(h), hola_host_public_key_b64(h), hola_host_hostname(h),
                                         hola_host_relay_endpoint(h), hola_host_relay_use_tls(h), err, sizeof err) == 0) {
                if (!registered) fprintf(stderr, "[hola-host] registered with CloudGPU\n");
                registered = 1;
                next_try = now + 3600;
            } else {
                fprintf(stderr, "[hola-host] could not register: %s (retrying)\n", err);
                registered = 0;
                next_try = now + 30;
            }
        }
        struct timespec ts = {1, 0};
        nanosleep(&ts, NULL);
    }
    hola_host_destroy(h);
    unlink(pidp);
    return 0;
}

static int start_host_background(const char *exe) {
    char hdir[PATH_MAX], pidp[PATH_MAX + 16], logp[PATH_MAX + 16];
    host_dir_path(hdir, sizeof hdir);
    hola_fs_mkdir_p(hdir, 0700);
    pid_path(pidp, sizeof pidp);
    snprintf(logp, sizeof logp, "%.*s/host.log", PATH_MAX - 1, hdir);
    pid_t running = read_pid();
    if (running) { printf("The host is already running (pid %ld).\n", (long)running); return 0; }
    if (hola_host_service_installed()) {
        char msg[300];
        int rc = hola_host_service_control(1, msg, sizeof msg);
        printf("%s\n", msg);
        return rc == 0 ? 0 : 1;
    }
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 1; }
    if (pid == 0) {
        setsid();
        int fd = open(logp, O_WRONLY | O_CREAT | O_APPEND, 0600);
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
        FILE *pf = fopen(pidp, "w");
        if (pf) { fprintf(pf, "%ld\n", (long)getpid()); fclose(pf); chmod(pidp, 0600); }
        int rc = run_host(exe);
        unlink(pidp);
        _exit(rc);
    }
    for (int i = 0; i < 20; i++) {
        struct timespec ts = {0, 100 * 1000000L};
        nanosleep(&ts, NULL);
        int st;
        if (waitpid(pid, &st, WNOHANG) == pid) { fprintf(stderr, "The host stopped right away; see %s\n", logp); return 1; }
    }
    printf("The host is running in the background (pid %ld). Log: %s\n", (long)pid, logp);
    return 0;
}

static int stop_host(void) {
    if (hola_host_service_installed()) {
        char msg[300];
        int rc = hola_host_service_control(0, msg, sizeof msg);
        printf("%s\n", msg);
        if (rc == 0 || !read_pid()) return rc == 0 ? 0 : 1;
    }
    pid_t pid = read_pid();
    if (!pid) { printf("The host is not running.\n"); return 0; }
    kill(pid, SIGTERM);
    for (int i = 0; i < 50; i++) {
        if (kill(pid, 0) != 0) break;
        struct timespec ts = {0, 100 * 1000000L};
        nanosleep(&ts, NULL);
    }
    printf("The host stopped.\n");
    return 0;
}

static int host_status(void) {
    char cdir[PATH_MAX], hdir[PATH_MAX], p[PATH_MAX + 32];
    hola_dir_path(cdir, sizeof cdir);
    host_dir_path(hdir, sizeof hdir);
    hola_cloud_creds_t c;
    int signed_in = hola_cloud_creds_load(cdir, &c) == 0;
    printf("Signed in: %s%s%s\n", signed_in ? "yes" : "no", signed_in && c.email[0] ? " as " : "", signed_in ? c.email : "");
    pid_t pid = read_pid();
    printf("Host: %s", pid ? "running" : "stopped");
    if (pid) printf(" (pid %ld)", (long)pid);
    printf("\n");
    printf("Service: %s\n", hola_host_service_installed() ? "installed (starts at login, restarts if it exits)"
                                                           : "not installed (hola-coder host install)");
    snprintf(p, sizeof p, "%.*s/server-id", PATH_MAX - 1, hdir);
    FILE *f = fopen(p, "r");
    char sid[80] = "";
    if (f) { if (fscanf(f, "%79s", sid) != 1) sid[0] = '\0'; fclose(f); }
    if (sid[0]) printf("This computer: %s\n", sid);
    cloud_target_t t;
    resolve_target(signed_in ? &c : NULL, NULL, &t);
    print_sharing(cdir);
    printf("Environment: %s (sign-in %s, relay %s, app %s)\n", t.env->name, t.guc, t.relay, t.app);
    printf("Open: %s\n", t.app);
    return 0;
}

static void open_browser(const char *url) {
    if (getenv("HOLA_NO_BROWSER")) return;
#ifdef __APPLE__
    const char *opener = "open";
#else
    const char *opener = "xdg-open";
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) return;
#endif
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); dup2(nul, 0); }
        execlp(opener, opener, url, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) waitpid(pid, NULL, WNOHANG);
}

static void emit_json_line(cJSON *o) {
    char *t = cJSON_PrintUnformatted(o);
    if (t) { printf("%s\n", t); fflush(stdout); cJSON_free(t); }
    cJSON_Delete(o);
}

static int login_error_json(const char *msg) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "error");
    cJSON_AddStringToObject(o, "message", msg && *msg ? msg : "the sign-in failed");
    emit_json_line(o);
    return 1;
}

static int do_login(const char *exe, int start_host, const char *url_arg, const char *env_name, int json) {
    char cdir[PATH_MAX], err[240] = "", name[128] = "this computer";
    hola_dir_path(cdir, sizeof cdir);
    hola_fs_mkdir_p(cdir, 0700);
    const hola_cloud_env_t *chosen = NULL;
    if (env_name) {
        chosen = hola_cloud_env_find(env_name);
        if (!chosen) {
            if (json) return login_error_json("Unknown environment. Use prod or staging.");
            fprintf(stderr, "Unknown environment '%s'. Use prod or staging.\n", env_name);
            return 2;
        }
    }
    cloud_target_t target;
    resolve_target(NULL, chosen ? chosen : hola_cloud_env_default(), &target);
    const char *base = url_arg ? url_arg : target.guc;
    if (gethostname(name, sizeof name - 1) != 0) snprintf(name, sizeof name, "this computer");
    name[sizeof name - 1] = '\0';

    hola_cloud_code_t code;
    if (hola_cloud_request_code(base, name, &code, err, sizeof err) != 0) {
        if (json) return login_error_json(err);
        fprintf(stderr, "Could not start the sign-in: %s\n", err);
        return 1;
    }
    if (json) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "event", "code");
        cJSON_AddStringToObject(o, "user_code", code.user_code);
        cJSON_AddStringToObject(o, "verification_uri", code.verification_uri);
        cJSON_AddStringToObject(o, "verification_uri_complete", code.verification_uri_complete);
        cJSON_AddNumberToObject(o, "expires_in", code.expires_in);
        cJSON_AddNumberToObject(o, "interval", code.interval);
        emit_json_line(o);
    } else {
        printf("\nTo connect this computer to CloudGPU, open this link and approve the code:\n\n");
        printf("    %s\n\n", code.verification_uri_complete[0] ? code.verification_uri_complete : code.verification_uri);
        printf("Code: %s   (or go to %s and type it)\n\n", code.user_code, code.verification_uri);
        printf("Waiting for you to approve it in the browser. Press Ctrl-C to cancel.\n");
        fflush(stdout);
        open_browser(code.verification_uri_complete[0] ? code.verification_uri_complete : code.verification_uri);
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    g_stop = 0;
    hola_cloud_creds_t creds;
    if (hola_cloud_wait_for_token(base, &code, &creds, abort_cb, NULL, err, sizeof err) != 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        if (g_stop) {
            if (json) {
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "event", "cancelled");
                emit_json_line(o);
                return 130;
            }
            fprintf(stderr, "\nNot signed in: %s\n", err);
            return 1;
        }
        if (json) return login_error_json(err);
        fprintf(stderr, "\nNot signed in: %s\n", err);
        return 1;
    }
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    snprintf(creds.env, sizeof creds.env, "%s", target.env->name);
    snprintf(creds.app_url, sizeof creds.app_url, "%s", target.app);
    snprintf(creds.relay, sizeof creds.relay, "%s", target.relay);
    creds.relay_tls = target.relay_tls;
    if (hola_cloud_creds_save(cdir, &creds) != 0) {
        if (json) return login_error_json("Could not save the sign-in");
        fprintf(stderr, "Could not save the sign-in in %s\n", cdir);
        return 1;
    }
    if (write_cloud_profiles(&creds) != 0) fprintf(stderr, "Warning: could not add the CloudGPU models to ~/.hola/profiles.json\n");
    if (json) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "event", "signed_in");
        cJSON_AddStringToObject(o, "email", creds.email);
        cJSON_AddStringToObject(o, "env", target.env->name);
        cJSON *arr = cJSON_AddArrayToObject(o, "profiles");
        for (size_t i = 0; i < sizeof PLANS / sizeof PLANS[0]; i++)
            cJSON_AddItemToArray(arr, cJSON_CreateString(PLANS[i]));
        emit_json_line(o);
    }

    if (json) {
        if (!start_host) return 0;
        fflush(stdout);
        int saved = dup(STDOUT_FILENO);
        int nul = open("/dev/null", O_WRONLY);
        if (saved >= 0 && nul >= 0) dup2(nul, STDOUT_FILENO);
        if (nul >= 0) close(nul);
        int rc = start_host_background(exe);
        fflush(stdout);
        if (saved >= 0) { dup2(saved, STDOUT_FILENO); close(saved); }
        return rc;
    }
    char cwd[PATH_MAX], real[PATH_MAX];
    const char *why = NULL;
    int shared;
    if (getcwd(cwd, sizeof cwd)) shared = share_and_queue_open(cdir, cwd, real, &why);
    else { shared = 2; why = "could not read the current folder"; cwd[0] = '\0'; }
    printf("\nSigned in%s%s (%s). ", creds.email[0] ? " as " : "", creds.email, target.env->name);
    if (shared == 0) printf("Shared and opened: %s. Your browser will open the workspace.\n", real);
    else if (shared == 1) printf("Note: %s. Run \"hola-coder host open\" inside a project folder to share it.\n", why);
    else printf("Note: %s %s. Run \"hola-coder host open\" inside a project folder to share it.\n", cwd, why);
    fflush(stdout);
    if (!start_host) return 0;
    int rc = start_host_background(exe);
    if (rc == 0) printf("This computer is connected. Open %s to chat and build from any browser.\n", target.app);
    return rc;
}

static int do_logout(void) {
    char cdir[PATH_MAX];
    hola_dir_path(cdir, sizeof cdir);
    if (hola_host_service_installed()) {
        char msg[300];
        hola_host_service_uninstall(msg, sizeof msg);
    }
    stop_host();
    hola_cloud_creds_t c;
    if (hola_cloud_creds_load(cdir, &c) == 0) remove_cloud_profiles(&c);
    hola_cloud_creds_clear(cdir);
    printf("Signed out. The CloudGPU models were removed from your profiles.\n");
    return 0;
}

static int host_service_command(const char *exe, int install) {
    char msg[600], cdir[PATH_MAX], hdir[PATH_MAX];
    if (!install) {
        int rc = hola_host_service_uninstall(msg, sizeof msg);
        printf("%s\n", msg);
        return rc == 0 ? 0 : 1;
    }
    hola_dir_path(cdir, sizeof cdir);
    host_dir_path(hdir, sizeof hdir);
    hola_cloud_creds_t c;
    if (hola_cloud_creds_load(cdir, &c) != 0) { printf("Run: hola-coder login first\n"); return 2; }
    stop_host();
    if (hola_host_service_install(exe, getenv("HOLA_PLUGIN_DIR"), msg, sizeof msg) != 0) {
        fprintf(stderr, "hola-coder: %s\n", msg);
        return 1;
    }
    printf("%s\n", msg);
    printf("Check it with: hola-coder host status (the host log is %s/host.log)\n", hdir);
    return 0;
}

static int is_flag(const char *s) { return s && s[0] == '-'; }

int hola_coder_cloud_command(int argc, char **argv) {
    if (argc < 2) return -1;
    const char *cmd = argv[1];
    char exe[PATH_MAX];
    self_exe(exe, sizeof exe, argv[0]);
    if (strcmp(cmd, "login") == 0 || strcmp(cmd, "--login") == 0) {
        int start = 1, json = 0;
        const char *url = NULL, *env_name = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--no-start") == 0) start = 0;
            else if (strcmp(argv[i], "--json") == 0) json = 1;
            else if (strcmp(argv[i], "--url") == 0 && i + 1 < argc) url = argv[++i];
            else if (strcmp(argv[i], "--env") == 0 && i + 1 < argc) env_name = argv[++i];
            else return -1;
        }
        return do_login(exe, start, url, env_name, json);
    }
    if (strcmp(cmd, "logout") == 0 && argc == 2) return do_logout();
    if (strcmp(cmd, "host") == 0 && argc >= 2 && (argc == 2 || !is_flag(argv[2]))) {
        const char *sub = argc > 2 ? argv[2] : "status";
        if (strcmp(sub, "run") == 0) return run_host(exe);
        if (strcmp(sub, "start") == 0) return start_host_background(exe);
        if (strcmp(sub, "stop") == 0) return stop_host();
        if (strcmp(sub, "install") == 0) return host_service_command(exe, 1);
        if (strcmp(sub, "uninstall") == 0) return host_service_command(exe, 0);
        if (strcmp(sub, "status") == 0) return host_status();
        if (strcmp(sub, "allow") == 0) return share_folder(argc > 3 ? argv[3] : NULL, 1);
        if (strcmp(sub, "deny") == 0) return share_folder(argc > 3 ? argv[3] : NULL, 0);
        if (strcmp(sub, "open") == 0) return open_folder(argc > 3 ? argv[3] : ".");
        if (strcmp(sub, "roots") == 0) {
            char cdir[PATH_MAX];
            hola_dir_path(cdir, sizeof cdir);
            print_sharing(cdir);
            return 0;
        }
        return -1;
    }
    return -1;
}

void hola_coder_cloud_first_run(const char *self) {
    char cdir[PATH_MAX], marker[PATH_MAX + 32];
    if (getenv("HOLA_NO_CLOUD") || !isatty(0) || !isatty(1)) return;
    hola_dir_path(cdir, sizeof cdir);
    hola_cloud_creds_t c;
    snprintf(marker, sizeof marker, "%.*s/cloud-skipped", PATH_MAX - 1, cdir);
    if (hola_cloud_creds_load(cdir, &c) == 0 || access(marker, F_OK) == 0) return;

    printf("\nWelcome to Hola.\n");
    printf("Connect this computer to CloudGPU to chat with this agent and build from any browser (%s).\n", hola_cloud_env_default()->app_url);
    printf("Press Enter to sign in, or type n to skip (you can run `hola-coder login` any time): ");
    fflush(stdout);
    char line[16] = "";
    if (!fgets(line, sizeof line, stdin)) return;
    if (line[0] == 'n' || line[0] == 'N') {
        hola_fs_mkdir_p(cdir, 0700);
        int fd = open(marker, O_WRONLY | O_CREAT, 0600);
        if (fd >= 0) close(fd);
        printf("Skipped. Run `hola-coder login` whenever you want to connect.\n\n");
        return;
    }
    char exe[PATH_MAX];
    self_exe(exe, sizeof exe, self);
    if (do_login(exe, 1, NULL, NULL, 0) != 0) printf("You can try again later with `hola-coder login`.\n");
    printf("\n");
}
