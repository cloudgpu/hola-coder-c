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

#include "host_terminal.h"
#include "host_session_internal.h"

#include <errno.h>
#include <pthread.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_TERMINALS HOLA_TERM_MAX_TERMINALS
#define RING_SIZE HOLA_TERM_REPLAY_BYTES
#define KILL_GRACE_MS 500

typedef struct term {
    char id[37];
    int fd;
    pid_t pid;
    _Atomic int alive;
    pthread_t reader;
    pthread_mutex_t ring_mu;
    unsigned char *ring;
    size_t head, filled;
    unsigned long long total;
    struct hola_term_mgr *mgr;
} term_t;

struct hola_term_mgr {
    pthread_mutex_t mu;
    term_t *terms[MAX_TERMINALS];
    hola_term_output_fn out_fn;
    hola_term_exit_fn exit_fn;
    void *ctx;
};

static void ring_append(term_t *t, const unsigned char *d, size_t n) {
    if (n >= RING_SIZE) { d += n - RING_SIZE; n = RING_SIZE; }
    size_t first = RING_SIZE - t->head;
    if (n <= first) memcpy(t->ring + t->head, d, n);
    else { memcpy(t->ring + t->head, d, first); memcpy(t->ring, d + first, n - first); }
    t->head = (t->head + n) % RING_SIZE;
    t->filled = t->filled + n > RING_SIZE ? RING_SIZE : t->filled + n;
    t->total += n;
}

static void *reader_main(void *arg) {
    term_t *t = arg;
    unsigned char buf[4096];
    for (;;) {
        ssize_t n = read(t->fd, buf, sizeof buf);
        if (n > 0) {
            unsigned long long end;
            pthread_mutex_lock(&t->ring_mu);
            ring_append(t, buf, (size_t)n);
            end = t->total;
            pthread_mutex_unlock(&t->ring_mu);
            if (t->mgr->out_fn) t->mgr->out_fn(t->mgr->ctx, t->id, buf, (size_t)n, end);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    int status = 0, code = 0;
    while (waitpid(t->pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);
    atomic_store(&t->alive, 0);
    if (t->mgr->exit_fn) t->mgr->exit_fn(t->mgr->ctx, t->id, code);
    return NULL;
}

static void term_free(term_t *t) {
    close(t->fd);
    pthread_mutex_destroy(&t->ring_mu);
    free(t->ring);
    free(t);
}

static int live_count_locked(hola_term_mgr_t *m) {
    int n = 0;
    for (int i = 0; i < MAX_TERMINALS; i++) if (m->terms[i] && atomic_load(&m->terms[i]->alive)) n++;
    return n;
}

hola_term_mgr_t *hola_term_mgr_new(hola_term_output_fn out, hola_term_exit_fn on_exit, void *ctx) {
    hola_term_mgr_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    pthread_mutex_init(&m->mu, NULL);
    m->out_fn = out;
    m->exit_fn = on_exit;
    m->ctx = ctx;
    return m;
}

static void stop_term(term_t *t) {
    if (!atomic_load(&t->alive)) return;
    kill(-t->pid, SIGHUP);
    kill(t->pid, SIGHUP);
    for (int i = 0; i < KILL_GRACE_MS / 10 && atomic_load(&t->alive); i++) usleep(10000);
    if (atomic_load(&t->alive)) { kill(-t->pid, SIGKILL); kill(t->pid, SIGKILL); }
}

void hola_term_mgr_free(hola_term_mgr_t *m) {
    if (!m) return;
    pthread_mutex_lock(&m->mu);
    term_t *all[MAX_TERMINALS];
    for (int i = 0; i < MAX_TERMINALS; i++) { all[i] = m->terms[i]; m->terms[i] = NULL; }
    pthread_mutex_unlock(&m->mu);
    for (int i = 0; i < MAX_TERMINALS; i++) if (all[i]) kill(-all[i]->pid, SIGHUP), kill(all[i]->pid, SIGHUP);
    for (int i = 0; i < MAX_TERMINALS; i++) {
        if (!all[i]) continue;
        stop_term(all[i]);
        pthread_join(all[i]->reader, NULL);
        term_free(all[i]);
    }
    pthread_mutex_destroy(&m->mu);
    free(m);
}

int hola_term_create(hola_term_mgr_t *m, const char *cwd, const char *const *argv, int cols, int rows,
                     char id_out[37], char *err, size_t errcap) {
    if (!m || !cwd || !id_out) { if (err && errcap) snprintf(err, errcap, "bad arguments"); return -1; }
    if (cols <= 0) cols = 80;
    if (rows <= 0) rows = 24;
    term_t *t = calloc(1, sizeof *t);
    unsigned char *ring = malloc(RING_SIZE);
    if (!t || !ring) { free(t); free(ring); if (err && errcap) snprintf(err, errcap, "out of memory"); return -1; }
    t->ring = ring;
    t->mgr = m;
    pthread_mutex_init(&t->ring_mu, NULL);

    term_t *dead[MAX_TERMINALS];
    int nd = 0;
    pthread_mutex_lock(&m->mu);
    for (int i = 0; i < MAX_TERMINALS; i++) {
        if (m->terms[i] && !atomic_load(&m->terms[i]->alive)) { dead[nd++] = m->terms[i]; m->terms[i] = NULL; }
    }
    pthread_mutex_unlock(&m->mu);
    for (int i = 0; i < nd; i++) { pthread_join(dead[i]->reader, NULL); term_free(dead[i]); }

    pthread_mutex_lock(&m->mu);
    int slot = -1;
    for (int i = 0; i < MAX_TERMINALS && slot < 0; i++) if (!m->terms[i]) slot = i;
    if (slot < 0) {
        pthread_mutex_unlock(&m->mu);
        pthread_mutex_destroy(&t->ring_mu); free(ring); free(t);
        if (err && errcap) snprintf(err, errcap, "too many terminals");
        return -1;
    }
    struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
    pid_t pid = forkpty(&t->fd, NULL, NULL, &ws);
    if (pid < 0) {
        pthread_mutex_unlock(&m->mu);
        pthread_mutex_destroy(&t->ring_mu); free(ring); free(t);
        if (err && errcap) snprintf(err, errcap, "forkpty: %s", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        for (int fd = 3; fd < 1024; fd++) close(fd);
        setenv("TERM", "xterm-256color", 1);
        if (chdir(cwd) != 0) _exit(126);
        if (argv && argv[0]) execvp(argv[0], (char *const *)argv);
        else {
            const char *sh = getenv("SHELL");
            char *a[] = {(char *)(sh && *sh ? sh : "/bin/sh"), NULL};
            execvp(a[0], a);
            char *b[] = {(char *)"/bin/sh", NULL};
            execvp(b[0], b);
        }
        _exit(127);
    }
    t->pid = pid;
    hola_host_uuid(t->id);
    atomic_store(&t->alive, 1);
    if (pthread_create(&t->reader, NULL, reader_main, t) != 0) {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        pthread_mutex_unlock(&m->mu);
        close(t->fd); pthread_mutex_destroy(&t->ring_mu); free(ring); free(t);
        if (err && errcap) snprintf(err, errcap, "could not start the terminal reader");
        return -1;
    }
    m->terms[slot] = t;
    memcpy(id_out, t->id, 37);
    pthread_mutex_unlock(&m->mu);
    return 0;
}

static term_t *find_locked(hola_term_mgr_t *m, const char *id) {
    for (int i = 0; i < MAX_TERMINALS; i++) if (m->terms[i] && strcmp(m->terms[i]->id, id) == 0) return m->terms[i];
    return NULL;
}

int hola_term_write(hola_term_mgr_t *m, const char *id, const void *data, size_t len) {
    if (!m || !id || !data) return -1;

    pthread_mutex_lock(&m->mu);
    term_t *t = find_locked(m, id);
    int fd = t && atomic_load(&t->alive) ? dup(t->fd) : -1;
    pthread_mutex_unlock(&m->mu);
    if (fd < 0) return -1;
    int rc = 0;
    const unsigned char *p = data;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { rc = -1; break; }
        p += n; len -= (size_t)n;
    }
    close(fd);
    return rc;
}

int hola_term_resize(hola_term_mgr_t *m, const char *id, int cols, int rows) {
    if (!m || !id || cols <= 0 || rows <= 0) return -1;
    pthread_mutex_lock(&m->mu);
    term_t *t = find_locked(m, id);
    struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
    int rc = t && atomic_load(&t->alive) && ioctl(t->fd, TIOCSWINSZ, &ws) == 0 ? 0 : -1;
    pthread_mutex_unlock(&m->mu);
    return rc;
}

int hola_term_kill(hola_term_mgr_t *m, const char *id) {
    if (!m || !id) return -1;
    pthread_mutex_lock(&m->mu);
    term_t *t = find_locked(m, id);
    if (t) {
        for (int i = 0; i < MAX_TERMINALS; i++) if (m->terms[i] == t) m->terms[i] = NULL;
    }
    pthread_mutex_unlock(&m->mu);
    if (!t) return -1;
    stop_term(t);
    pthread_join(t->reader, NULL);
    term_free(t);
    return 0;
}

long hola_term_replay_at(hola_term_mgr_t *m, const char *id, unsigned char *dst, size_t cap, unsigned long long *end) {
    if (!m || !id || (!dst && cap)) return -1;
    pthread_mutex_lock(&m->mu);
    term_t *t = find_locked(m, id);
    long n = -1;
    if (t) {
        pthread_mutex_lock(&t->ring_mu);
        size_t take = t->filled < cap ? t->filled : cap;
        size_t start = (t->head + RING_SIZE - take) % RING_SIZE;
        for (size_t i = 0; i < take; i++) dst[i] = t->ring[(start + i) % RING_SIZE];
        if (end) *end = t->total;
        n = (long)take;
        pthread_mutex_unlock(&t->ring_mu);
    }
    pthread_mutex_unlock(&m->mu);
    return n;
}

long hola_term_replay(hola_term_mgr_t *m, const char *id, unsigned char *dst, size_t cap) {
    return hola_term_replay_at(m, id, dst, cap, NULL);
}

int hola_term_count(hola_term_mgr_t *m) {
    if (!m) return 0;
    pthread_mutex_lock(&m->mu);
    int n = live_count_locked(m);
    pthread_mutex_unlock(&m->mu);
    return n;
}
