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

#include "host_service.h"

#include "hola/hola_dir.h"
#include "hola/fs.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define HOST_LABEL "io.cloudgpu.hola-host"
#define HOST_UNIT "hola-host.service"

typedef struct {
    char *p;
    size_t cap, len;
    int full;
} sbuf_t;

static void sb_raw(sbuf_t *b, const char *s, size_t n) {
    if (b->full) return;
    if (n >= b->cap - b->len) { b->full = 1; return; }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void sb_put(sbuf_t *b, const char *s) { sb_raw(b, s, strlen(s)); }

static void sb_xml(sbuf_t *b, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '&': sb_put(b, "&amp;"); break;
        case '<': sb_put(b, "&lt;"); break;
        case '>': sb_put(b, "&gt;"); break;
        case '"': sb_put(b, "&quot;"); break;
        case '\'': sb_put(b, "&apos;"); break;
        default: sb_raw(b, s, 1);
        }
    }
}

static void sb_systemd_quoted(sbuf_t *b, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '\\': sb_put(b, "\\\\"); break;
        case '"': sb_put(b, "\\\""); break;
        case '$': sb_put(b, "$$"); break;
        case '%': sb_put(b, "%%"); break;
        default: sb_raw(b, s, 1);
        }
    }
}

static void sb_unit_plain(sbuf_t *b, const char *s) {
    for (; *s; s++) {
        if (*s == '%') sb_put(b, "%%");
        else sb_raw(b, s, 1);
    }
}

static int bad_text(const char *s) { return strchr(s, '\n') || strchr(s, '\r'); }

int hola_host_service_render(char *out, size_t cap, const char *exe, const char *home_dir, const char *plugin_dir, int macos) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!exe || !*exe || !home_dir || !*home_dir) return -1;
    if (bad_text(exe) || bad_text(home_dir) || (plugin_dir && bad_text(plugin_dir))) return -1;
    if (plugin_dir && !*plugin_dir) plugin_dir = NULL;
    char log[PATH_MAX];
    if (snprintf(log, sizeof log, "%s/.hola/host/host.log", home_dir) >= (int)sizeof log) return -1;

    sbuf_t b = {out, cap, 0, 0};
    if (macos) {
        sb_put(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                   "<plist version=\"1.0\">\n<dict>\n"
                   "  <key>Label</key>\n  <string>" HOST_LABEL "</string>\n"
                   "  <key>ProgramArguments</key>\n  <array>\n    <string>");
        sb_xml(&b, exe);
        sb_put(&b, "</string>\n    <string>host</string>\n    <string>run</string>\n  </array>\n"
                   "  <key>RunAtLoad</key>\n  <true/>\n"
                   "  <key>KeepAlive</key>\n  <true/>\n"
                   "  <key>ThrottleInterval</key>\n  <integer>10</integer>\n"
                   "  <key>StandardOutPath</key>\n  <string>");
        sb_xml(&b, log);
        sb_put(&b, "</string>\n  <key>StandardErrorPath</key>\n  <string>");
        sb_xml(&b, log);
        sb_put(&b, "</string>\n  <key>EnvironmentVariables</key>\n  <dict>\n");
        if (plugin_dir) {
            sb_put(&b, "    <key>HOLA_PLUGIN_DIR</key>\n    <string>");
            sb_xml(&b, plugin_dir);
            sb_put(&b, "</string>\n");
        }
        sb_put(&b, "    <key>PATH</key>\n    <string>/usr/local/bin:/opt/homebrew/bin:/usr/bin:/bin</string>\n"
                   "  </dict>\n</dict>\n</plist>\n");
    } else {
        sb_put(&b, "[Unit]\nDescription=Hola CloudGPU host\nAfter=network-online.target\nWants=network-online.target\n\n"
                   "[Service]\nExecStart=\"");
        sb_systemd_quoted(&b, exe);
        sb_put(&b, "\" host run\nRestart=always\nRestartSec=10\n");
        if (plugin_dir) {
            sb_put(&b, "Environment=\"HOLA_PLUGIN_DIR=");
            sb_systemd_quoted(&b, plugin_dir);
            sb_put(&b, "\"\n");
        }
        sb_put(&b, "StandardOutput=append:");
        sb_unit_plain(&b, log);
        sb_put(&b, "\nStandardError=append:");
        sb_unit_plain(&b, log);
        sb_put(&b, "\n\n[Install]\nWantedBy=default.target\n");
    }
    return b.full ? -1 : 0;
}

#if defined(__APPLE__) || defined(__linux__)

static int join(char *out, size_t cap, const char *a, const char *b) {
    int n = snprintf(out, cap, "%s%s", a, b);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static int write_file(const char *path, const char *text) {
    char tmp[PATH_MAX];
    if (join(tmp, sizeof tmp, path, ".tmp") != 0) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int ok = fputs(text, f) >= 0;
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    chmod(path, 0644);
    return 0;
}

static void first_line(char *s) {
    char *nl = strchr(s, '\n');
    if (nl) *nl = '\0';
}

static int run_cmd(char *const argv[], char *err, size_t errcap) {
    err[0] = '\0';
    int fds[2];
    if (pipe(fds) != 0) { snprintf(err, errcap, "%s", strerror(errno)); return -1; }
    pid_t pid = fork();
    if (pid < 0) {
        snprintf(err, errcap, "%s", strerror(errno));
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); close(nul); }
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    size_t n = 0;
    char buf[256];
    for (;;) {
        ssize_t r = read(fds[0], buf, sizeof buf);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        for (ssize_t i = 0; i < r && n < errcap - 1; i++) err[n++] = buf[i];
    }
    err[n] = '\0';
    close(fds[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    first_line(err);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 0;
    if (!err[0]) {
        if (WIFEXITED(st) && WEXITSTATUS(st) == 127) snprintf(err, errcap, "%s not found", argv[0]);
        else snprintf(err, errcap, "failed");
    }
    return -1;
}

#if defined(__linux__)
static void user_name(char *buf, size_t cap) {
    struct passwd *pw = getpwuid(getuid());
    const char *u = pw && pw->pw_name ? pw->pw_name : getenv("USER");
    snprintf(buf, cap, "%s", u ? u : "");
}
#endif

#endif

int hola_host_service_install(const char *exe, const char *plugin_dir, char *msg, size_t msgcap) {
    if (!exe || !*exe) { snprintf(msg, msgcap, "no executable path"); return -1; }
    if (plugin_dir && !*plugin_dir) plugin_dir = NULL;
    const char *home = hola_home_dir();
    if (!home || !*home) { snprintf(msg, msgcap, "no home directory"); return -1; }

#if defined(__APPLE__)
    char hdir[PATH_MAX], log[PATH_MAX], agents[PATH_MAX], plist[PATH_MAX], domain[64], target[128], err[256], err2[256];
    char text[16384];
    if (join(hdir, sizeof hdir, home, "/.hola/host") != 0 || join(log, sizeof log, hdir, "/host.log") != 0 ||
        join(agents, sizeof agents, home, "/Library/LaunchAgents") != 0 ||
        join(plist, sizeof plist, agents, "/" HOST_LABEL ".plist") != 0) {
        snprintf(msg, msgcap, "home directory path is too long");
        return -1;
    }
    hola_fs_mkdir_p(hdir, 0700);
    hola_fs_mkdir_p(agents, 0700);
    if (hola_host_service_render(text, sizeof text, exe, home, plugin_dir, 1) != 0) { snprintf(msg, msgcap, "cannot render the plist"); return -1; }
    if (write_file(plist, text) != 0) { snprintf(msg, msgcap, "cannot write %s", plist); return -1; }

    snprintf(domain, sizeof domain, "gui/%ld", (long)getuid());
    snprintf(target, sizeof target, "%s/%s", domain, HOST_LABEL);
    char *bo[] = {"launchctl", "bootout", target, NULL};
    run_cmd(bo, err, sizeof err);
    char *bs[] = {"launchctl", "bootstrap", domain, plist, NULL};
    if (run_cmd(bs, err, sizeof err) != 0) {
        char *ld[] = {"launchctl", "load", "-w", plist, NULL};
        if (run_cmd(ld, err2, sizeof err2) != 0) {
            snprintf(msg, msgcap, "launchctl could not load %s: %s", plist, err[0] ? err : err2);
            return -1;
        }
    }
    snprintf(msg, msgcap, "Installed %s. The host starts now and at each login, and restarts if it exits. Log: %s", plist, log);
    return 0;
#elif defined(__linux__)
    char hdir[PATH_MAX], log[PATH_MAX], dir[PATH_MAX], unit[PATH_MAX], user[64], err[256], note[512] = "";
    char text[16384];
    if (join(hdir, sizeof hdir, home, "/.hola/host") != 0 || join(log, sizeof log, hdir, "/host.log") != 0 ||
        join(dir, sizeof dir, home, "/.config/systemd/user") != 0 ||
        join(unit, sizeof unit, dir, "/" HOST_UNIT) != 0) {
        snprintf(msg, msgcap, "home directory path is too long");
        return -1;
    }
    hola_fs_mkdir_p(hdir, 0700);
    hola_fs_mkdir_p(dir, 0700);
    if (hola_host_service_render(text, sizeof text, exe, home, plugin_dir, 0) != 0) { snprintf(msg, msgcap, "cannot render the unit"); return -1; }
    if (write_file(unit, text) != 0) { snprintf(msg, msgcap, "cannot write %s", unit); return -1; }

    char *dr[] = {"systemctl", "--user", "daemon-reload", NULL};
    if (run_cmd(dr, err, sizeof err) != 0) { snprintf(msg, msgcap, "systemctl --user daemon-reload failed: %s", err); return -1; }
    char *en[] = {"systemctl", "--user", "enable", "--now", HOST_UNIT, NULL};
    if (run_cmd(en, err, sizeof err) != 0) { snprintf(msg, msgcap, "systemctl --user enable failed: %s", err); return -1; }
    char *rs[] = {"systemctl", "--user", "restart", HOST_UNIT, NULL};
    if (run_cmd(rs, err, sizeof err) != 0) { snprintf(msg, msgcap, "systemctl --user restart failed: %s", err); return -1; }

    user_name(user, sizeof user);
    if (user[0]) {
        char *lg[] = {"loginctl", "enable-linger", user, NULL};
        if (run_cmd(lg, err, sizeof err) != 0)
            snprintf(note, sizeof note, " Lingering was refused (%s), so the host stops at logout; run: sudo loginctl enable-linger %s", err, user);
    }
    snprintf(msg, msgcap, "Installed %s. The host starts at login and restarts if it exits. Log: %s.%s", unit, log, note);
    return 0;
#else
    (void)plugin_dir;
    (void)home;
    snprintf(msg, msgcap, "not supported on this platform");
    return -1;
#endif
}

int hola_host_service_uninstall(char *msg, size_t msgcap) {
    const char *home = hola_home_dir();
    if (!home || !*home) { snprintf(msg, msgcap, "no home directory"); return -1; }

#if defined(__APPLE__)
    char plist[PATH_MAX], domain[64], target[128], err[256];
    if (join(plist, sizeof plist, home, "/Library/LaunchAgents/" HOST_LABEL ".plist") != 0) {
        snprintf(msg, msgcap, "home directory path is too long");
        return -1;
    }
    int existed = access(plist, F_OK) == 0;
    snprintf(domain, sizeof domain, "gui/%ld", (long)getuid());
    snprintf(target, sizeof target, "%s/%s", domain, HOST_LABEL);
    char *bo[] = {"launchctl", "bootout", target, NULL};
    if (run_cmd(bo, err, sizeof err) != 0 && existed) {
        char *ul[] = {"launchctl", "unload", plist, NULL};
        run_cmd(ul, err, sizeof err);
    }
    if (!existed) { snprintf(msg, msgcap, "The host service is not installed."); return 0; }
    if (unlink(plist) != 0) { snprintf(msg, msgcap, "cannot remove %s: %s", plist, strerror(errno)); return -1; }
    snprintf(msg, msgcap, "Removed the host service (%s). The host no longer starts at login.", plist);
    return 0;
#elif defined(__linux__)
    char unit[PATH_MAX], dir[PATH_MAX], err[256];
    if (join(dir, sizeof dir, home, "/.config/systemd/user") != 0 || join(unit, sizeof unit, dir, "/" HOST_UNIT) != 0) {
        snprintf(msg, msgcap, "home directory path is too long");
        return -1;
    }
    int existed = access(unit, F_OK) == 0;
    char *dis[] = {"systemctl", "--user", "disable", "--now", HOST_UNIT, NULL};
    int rc = run_cmd(dis, err, sizeof err);
    if (!existed) { snprintf(msg, msgcap, "The host service is not installed."); return 0; }
    if (unlink(unit) != 0) { snprintf(msg, msgcap, "cannot remove %s: %s", unit, strerror(errno)); return -1; }
    char *dr[] = {"systemctl", "--user", "daemon-reload", NULL};
    run_cmd(dr, err, sizeof err);
    if (rc != 0) { snprintf(msg, msgcap, "Removed %s, but disabling it failed: %s", unit, err); return -1; }
    snprintf(msg, msgcap, "Removed the host service (%s). The host no longer starts at login.", unit);
    return 0;
#else
    (void)home;
    snprintf(msg, msgcap, "not supported on this platform");
    return -1;
#endif
}

int hola_host_service_installed(void) {
    const char *home = hola_home_dir();
    char path[PATH_MAX];
    if (!home || !*home) return 0;
#if defined(__APPLE__)
    if (join(path, sizeof path, home, "/Library/LaunchAgents/" HOST_LABEL ".plist") != 0) return 0;
#elif defined(__linux__)
    if (join(path, sizeof path, home, "/.config/systemd/user/" HOST_UNIT) != 0) return 0;
#else
    return 0;
#endif
    return access(path, F_OK) == 0;
}

int hola_host_service_control(int start, char *msg, size_t msgcap) {
    const char *home = hola_home_dir();
    if (!home || !*home) { snprintf(msg, msgcap, "no home directory"); return -1; }
    if (!hola_host_service_installed()) { snprintf(msg, msgcap, "The host service is not installed."); return -1; }
#if defined(__APPLE__)
    char plist[PATH_MAX], domain[64], target[128], err[256], err2[256];
    if (join(plist, sizeof plist, home, "/Library/LaunchAgents/" HOST_LABEL ".plist") != 0) { snprintf(msg, msgcap, "path too long"); return -1; }
    snprintf(domain, sizeof domain, "gui/%ld", (long)getuid());
    snprintf(target, sizeof target, "%s/%s", domain, HOST_LABEL);
    if (start) {
        char *bs[] = {"launchctl", "bootstrap", domain, plist, NULL};
        if (run_cmd(bs, err, sizeof err) != 0) {
            char *ld[] = {"launchctl", "load", "-w", plist, NULL};
            if (run_cmd(ld, err2, sizeof err2) != 0) {
                char *pr[] = {"launchctl", "print", target, NULL};
                if (run_cmd(pr, err2, sizeof err2) != 0) { snprintf(msg, msgcap, "launchctl could not start the host: %s", err); return -1; }
            }
        }
        snprintf(msg, msgcap, "The host service started.");
    } else {
        char *bo[] = {"launchctl", "bootout", target, NULL};
        if (run_cmd(bo, err, sizeof err) != 0) {
            char *ul[] = {"launchctl", "unload", plist, NULL};
            run_cmd(ul, err2, sizeof err2);
        }
        snprintf(msg, msgcap, "The host service stopped (it starts again at the next login, or with: hola-coder host start).");
    }
    return 0;
#elif defined(__linux__)
    char err[256];
    char *sc[] = {"systemctl", "--user", start ? "start" : "stop", HOST_UNIT, NULL};
    if (run_cmd(sc, err, sizeof err) != 0) { snprintf(msg, msgcap, "systemctl --user %s failed: %s", start ? "start" : "stop", err); return -1; }
    snprintf(msg, msgcap, start ? "The host service started." : "The host service stopped (it starts again at the next login, or with: hola-coder host start).");
    return 0;
#else
    (void)start;
    snprintf(msg, msgcap, "not supported on this platform");
    return -1;
#endif
}
