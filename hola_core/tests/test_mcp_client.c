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

#include "hola/mcp_client.h"
#include "test_framework.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <stdatomic.h>

static int write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(content, 1, strlen(content), f);
    fclose(f);
    return n == strlen(content) ? 0 : -1;
}

static const char *MOCK_SERVER_PY =
"import json, sys, time\n"
"def send(obj):\n"
"    print(json.dumps(obj), flush=True)\n"
"while True:\n"
"    line = sys.stdin.readline()\n"
"    if not line: break\n"
"    req = json.loads(line)\n"
"    mid = req.get('id')\n"
"    method = req.get('method')\n"
"    if method == 'initialize':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'mock','version':'1.0'}}})\n"
"    elif method == 'notifications/initialized':\n"
"        continue\n"
"    elif method == 'tools/list':\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'tools':[\n"
"            {'name':'echo','description':'echo input','inputSchema':{'type':'object','properties':{'msg':{'type':'string'}},'required':['msg']}}\n"
"        ]}})\n"
"    elif method == 'tools/call':\n"
"        args = req.get('params',{}).get('arguments',{})\n"
"        if args.get('msg') == 'hang': time.sleep(1.2)\n"
"        send({'jsonrpc':'2.0','id':mid,'result':{'content':[{'type':'text','text':'echo: ' + args.get('msg','')}]} })\n"
"    else:\n"
"        send({'jsonrpc':'2.0','id':mid,'error':{'code':-32601,'message':'unknown method'}})\n";

static const char *MOCK_HTTP_SERVER_PY =
"import json, sys\n"
"from http.server import BaseHTTPRequestHandler, HTTPServer\n"
"class H(BaseHTTPRequestHandler):\n"
"    def log_message(self, *a): pass\n"
"    def do_POST(self):\n"
"        n = int(self.headers.get('content-length','0'))\n"
"        req = json.loads(self.rfile.read(n) or b'{}')\n"
"        mid = req.get('id')\n"
"        method = req.get('method')\n"
"        if method == 'initialize':\n"
"            res = {'jsonrpc':'2.0','id':mid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'http','version':'1.0'}}}\n"
"        elif method == 'notifications/initialized':\n"
"            res = {'jsonrpc':'2.0','id':mid,'result':{}}\n"
"        elif method == 'tools/list':\n"
"            res = {'jsonrpc':'2.0','id':mid,'result':{'tools':[{'name':'echo','description':'echo input','inputSchema':{'type':'object','properties':{'msg':{'type':'string'}},'required':['msg']}}]}}\n"
"        elif method == 'tools/call':\n"
"            args = req.get('params',{}).get('arguments',{})\n"
"            res = {'jsonrpc':'2.0','id':mid,'result':{'content':[{'type':'text','text':'remote: ' + args.get('msg','')}]}}\n"
"        else:\n"
"            res = {'jsonrpc':'2.0','id':mid,'error':{'code':-32601,'message':'unknown'}}\n"
"        body = json.dumps(res).encode()\n"
"        self.send_response(200)\n"
"        self.send_header('content-type','application/json')\n"
"        self.send_header('content-length',str(len(body)))\n"
"        self.end_headers()\n"
"        self.wfile.write(body)\n"
"port = int(sys.argv[1])\n"
"HTTPServer(('127.0.0.1', port), H).serve_forever()\n";

TEST(spawn_initialize_list_call) {
    char tmp[] = "/tmp/hola_test_mcp_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char script[4096];
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);
    ASSERT_EQ(write_file(script, MOCK_SERVER_PY), 0);

    char *args[] = { "python3", script, NULL };
    hola_mcp_server_t *srv = hola_mcp_server_spawn("python3", args, NULL, "mock");
    ASSERT_NOT_NULL(srv);
    ASSERT_TRUE(hola_mcp_server_alive(srv));

    ASSERT_EQ(hola_mcp_server_initialize(srv), 0);

    cJSON *tools_res = hola_mcp_server_list_tools(srv);
    ASSERT_NOT_NULL(tools_res);
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(tools_res, "tools");
    ASSERT_TRUE(cJSON_IsArray(tools) && cJSON_GetArraySize(tools) == 1);
    cJSON_Delete(tools_res);

    cJSON *args_json = cJSON_Parse("{\"msg\":\"hello\"}");
    cJSON *call_res = hola_mcp_server_call_tool(srv, "echo", args_json);
    ASSERT_NOT_NULL(call_res);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(call_res, "content");
    ASSERT_TRUE(cJSON_IsArray(content));
    cJSON *first = cJSON_GetArrayItem(content, 0);
    ASSERT_NOT_NULL(first);
    cJSON *text = cJSON_GetObjectItemCaseSensitive(first, "text");
    ASSERT_TRUE(cJSON_IsString(text));
    ASSERT_STREQ(text->valuestring, "echo: hello");

    cJSON_Delete(args_json);
    cJSON_Delete(call_res);
    hola_mcp_server_stop(srv);
    remove(script);
    rmdir(tmp);
}

TEST(invalid_command_fails) {
    char *args[] = { "no-such-mcp-server-xyz", NULL };
    hola_mcp_server_t *srv = hola_mcp_server_spawn("no-such-mcp-server-xyz", args, NULL, "bad");

    if (srv) {
        int rc = hola_mcp_server_initialize(srv);
        ASSERT_TRUE(rc != 0);
        hola_mcp_server_stop(srv);
    }
}

typedef struct { atomic_bool interrupted; } cancel_probe_t;

static bool cancel_probe(void *userdata) {
    return atomic_load(&((cancel_probe_t *)userdata)->interrupted);
}

static void *cancel_after_short_wait(void *userdata) {
    usleep(150000);
    atomic_store(&((cancel_probe_t *)userdata)->interrupted, true);
    return NULL;
}

TEST(stdio_tool_call_stops_promptly_on_cancel) {
    char tmp[] = "/tmp/hola_test_mcp_cancel_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));
    char script[4096];
    snprintf(script, sizeof(script), "%s/mock_server.py", tmp);
    ASSERT_EQ(write_file(script, MOCK_SERVER_PY), 0);
    char *args[] = { "python3", script, NULL };
    hola_mcp_server_t *srv = hola_mcp_server_spawn("python3", args, NULL, "cancel_mock");
    ASSERT_NOT_NULL(srv);
    ASSERT_EQ(hola_mcp_server_initialize(srv), 0);

    cancel_probe_t probe = {0};
    pthread_t thread;
    ASSERT_EQ(pthread_create(&thread, NULL, cancel_after_short_wait, &probe), 0);
    cJSON *arguments = cJSON_Parse("{\"msg\":\"hang\"}");
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    cJSON *result = hola_mcp_server_call_tool_cancellable(
        srv, "echo", arguments, cancel_probe, &probe);
    clock_gettime(CLOCK_MONOTONIC, &end);
    pthread_join(thread, NULL);
    ASSERT_NULL(result);
    ASSERT_TRUE(strstr(hola_mcp_server_last_error(srv), "interrupted") != NULL);
    long elapsed_ms = (end.tv_sec - start.tv_sec) * 1000 +
                      (end.tv_nsec - start.tv_nsec) / 1000000;
    ASSERT_TRUE(elapsed_ms < 1000);

    atomic_store(&probe.interrupted, false);
    cJSON *next_args = cJSON_Parse("{\"msg\":\"next\"}");
    cJSON *next_result = hola_mcp_server_call_tool(srv, "echo", next_args);
    ASSERT_NOT_NULL(next_result);
    char *rendered = cJSON_PrintUnformatted(next_result);
    ASSERT_TRUE(rendered && strstr(rendered, "echo: next") != NULL);
    free(rendered);
    cJSON_Delete(next_result);
    cJSON_Delete(next_args);
    cJSON_Delete(arguments);
    hola_mcp_server_stop(srv);
    remove(script);
    rmdir(tmp);
}

TEST(http_initialize_list_call) {
    char tmp[] = "/tmp/hola_test_mcp_http_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmp));

    char script[4096];
    snprintf(script, sizeof(script), "%s/mock_http_server.py", tmp);
    ASSERT_EQ(write_file(script, MOCK_HTTP_SERVER_PY), 0);

    int port = 18731;
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        char port_s[32];
        snprintf(port_s, sizeof(port_s), "%d", port);
        execlp("python3", "python3", script, port_s, (char *)NULL);
        _exit(127);
    }
    sleep(1);

    char url[256];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/mcp", port);
    hola_mcp_server_t *srv = hola_mcp_server_connect_http(url, NULL, "remote");
    ASSERT_NOT_NULL(srv);
    ASSERT_TRUE(hola_mcp_server_alive(srv));
    ASSERT_EQ(hola_mcp_server_initialize(srv), 0);

    cJSON *tools_res = hola_mcp_server_list_tools(srv);
    ASSERT_NOT_NULL(tools_res);
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(tools_res, "tools");
    ASSERT_TRUE(cJSON_IsArray(tools) && cJSON_GetArraySize(tools) == 1);
    cJSON_Delete(tools_res);

    cJSON *args_json = cJSON_Parse("{\"msg\":\"hello\"}");
    cJSON *call_res = hola_mcp_server_call_tool(srv, "echo", args_json);
    ASSERT_NOT_NULL(call_res);
    cJSON *content = cJSON_GetObjectItemCaseSensitive(call_res, "content");
    cJSON *first = cJSON_GetArrayItem(content, 0);
    cJSON *text = cJSON_GetObjectItemCaseSensitive(first, "text");
    ASSERT_TRUE(cJSON_IsString(text));
    ASSERT_STREQ(text->valuestring, "remote: hello");

    cJSON_Delete(args_json);
    cJSON_Delete(call_res);
    hola_mcp_server_stop(srv);
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    remove(script);
    rmdir(tmp);
}

int main(void) {
    RUN_TEST(stdio_tool_call_stops_promptly_on_cancel);
    RUN_TEST(spawn_initialize_list_call);
    RUN_TEST(invalid_command_fails);
    RUN_TEST(http_initialize_list_call);
    return REPORT();
}
