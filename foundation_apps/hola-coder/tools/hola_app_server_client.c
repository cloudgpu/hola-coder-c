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

#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
int main(void) {
    fprintf(stderr, "hola-app-client: the spawn smoke client currently requires POSIX fork/pipe\n");
    return 2;
}
#else
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    pid_t pid;
    FILE *to_server;
    FILE *from_server;
} child_t;

static int spawn_daemon(const char *binary, child_t *out) {
    int in_pipe[2], out_pipe[2];
    if (pipe(in_pipe) != 0 || pipe(out_pipe) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        execl(binary, binary, "-d", (char *)NULL);
        _exit(127);
    }
    close(in_pipe[0]);
    close(out_pipe[1]);
    out->pid = pid;
    out->to_server = fdopen(in_pipe[1], "w");
    out->from_server = fdopen(out_pipe[0], "r");
    if (!out->to_server || !out->from_server) return -1;
    setvbuf(out->to_server, NULL, _IOLBF, 0);
    return 0;
}

static int send_json(FILE *to, cJSON *msg) {
    char *line = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    if (!line) return -1;
    int rc = fprintf(to, "%s\n", line) < 0 ? -1 : 0;
    fflush(to);
    free(line);
    return rc;
}

static cJSON *request(FILE *to, FILE *from, int id,
                      const char *method, cJSON *params) {
    cJSON *req = cJSON_CreateObject();
    cJSON_AddNumberToObject(req, "id", id);
    cJSON_AddStringToObject(req, "method", method);
    cJSON_AddItemToObject(req, "params", params ? params : cJSON_CreateObject());
    if (send_json(to, req) != 0) return NULL;

    char *line = NULL;
    size_t cap = 0;
    cJSON *matched = NULL;
    while (getline(&line, &cap, from) >= 0) {
        cJSON *msg = cJSON_Parse(line);
        if (!msg) continue;
        cJSON *mid = cJSON_GetObjectItemCaseSensitive(msg, "id");
        if (cJSON_IsNumber(mid) && mid->valueint == id) {
            matched = msg;
            break;
        }
        char *shown = cJSON_PrintUnformatted(msg);
        if (shown) {
            fprintf(stderr, "notification: %s\n", shown);
            free(shown);
        }
        cJSON_Delete(msg);
    }
    free(line);
    return matched;
}

static int response_ok(cJSON *response) {
    return response &&
           cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(response, "result")) &&
           !cJSON_GetObjectItemCaseSensitive(response, "error");
}

int main(int argc, char **argv) {
    const char *binary = argc > 1 ? argv[1] : "./bin/hola-coder";
    child_t child = {0};
    if (spawn_daemon(binary, &child) != 0) {
        fprintf(stderr, "hola-app-client: spawn failed: %s\n", strerror(errno));
        return 1;
    }

    cJSON *init_params = cJSON_CreateObject();
    cJSON *client_info = cJSON_CreateObject();
    cJSON_AddStringToObject(client_info, "name", "hola_app_server_client");
    cJSON_AddStringToObject(client_info, "title", "Hola App Server Smoke Client");
    cJSON_AddStringToObject(client_info, "version", "0.1");
    cJSON_AddItemToObject(init_params, "clientInfo", client_info);
    cJSON *init = request(child.to_server, child.from_server, 1,
                          "initialize", init_params);
    if (!response_ok(init)) {
        fprintf(stderr, "initialize failed\n");
        cJSON_Delete(init);
        goto fail;
    }
    cJSON_Delete(init);

    cJSON *initialized = cJSON_CreateObject();
    cJSON_AddStringToObject(initialized, "method", "initialized");
    cJSON_AddItemToObject(initialized, "params", cJSON_CreateObject());
    send_json(child.to_server, initialized);

    cJSON *models = request(child.to_server, child.from_server, 2,
                            "model/list", cJSON_CreateObject());
    if (!response_ok(models)) {
        fprintf(stderr, "model/list failed\n");
        cJSON_Delete(models);
        goto fail;
    }
    cJSON_Delete(models);

    cJSON *start = request(child.to_server, child.from_server, 3,
                           "thread/start", cJSON_CreateObject());
    if (!response_ok(start)) {
        fprintf(stderr, "thread/start failed\n");
        cJSON_Delete(start);
        goto fail;
    }
    cJSON *result = cJSON_GetObjectItemCaseSensitive(start, "result");
    cJSON *thread = cJSON_GetObjectItemCaseSensitive(result, "thread");
    cJSON *thread_id = cJSON_GetObjectItemCaseSensitive(thread, "id");
    if (!cJSON_IsString(thread_id)) {
        fprintf(stderr, "thread/start returned no thread id\n");
        cJSON_Delete(start);
        goto fail;
    }
    char *id_copy = strdup(thread_id->valuestring);
    cJSON_Delete(start);
    if (!id_copy) goto fail;

    cJSON *read_params = cJSON_CreateObject();
    cJSON_AddStringToObject(read_params, "threadId", id_copy);
    cJSON_AddBoolToObject(read_params, "includeTurns", 1);
    cJSON *read = request(child.to_server, child.from_server, 4,
                          "thread/read", read_params);
    if (!response_ok(read)) {
        fprintf(stderr, "thread/read failed\n");
        free(id_copy);
        cJSON_Delete(read);
        goto fail;
    }
    cJSON_Delete(read);

    printf("hola app-server smoke: ok (%s)\n", id_copy);
    free(id_copy);
    fclose(child.to_server);
    fclose(child.from_server);
    int status = 0;
    waitpid(child.pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;

fail:
    if (child.to_server) fclose(child.to_server);
    if (child.from_server) fclose(child.from_server);
    kill(child.pid, SIGTERM);
    waitpid(child.pid, NULL, 0);
    return 1;
}
#endif
