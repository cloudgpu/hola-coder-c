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

#ifndef _WIN32

#include "host_backend.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define MAX_LINE (64u * 1024u * 1024u)

typedef struct {
    hola_host_backend_t base;
    pid_t pid;
    int to_child, from_child;
    pthread_t reader;
    pthread_mutex_t write_mu;
    atomic_int closing;
    hola_host_backend_line_fn on_line;
    hola_host_backend_exit_fn on_exit;
    void *user;
} spawn_backend_t;

static int write_all(int fd, const char *data, size_t len) {
    while (len) {
        ssize_t n = write(fd, data, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

static int spawn_send_line(hola_host_backend_t *b, const char *line, size_t len) {
    spawn_backend_t *s = (spawn_backend_t *)b;
    if (!s || (!line && len) || atomic_load(&s->closing)) return -1;
    pthread_mutex_lock(&s->write_mu);
    int rc = write_all(s->to_child, line, len) == 0 && write_all(s->to_child, "\n", 1) == 0 ? 0 : -1;
    pthread_mutex_unlock(&s->write_mu);
    return rc;
}

static void *reader_main(void *arg) {
    spawn_backend_t *s = arg;
    char *line = NULL;
    size_t len = 0, cap = 0;
    char chunk[16384];
    for (;;) {
        ssize_t n = read(s->from_child, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (ssize_t i = 0; i < n; i++) {
            if (chunk[i] != '\n') {
                if (len + 2 > cap) {
                    size_t nc = cap ? cap * 2 : 4096;
                    if (nc > MAX_LINE) { len = 0; continue; }
                    char *p = realloc(line, nc);
                    if (!p) { len = 0; continue; }
                    line = p;
                    cap = nc;
                }
                line[len++] = chunk[i];
                continue;
            }
            if (len && line[len - 1] == '\r') len--;
            if (len && !atomic_load(&s->closing) && s->on_line) {
                line[len] = '\0';
                s->on_line(s->user, line, len);
            }
            len = 0;
        }
    }
    free(line);
    if (!atomic_load(&s->closing) && s->on_exit) s->on_exit(s->user);
    return NULL;
}

static void spawn_destroy(hola_host_backend_t *b) {
    spawn_backend_t *s = (spawn_backend_t *)b;
    if (!s) return;
    atomic_store(&s->closing, 1);
    close(s->to_child);
    int status = 0;
    int waited = 0;
    for (int i = 0; i < 50 && !waited; i++) {
        if (waitpid(s->pid, &status, WNOHANG) == s->pid) waited = 1;
        else { struct timespec ts = {0, 50 * 1000000L}; nanosleep(&ts, NULL); }
    }
    if (!waited) {
        kill(s->pid, SIGTERM);
        for (int i = 0; i < 40 && !waited; i++) {
            if (waitpid(s->pid, &status, WNOHANG) == s->pid) waited = 1;
            else { struct timespec ts = {0, 50 * 1000000L}; nanosleep(&ts, NULL); }
        }
    }
    if (!waited) {
        kill(s->pid, SIGKILL);
        waitpid(s->pid, &status, 0);
    }
    pthread_join(s->reader, NULL);
    close(s->from_child);
    pthread_mutex_destroy(&s->write_mu);
    free(s);
}

hola_host_backend_t *hola_host_backend_spawn(const char *const argv[], const char *cwd, const char *const env[],
                                             hola_host_backend_line_fn on_line, hola_host_backend_exit_fn on_exit,
                                             void *user) {
    return hola_host_backend_spawn_env(argv, cwd, env, 0, on_line, on_exit, user);
}

hola_host_backend_t *hola_host_backend_spawn_env(const char *const argv[], const char *cwd, const char *const env[],
                                                 int replace_env, hola_host_backend_line_fn on_line,
                                                 hola_host_backend_exit_fn on_exit, void *user) {
    if (!argv || !argv[0]) return NULL;
    int in_pipe[2], out_pipe[2];
    if (pipe(in_pipe) != 0) return NULL;
    if (pipe(out_pipe) != 0) { close(in_pipe[0]); close(in_pipe[1]); return NULL; }
    spawn_backend_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->base.send_line = spawn_send_line;
    s->base.destroy = spawn_destroy;
    s->on_line = on_line;
    s->on_exit = on_exit;
    s->user = user;
    pthread_mutex_init(&s->write_mu, NULL);

    pid_t pid = fork();
    if (pid < 0) {
        pthread_mutex_destroy(&s->write_mu);
        free(s);
        close(in_pipe[0]); close(in_pipe[1]); close(out_pipe[0]); close(out_pipe[1]);
        return NULL;
    }
    if (pid == 0) {
        dup2(in_pipe[0], 0);
        dup2(out_pipe[1], 1);
        close(in_pipe[0]); close(in_pipe[1]); close(out_pipe[0]); close(out_pipe[1]);
        if (cwd && chdir(cwd) != 0) _exit(126);
        if (replace_env && env) environ = (char **)env;
        else if (env) for (size_t i = 0; env[i]; i++) putenv((char *)env[i]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    s->pid = pid;
    s->to_child = in_pipe[1];
    s->from_child = out_pipe[0];
    if (pthread_create(&s->reader, NULL, reader_main, s) != 0) {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        close(s->to_child);
        close(s->from_child);
        pthread_mutex_destroy(&s->write_mu);
        free(s);
        return NULL;
    }
    return &s->base;
}

#endif
