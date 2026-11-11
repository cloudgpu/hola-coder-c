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

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_failures;

#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); g_failures++; } \
} while (0)

static int g_accepts;
static int g_requests;
static pthread_mutex_t g_count_lock = PTHREAD_MUTEX_INITIALIZER;

static int read_request(int c) {
    char buf[65536];
    size_t len = 0;
    char *end = NULL;
    while (!end) {
        if (len >= sizeof(buf) - 1) return -1;
        ssize_t n = read(c, buf + len, sizeof(buf) - 1 - len);
        if (n <= 0) return -1;
        len += (size_t)n;
        buf[len] = '\0';
        end = strstr(buf, "\r\n\r\n");
    }
    size_t have = len - (size_t)(end + 4 - buf);
    const char *cl = strcasestr(buf, "Content-Length:");
    size_t want = cl ? (size_t)strtoul(cl + 15, NULL, 10) : 0;
    while (have < want) {
        ssize_t n = read(c, buf, sizeof(buf));
        if (n <= 0) return -1;
        have += (size_t)n;
    }
    return 0;
}

static void *serve_connection(void *arg) {
    int c = (int)(intptr_t)arg;
    const char *body =
        "{\"answers\":{\"reasoning\":{\"type\":\"choice\",\"choice\":\"direct\","
        "\"confidence\":0.97,\"probabilities\":{\"think\":0.03,\"direct\":0.97}}}}";
    char resp[1024];
    int n = snprintf(resp, sizeof(resp),
                     "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                     "Content-Length: %zu\r\nConnection: keep-alive\r\n\r\n%s",
                     strlen(body), body);
    while (read_request(c) == 0) {
        pthread_mutex_lock(&g_count_lock);
        g_requests++;
        pthread_mutex_unlock(&g_count_lock);
        if (write(c, resp, (size_t)n) != n) break;
    }
    close(c);
    return NULL;
}

static void *mock_server(void *arg) {
    int srv = (int)(intptr_t)arg;
    for (;;) {
        int c = accept(srv, NULL, NULL);
        if (c < 0) break;
        pthread_mutex_lock(&g_count_lock);
        g_accepts++;
        pthread_mutex_unlock(&g_count_lock);
        pthread_t th;
        if (pthread_create(&th, NULL, serve_connection, (void *)(intptr_t)c) == 0)
            pthread_detach(th);
        else
            close(c);
    }
    return NULL;
}

static int start_mock(void) {
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) != 0) return -1;
    socklen_t sl = sizeof(sa);
    getsockname(srv, (struct sockaddr *)&sa, &sl);
    if (listen(srv, 8) != 0) return -1;
    pthread_t th;
    pthread_create(&th, NULL, mock_server, (void *)(intptr_t)srv);
    pthread_detach(th);
    return ntohs(sa.sin_port);
}

static int write_profile(const char *root, int port, int by_key) {
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola", root);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", root);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f,
            "{%s\"profiles\":{\"rd-mock\":{\"model\":\"decision-mock\","
            "\"base_url\":\"http://127.0.0.1:%d/v1\",\"api_key\":\"mock\"}}}\n",
            by_key ? "\"decision\":\"rd-mock\"," : "", port);
    fclose(f);
    return 0;
}

static int fake_laya(const char *request_json, char **result_json, void *userdata) {
    (void)request_json; (void)userdata;
    *result_json = strdup("{\"answers\":{\"reasoning\":{\"type\":\"choice\",\"choice\":\"laya\"}}}");
    return 0;
}

static const char *fake_laya_status(void) { return "ready"; }

static const char *ask_reasoning(void) {
    static char choice[64];
    cJSON *state = cJSON_CreateObject();
    cJSON_AddStringToObject(state, "task", "Fix a failing unit test.");
    static const char *const criteria[] = {
        "think", "debugging a failure", "direct", "a short answer", NULL, NULL
    };
    cJSON *ans = hola_decision_question(state, "reasoning", "choice",
                                        "Does the next step need deep reasoning?", criteria);
    cJSON_Delete(state);
    const cJSON *c = ans ? cJSON_GetObjectItemCaseSensitive(ans, "choice") : NULL;
    snprintf(choice, sizeof(choice), "%s", cJSON_IsString(c) ? c->valuestring : "");
    cJSON_Delete(ans);
    return choice;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <plugin.so> remote|bykey|missing|laya\n", argv[0]);
        return 2;
    }
    const char *so = argv[1];
    const char *mode = argv[2];

    char root[] = "/tmp/hola-remote-decider-XXXXXX";
    if (!mkdtemp(root)) return 2;
    int port = start_mock();
    int by_key = strcmp(mode, "bykey") == 0;
    if (port <= 0 || write_profile(root, port, by_key) != 0) return 2;
    setenv("HOME", root, 1);
    setenv("HOLA_PROJECT_ROOT", root, 1);
    if (by_key) unsetenv("HOLA_DECISION_PROFILE");
    else setenv("HOLA_DECISION_PROFILE", strcmp(mode, "missing") == 0 ? "nope" : "rd-mock", 1);
    if (strcmp(mode, "laya") == 0) setenv("HOLA_DECIDER", "laya", 1);
    else unsetenv("HOLA_DECIDER");

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_t *p = hola_plugin_load(so, &reg);
    if (!p) {
        fprintf(stderr, "load failed: %s\n", hola_plugin_last_error());
        return 2;
    }

    hola_decision_set_provider(fake_laya, NULL);
    hola_decision_set_status(fake_laya_status);

    cJSON *args = cJSON_Parse("{\"request\":{\"state\":{},\"questions\":{}}}");
    hola_tool_result_t *tr = hola_tool_registry_dispatch(&reg, "remote_decide", args, NULL, NULL, NULL);
    cJSON_Delete(args);

    if (strcmp(mode, "remote") == 0 || by_key) {
        const char *status = hola_decision_status();
        CHECK(status && strcmp(status, "remote:decision-mock") == 0,
              "remote decider keeps the hook and status after Laya registers");
        for (int i = 0; i < 3; i++)
            CHECK(strcmp(ask_reasoning(), "direct") == 0, "decision answered by the remote endpoint");
        pthread_mutex_lock(&g_count_lock);
        int accepts = g_accepts, requests = g_requests;
        pthread_mutex_unlock(&g_count_lock);
        CHECK(requests == 4, "three decisions and one tool call reach the endpoint");
        CHECK(accepts == 1, "requests share one connection");
        CHECK(tr && tr->status == 0, "remote_decide tool is registered");
    } else {
        const char *status = hola_decision_status();
        CHECK(status && strcmp(status, "ready") == 0, "Laya stays the decider");
        CHECK(strcmp(ask_reasoning(), "laya") == 0, "decision answered by Laya");
        pthread_mutex_lock(&g_count_lock);
        int requests = g_requests;
        pthread_mutex_unlock(&g_count_lock);
        CHECK(requests == 0, "no request reaches the remote endpoint");
        CHECK(tr == NULL, "remote_decide tool is not registered");
    }

    if (tr) hola_tool_result_free(tr);
    char path[4096];
    snprintf(path, sizeof(path), "%s/.hola/profiles.json", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    if (g_failures == 0) printf("remote_decider %s: all tests passed\n", mode);
    return g_failures ? 1 : 0;
}
