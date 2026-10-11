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

#define _GNU_SOURCE
#include "hola/hola.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

static void *mock_server(void *arg) {
    int srv = *(int *)arg;
    const char *body =
        "{\"answers\":{\"reasoning\":{\"type\":\"choice\",\"choice\":\"direct\","
        "\"confidence\":0.97,\"probabilities\":{\"think\":0.03,\"direct\":0.97}}}}";
    for (int i = 0; i < 2; i++) {
        int c = accept(srv, NULL, NULL);
        if (c < 0) break;
        char req[16384];
        (void)read(c, req, sizeof(req));
        char resp[2048];
        int n = snprintf(resp, sizeof(resp),
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
            "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
            strlen(body), body);
        (void)write(c, resp, (size_t)n);
        close(c);
    }
    close(srv);
    return NULL;
}

static int setup_mock_profile(int port) {
    mkdir(".hola", 0755);
    FILE *f = fopen(".hola/profiles.json", "w");
    if (!f) return -1;
    fprintf(f,
        "{\"profiles\":{\"qwen-decision-mock\":{"
        "\"model\":\"decision-model-preview\","
        "\"base_url\":\"http://127.0.0.1:%d/compatible-mode/v1\","
        "\"api_key\":\"mock\"}}}\n", port);
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    const char *so = argc > 1 ? argv[1] : "plugins/remote_decider.so";
    int mock = argc > 2 && strcmp(argv[2], "mock") == 0;

    if (mock) {
        int srv = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(srv, (struct sockaddr *)&sa, sizeof(sa));
        socklen_t sl = sizeof(sa);
        getsockname(srv, (struct sockaddr *)&sa, &sl);
        listen(srv, 2);
        if (setup_mock_profile(ntohs(sa.sin_port)) != 0) return 1;
        setenv("HOLA_DECISION_PROFILE", "qwen-decision-mock", 1);

        char cwd[4096];
        if (getcwd(cwd, sizeof(cwd))) setenv("HOLA_PROJECT_ROOT", cwd, 1);
        pthread_t th;
        pthread_create(&th, NULL, mock_server, &srv);
        pthread_detach(th);
    }

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_plugin_t *p = hola_plugin_load(so, &reg);
    if (!p) {
        fprintf(stderr, "load failed: %s\n", hola_plugin_last_error());
        return 1;
    }
    printf("plugin loaded, decider available: %d\n", hola_decision_available());

    cJSON *state = cJSON_CreateObject();
    cJSON_AddStringToObject(state, "task", "Fix a failing unit test in a C project.");
    cJSON_AddNumberToObject(state, "turn", 1);
    static const char *const criteria[] = {
        "think", "planning, debugging a failure, weighing options, or a multi-step change",
        "direct", "a simple lookup, a short answer, or relaying a tool result that needs no analysis",
        NULL, NULL
    };
    cJSON *ans = hola_decision_question(state, "reasoning", "choice",
        "Does the agent's next step need deep reasoning, or can it act or answer directly?",
        criteria);
    cJSON_Delete(state);
    int rc = 0;
    if (!ans) {
        printf("decider declined (see stderr / HOLA_VERBOSE for the reason)\n");
        rc = 2;
    } else {
        char *s = cJSON_PrintUnformatted(ans);
        printf("answer: %s\n", s);
        free(s);
        cJSON_Delete(ans);
    }

    const char *req_json =
        "{\"request\":{\"state\":{\"content\":\"Fix a failing unit test in a C project.\"},"
        "\"questions\":{\"reasoning\":{\"type\":\"choice\","
        "\"instructions\":\"Does this step need deep thinking?\","
        "\"criteria\":{\"think\":\"tricky debugging\",\"direct\":\"mechanical edit\"}}}}}";
    cJSON *args = cJSON_Parse(req_json);
    hola_tool_result_t *tr = hola_tool_registry_dispatch(&reg, "remote_decide", args,
                                                         NULL, NULL, NULL);
    cJSON_Delete(args);
    if (tr) {
        printf("tool status=%d content=%.400s\n", (int)tr->status,
               tr->content ? tr->content : "(null)");
        hola_tool_result_free(tr);
    } else {
        printf("tool dispatch returned NULL\n");
    }
    if (mock) unlink(".hola/profiles.json");
    return rc;
}
