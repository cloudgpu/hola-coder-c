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

#include "hola/host.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void usage(const char *argv0)
{
    fprintf(stderr, "usage: %s [--home DIR] [--relay HOST:PORT] [--no-tls] [--app URL] [--agent PATH]\n", argv0);
}

int main(int argc, char **argv)
{
    char home_buf[4096];
    const char *home = NULL;
    const char *relay = NULL;
    const char *app = NULL;
    int tls = -1;
    const char *agent_argv[3] = {NULL, "-d", NULL};
    hola_host_config_t cfg;
    hola_host_t *h;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--home") == 0 && i + 1 < argc) {
            home = argv[++i];
        } else if (strcmp(argv[i], "--relay") == 0 && i + 1 < argc) {
            relay = argv[++i];
        } else if (strcmp(argv[i], "--no-tls") == 0) {
            tls = 0;
        } else if (strcmp(argv[i], "--app") == 0 && i + 1 < argc) {
            app = argv[++i];
        } else if (strcmp(argv[i], "--agent") == 0 && i + 1 < argc) {
            agent_argv[0] = argv[++i];
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!home) {
        const char *env = getenv("HOME");

        if (!env || !*env) {
            fprintf(stderr, "hola-host-dev: no --home and $HOME unset\n");
            return 1;
        }
        snprintf(home_buf, sizeof home_buf, "%s/.hola/host", env);
        home = home_buf;
    }
    memset(&cfg, 0, sizeof cfg);
    cfg.home_dir = home;
    cfg.relay_endpoint = relay;
    cfg.relay_use_tls = tls;
    cfg.app_base_url = app;
    if (agent_argv[0])
        cfg.agent_argv = agent_argv;
    h = hola_host_create(&cfg);
    if (!h) {
        fprintf(stderr, "hola-host-dev: failed to load identity in %s\n", home);
        return 1;
    }
    printf("PAIR %s\n", hola_host_pairing_url(h));
    fflush(stdout);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    if (hola_host_start(h) != 0) {
        fprintf(stderr, "hola-host-dev: relay start failed\n");
        hola_host_destroy(h);
        return 1;
    }
    printf("READY\n");
    fflush(stdout);
    while (!g_stop)
        pause();
    hola_host_destroy(h);
    return 0;
}
