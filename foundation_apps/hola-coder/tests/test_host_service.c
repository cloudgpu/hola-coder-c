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

#include "../src/host_service.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int test_macos_plist(void) {
    char out[8192];
    CHECK(hola_host_service_render(out, sizeof out, "/Users/a b/hola-coder", "/Users/a b", "/opt/p&q", 1) == 0);
    CHECK(strstr(out, "<key>KeepAlive</key>\n  <true/>") != NULL);
    CHECK(strstr(out, "<key>RunAtLoad</key>\n  <true/>") != NULL);
    CHECK(strstr(out, "<string>/Users/a b/hola-coder</string>\n    <string>host</string>\n    <string>run</string>") != NULL);
    CHECK(strstr(out, "<string>/Users/a b/.hola/host/host.log</string>") != NULL);
    CHECK(strstr(out, "<string>/opt/p&amp;q</string>") != NULL);
    CHECK(strstr(out, "HOLA_PLUGIN_DIR") != NULL);
    return 0;
}

static int test_macos_plist_without_plugin_dir(void) {
    char out[8192];
    CHECK(hola_host_service_render(out, sizeof out, "/usr/local/bin/hola-coder", "/Users/u", NULL, 1) == 0);
    CHECK(strstr(out, "HOLA_PLUGIN_DIR") == NULL);
    CHECK(strstr(out, "<key>PATH</key>") != NULL);
    return 0;
}

static int test_systemd_unit(void) {
    char out[8192];
    CHECK(hola_host_service_render(out, sizeof out, "/home/u/my bin/hola-coder", "/home/u", "/opt/plugins", 0) == 0);
    CHECK(strstr(out, "ExecStart=\"/home/u/my bin/hola-coder\" host run\n") != NULL);
    CHECK(strstr(out, "Restart=always\n") != NULL);
    CHECK(strstr(out, "RestartSec=10\n") != NULL);
    CHECK(strstr(out, "Environment=\"HOLA_PLUGIN_DIR=/opt/plugins\"\n") != NULL);
    CHECK(strstr(out, "StandardOutput=append:/home/u/.hola/host/host.log\n") != NULL);
    CHECK(strstr(out, "WantedBy=default.target") != NULL);
    return 0;
}

static int test_systemd_specials(void) {
    char out[8192];
    CHECK(hola_host_service_render(out, sizeof out, "/x/$a%b\"c", "/home/u", NULL, 0) == 0);
    CHECK(strstr(out, "ExecStart=\"/x/$$a%%b\\\"c\" host run\n") != NULL);
    return 0;
}

static int test_too_small(void) {
    char out[64];
    CHECK(hola_host_service_render(out, sizeof out, "/usr/bin/hola-coder", "/home/u", NULL, 1) == -1);
    CHECK(hola_host_service_render(out, sizeof out, "/usr/bin/a\nb", "/home/u", NULL, 0) == -1);
    return 0;
}

int main(void) {
    int rc = 0;
    rc |= test_macos_plist();
    rc |= test_macos_plist_without_plugin_dir();
    rc |= test_systemd_unit();
    rc |= test_systemd_specials();
    rc |= test_too_small();
    if (rc == 0) printf("test_host_service: ok\n");
    return rc;
}
