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
#include "test_framework.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

typedef struct { int listen_fd; } server_t;

static void send_all(int fd, const char *s) {
    size_t n = strlen(s), off = 0;
    while (off < n) {
        ssize_t w = send(fd, s + off, n - off, MSG_NOSIGNAL);
        if (w <= 0) return;
        off += (size_t)w;
    }
}

static void *sse_server(void *arg) {
    server_t *sv = (server_t *)arg;
    int fd = accept(sv->listen_fd, NULL, NULL);
    if (fd < 0) return NULL;
    char req[8192];
    size_t got = 0;

    while (got < sizeof(req) - 1) {
        ssize_t r = recv(fd, req + got, sizeof(req) - 1 - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
        req[got] = '\0';
        if (strstr(req, "\r\n\r\n")) break;
    }
    usleep(20000);
    send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                 "Cache-Control: no-cache\r\nConnection: close\r\n\r\n");
    for (int i = 0; i < 6; i++) {
        char ev[256];
        snprintf(ev, sizeof(ev),
                 "data: {\"choices\":[{\"index\":0,\"delta\":{\"reasoning_content\":\"r%d\"}}]}\n\n", i);
        if (i == 3) {
            size_t half = strlen(ev) / 2;
            char a[256];
            memcpy(a, ev, half);
            a[half] = '\0';
            send_all(fd, a);
            usleep(120000);
            send_all(fd, ev + half);
        } else {
            send_all(fd, ev);
        }
        usleep(150000);
    }
    send_all(fd, "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ok\"}}]}\n\n");
    send_all(fd, "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n");
    send_all(fd, "data: [DONE]\n\n");
    close(fd);
    return NULL;
}

typedef struct {
    double t_first_reasoning;
    double t_first_text;
    int reasoning_calls;
} seen_t;

static void on_reasoning(const char *text, void *ud) {
    (void)text;
    seen_t *s = (seen_t *)ud;
    if (!s->reasoning_calls) s->t_first_reasoning = now_s();
    s->reasoning_calls++;
}
static void on_delta(const char *text, void *ud) {
    (void)text;
    seen_t *s = (seen_t *)ud;
    if (s->t_first_text == 0) s->t_first_text = now_s();
}

TEST(sse_deltas_arrive_while_the_transfer_is_running) {
    server_t sv;
    sv.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(sv.listen_fd >= 0);
    int one = 1;
    setsockopt(sv.listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(bind(sv.listen_fd, (struct sockaddr *)&addr, sizeof(addr)), 0);
    ASSERT_EQ(listen(sv.listen_fd, 1), 0);
    socklen_t alen = sizeof(addr);
    getsockname(sv.listen_fd, (struct sockaddr *)&addr, &alen);

    pthread_t th;
    pthread_create(&th, NULL, sse_server, &sv);

    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/v1", ntohs(addr.sin_port));
    hola_provider_t *prov = hola_provider_create("openai", "mock", url, "x", NULL);
    ASSERT_NOT_NULL(prov);

    hola_message_t *user = hola_message_new(HOLA_ROLE_USER, "hi");
    seen_t seen = {0};
    hola_response_t *resp = NULL;
    double t0 = now_s();
    int rc = hola_provider_chat_stream(prov, "mock", user, NULL, 0.0f, 256, &resp,
                                       on_delta, on_reasoning, &seen);
    double t_end = now_s();
    pthread_join(th, NULL);
    close(sv.listen_fd);

    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(resp);
    ASSERT_STREQ(resp->reasoning, "r0r1r2r3r4r5");
    ASSERT_STREQ(resp->content, "ok");
    ASSERT_EQ(seen.reasoning_calls, 6);

    ASSERT_TRUE(seen.t_first_reasoning - t0 < 0.5);
    ASSERT_TRUE(t_end - seen.t_first_reasoning > 0.6);
    ASSERT_TRUE(seen.t_first_text > seen.t_first_reasoning + 0.5);

    hola_response_free(resp);
    hola_message_chain_free(user);
    hola_provider_destroy(prov);
}

TEST(api_name_reports_the_wire_api) {
    hola_provider_t *chat = hola_provider_create("openai", "m", "http://x/v1", "k", NULL);
    hola_provider_t *resp = hola_provider_create("openai", "m", "http://x/v1", "k", "responses");
    hola_provider_t *codex = hola_provider_create("codex", "m", "http://x/v1", "k", NULL);
    hola_provider_t *anth = hola_provider_create("anthropic", "m", "http://x/v1", "k", NULL);

    hola_provider_t *url = hola_provider_create("openai", "m", "https://x/backend-api/responses", "k", NULL);
    ASSERT_STREQ(hola_provider_api_name(chat), "chat completions");
    ASSERT_STREQ(hola_provider_api_name(resp), "responses");
    ASSERT_STREQ(hola_provider_api_name(codex), "responses");
    ASSERT_STREQ(hola_provider_api_name(anth), "anthropic messages");
    ASSERT_STREQ(hola_provider_api_name(url), "chat completions");
    ASSERT_NULL(hola_provider_api_name(NULL));
    hola_provider_destroy(chat); hola_provider_destroy(resp); hola_provider_destroy(codex);
    hola_provider_destroy(anth); hola_provider_destroy(url);
}

static char g_captured_body[65536];
static const char *g_capture_reply;

static void *capture_server(void *arg) {
    server_t *sv = (server_t *)arg;
    int fd = accept(sv->listen_fd, NULL, NULL);
    if (fd < 0) return NULL;
    char req[65536];
    size_t got = 0;
    long want = -1;
    char *hdr_end = NULL;
    while (got < sizeof(req) - 1) {
        ssize_t r = recv(fd, req + got, sizeof(req) - 1 - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
        req[got] = '\0';
        if (!hdr_end && (hdr_end = strstr(req, "\r\n\r\n")) != NULL) {
            const char *cl = strcasestr(req, "content-length:");
            want = cl ? strtol(cl + 15, NULL, 10) : 0;
        }
        if (hdr_end && (long)(got - (size_t)(hdr_end + 4 - req)) >= want) break;
    }
    snprintf(g_captured_body, sizeof(g_captured_body), "%s", hdr_end ? hdr_end + 4 : "");
    if (g_capture_reply) {
        send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n");
        send_all(fd, g_capture_reply);
    } else {
        send_all(fd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                     "data: [DONE]\n\n");
    }
    close(fd);
    return NULL;
}

static hola_response_t *g_last_resp;

static const char *g_trace_path;
static const char *g_prompt_cache_key;
static const char *g_extra_body;

static const cJSON *g_tools = NULL;

static const char *g_url_path = NULL;

static cJSON *captured_request_msgs(const char *api_mode, const char *override_level,
                                    hola_message_t *chain) {
    server_t sv;
    sv.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(sv.listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(sv.listen_fd, (struct sockaddr *)&addr, sizeof(addr));
    listen(sv.listen_fd, 1);
    socklen_t alen = sizeof(addr);
    getsockname(sv.listen_fd, (struct sockaddr *)&addr, &alen);
    g_captured_body[0] = '\0';

    pthread_t th;
    pthread_create(&th, NULL, capture_server, &sv);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", ntohs(addr.sin_port),
             g_url_path ? g_url_path : "/v1");
    hola_provider_t *prov = hola_provider_create("openai", "mock", url, "x", api_mode);
    prov->reasoning_effort = override_level;
    if (g_trace_path) hola_provider_set_trace_path(prov, g_trace_path);
    prov->prompt_cache_key = g_prompt_cache_key;
    prov->extra_body = g_extra_body;
    hola_message_t *user = chain ? chain : hola_message_new(HOLA_ROLE_USER, "hi");
    hola_response_t *resp = NULL;
    hola_provider_chat_stream(prov, "mock", user, g_tools, 0.0f, 256, &resp, NULL, NULL, NULL);
    pthread_join(th, NULL);
    close(sv.listen_fd);
    if (g_last_resp) hola_response_free(g_last_resp);
    g_last_resp = resp;
    if (!chain) hola_message_chain_free(user);
    hola_provider_destroy(prov);
    return cJSON_Parse(g_captured_body);
}

static cJSON *captured_request(const char *api_mode, const char *override_level) {
    return captured_request_msgs(api_mode, override_level, NULL);
}

TEST(responses_function_tools_are_non_strict) {
    cJSON *tools = cJSON_Parse("[{\"type\":\"function\",\"function\":"
        "{\"name\":\"list_dir\",\"description\":\"list files\","
        "\"parameters\":{\"type\":\"object\",\"properties\":"
        "{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}}}]");
    ASSERT_NOT_NULL(tools);

    g_tools = tools;
    cJSON *body = captured_request("responses", NULL);
    ASSERT_NOT_NULL(body);
    const cJSON *rtools = cJSON_GetObjectItemCaseSensitive(body, "tools");
    ASSERT_TRUE(cJSON_IsArray(rtools));
    ASSERT_TRUE(cJSON_GetArraySize(rtools) > 0);
    const cJSON *t;
    cJSON_ArrayForEach(t, rtools) {
        const cJSON *strict = cJSON_GetObjectItemCaseSensitive(t, "strict");
        ASSERT_TRUE(cJSON_IsFalse(strict));
    }
    cJSON_Delete(body);

    body = captured_request(NULL, NULL);
    ASSERT_NOT_NULL(body);
    const cJSON *ctools = cJSON_GetObjectItemCaseSensitive(body, "tools");
    ASSERT_TRUE(cJSON_IsArray(ctools));
    ASSERT_TRUE(cJSON_GetArraySize(ctools) > 0);
    cJSON_ArrayForEach(t, ctools) {
        ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(t, "strict"));
        const cJSON *func = cJSON_GetObjectItemCaseSensitive(t, "function");
        if (func) ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(func, "strict"));
    }
    cJSON_Delete(body);
    g_tools = NULL;
    cJSON_Delete(tools);
}

TEST(reasoning_level_is_sent_on_chat_completions_and_responses) {
    setenv("HOLA_REASONING_STRENGTH", "high", 1);

    cJSON *body = captured_request(NULL, NULL);
    ASSERT_NOT_NULL(body);
    cJSON *eff = cJSON_GetObjectItemCaseSensitive(body, "reasoning_effort");
    ASSERT_TRUE(cJSON_IsString(eff));
    ASSERT_STREQ(eff->valuestring, "high");
    cJSON_Delete(body);

    body = captured_request("responses", NULL);
    ASSERT_NOT_NULL(body);
    cJSON *reasoning = cJSON_GetObjectItemCaseSensitive(body, "reasoning");
    ASSERT_TRUE(cJSON_IsObject(reasoning));
    cJSON *e2 = cJSON_GetObjectItemCaseSensitive(reasoning, "effort");
    ASSERT_TRUE(cJSON_IsString(e2));
    ASSERT_STREQ(e2->valuestring, "high");
    ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(body, "reasoning_effort"));
    cJSON_Delete(body);

    body = captured_request(NULL, "minimal");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(body, "reasoning_effort")->valuestring, "minimal");
    cJSON_Delete(body);
    body = captured_request("responses", "minimal");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(body, "reasoning"), "effort")->valuestring, "minimal");
    cJSON_Delete(body);

    setenv("HOLA_REASONING_STRENGTH", "ultra", 1);
    body = captured_request("responses", NULL);
    ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(body, "reasoning"));
    cJSON_Delete(body);

    unsetenv("HOLA_REASONING_STRENGTH");
    body = captured_request(NULL, NULL);
    ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(body, "reasoning_effort"));
    cJSON_Delete(body);
    body = captured_request("responses", NULL);
    ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(body, "reasoning"));
    cJSON_Delete(body);
}

static hola_message_t *cache_probe_chain(void) {
    hola_message_t *sys = hola_message_new(HOLA_ROLE_SYSTEM, "You are Hola.");
    hola_message_t *task = hola_message_new(HOLA_ROLE_USER, "list the files");
    hola_message_t *asst = hola_message_new(HOLA_ROLE_ASSISTANT, "");
    cJSON *args = cJSON_Parse("{\"path\":\".\"}");
    asst->tool_calls = hola_tool_call_new("call_1", "list_dir", args);
    cJSON_Delete(args);
    hola_message_t *tool = hola_message_tool_result("call_1", "a.c\nb.c\n", "list_dir");
    hola_message_t *frame = hola_message_new(HOLA_ROLE_USER, "\xc2\xa7state\ngoal: list the files\n");
    frame->volatile_tail = true;
    sys->next = task; task->prev = sys;
    task->next = asst; asst->prev = task;
    asst->next = tool; tool->prev = asst;
    tool->next = frame; frame->prev = tool;
    return sys;
}

static int cache_marked_message(const cJSON *body, int *count) {
    const cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    int found = -1, n = 0, idx = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, msgs) {
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(m, "content");
        const cJSON *part;
        if (cJSON_IsArray(content)) {
            cJSON_ArrayForEach(part, content)
                if (cJSON_GetObjectItemCaseSensitive(part, "cache_control")) { found = idx; n++; }
        }
        idx++;
    }
    if (count) *count = n;
    return found;
}

TEST(cache_breakpoint_skips_the_volatile_state_frame) {
    setenv("HOLA_OPENAI_CACHE_CONTROL", "1", 1);

    cJSON *body = captured_request_msgs("anthropic", NULL, cache_probe_chain());
    ASSERT_NOT_NULL(body);
    int n = 0;
    ASSERT_EQ(cache_marked_message(body, &n), 2);
    ASSERT_EQ(n, 1);
    cJSON_Delete(body);

    body = captured_request_msgs(NULL, NULL, cache_probe_chain());
    ASSERT_NOT_NULL(body);
    const cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    int marked[8] = {0};
    int i = 0;
    const cJSON *m;
    cJSON_ArrayForEach(m, msgs) {
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(m, "content");
        const cJSON *part;
        if (cJSON_IsArray(content))
            cJSON_ArrayForEach(part, content)
                if (cJSON_GetObjectItemCaseSensitive(part, "cache_control") && i < 8) marked[i] = 1;
        i++;
    }
    ASSERT_EQ(marked[0], 1);
    ASSERT_EQ(marked[3], 1);
    ASSERT_EQ(marked[4], 0);
    cJSON_Delete(body);
    unsetenv("HOLA_OPENAI_CACHE_CONTROL");
}

TEST(anthropic_usage_counts_cached_tokens_in_the_prompt) {
    g_capture_reply =
        "{\"id\":\"m\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"x\","
        "\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"stop_reason\":\"end_turn\","
        "\"usage\":{\"input_tokens\":17,\"output_tokens\":4,"
        "\"cache_creation_input_tokens\":100,\"cache_read_input_tokens\":11629}}";
    cJSON *body = captured_request_msgs("anthropic", NULL, NULL);
    ASSERT_NOT_NULL(body);
    cJSON_Delete(body);
    ASSERT_NOT_NULL(g_last_resp);
    ASSERT_EQ(g_last_resp->prompt_tokens, 17 + 100 + 11629);
    ASSERT_EQ(g_last_resp->cached_prompt_tokens, 11629);
    ASSERT_EQ(g_last_resp->completion_tokens, 4);
    ASSERT_TRUE(g_last_resp->cache_reported);
    g_capture_reply = NULL;
}

TEST(cache_reported_only_when_the_provider_sends_the_field) {
    g_capture_reply =
        "{\"id\":\"m\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"x\","
        "\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"stop_reason\":\"end_turn\","
        "\"usage\":{\"input_tokens\":17,\"output_tokens\":4}}";
    cJSON *body = captured_request_msgs("anthropic", NULL, NULL);
    cJSON_Delete(body);
    ASSERT_NOT_NULL(g_last_resp);
    ASSERT_FALSE(g_last_resp->cache_reported);
    ASSERT_EQ(g_last_resp->cached_prompt_tokens, 0);
    g_capture_reply = NULL;
}

TEST(trace_file_gets_the_usage_line_after_the_request) {
    char path[128];
    snprintf(path, sizeof(path), "/tmp/hola-test-usage-%d.txt", (int)getpid());
    remove(path);
    g_trace_path = path;
    g_capture_reply =
        "{\"id\":\"m\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"x\","
        "\"content\":[{\"type\":\"text\",\"text\":\"ok\"}],\"stop_reason\":\"end_turn\","
        "\"usage\":{\"input_tokens\":17,\"output_tokens\":4,"
        "\"cache_creation_input_tokens\":100,\"cache_read_input_tokens\":11629}}";
    cJSON *body = captured_request_msgs("anthropic", NULL, NULL);
    cJSON_Delete(body);
    g_capture_reply = NULL;
    g_trace_path = NULL;

    FILE *f = fopen(path, "rb");
    ASSERT_NOT_NULL(f);
    static char text[16384];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    remove(path);
    text[n] = '\0';
    ASSERT_NOT_NULL(strstr(text, "=== Request Body ===\n\n"));
    const char *usage = strstr(text, "\nUSAGE {");
    ASSERT_NOT_NULL(usage);
    ASSERT_TRUE(usage > strstr(text, "=== Request Body ==="));
    ASSERT_NOT_NULL(strstr(usage, "\"prompt_tokens\":11746,\"cached_tokens\":11629,\"completion_tokens\":4,"));
    ASSERT_NOT_NULL(strstr(usage, "\"cache_read_input_tokens\":11629"));
}

static const cJSON *anthropic_tool_result_block(const cJSON *body) {
    const cJSON *msgs = cJSON_GetObjectItemCaseSensitive(body, "messages");
    const cJSON *m;
    cJSON_ArrayForEach(m, msgs) {
        const cJSON *content = cJSON_GetObjectItemCaseSensitive(m, "content");
        const cJSON *part;
        if (cJSON_IsArray(content))
            cJSON_ArrayForEach(part, content) {
                const cJSON *type = cJSON_GetObjectItemCaseSensitive(part, "type");
                if (cJSON_IsString(type) && strcmp(type->valuestring, "tool_result") == 0)
                    return part;
            }
    }
    return NULL;
}

TEST(anthropic_tool_result_carries_is_error_only_when_failed) {
    for (int failed = 0; failed <= 1; failed++) {
        hola_message_t *chain = cache_probe_chain();
        hola_message_t *tool = chain->next->next->next;
        ASSERT_EQ(tool->role, HOLA_ROLE_TOOL);
        if (failed) tool->finish_reason = strdup("error");
        ASSERT_EQ(hola_message_tool_failed(tool), failed ? true : false);

        cJSON *body = captured_request_msgs("anthropic", NULL, chain);
        ASSERT_NOT_NULL(body);
        const cJSON *tr = anthropic_tool_result_block(body);
        ASSERT_NOT_NULL(tr);
        const cJSON *flag = cJSON_GetObjectItemCaseSensitive(tr, "is_error");
        if (failed) {
            ASSERT_TRUE(cJSON_IsTrue(flag));
        } else {
            ASSERT_TRUE(flag == NULL);
        }
        cJSON_Delete(body);
    }
}

TEST(openrouter_gets_session_id_with_the_cache_key) {
    g_prompt_cache_key = "hola-0123456789abcdef";
    g_url_path = "/openrouter.ai/api/v1";
    cJSON *body = captured_request_msgs(NULL, NULL, NULL);
    g_url_path = NULL;
    g_prompt_cache_key = NULL;
    ASSERT_NOT_NULL(body);
    const cJSON *sid = cJSON_GetObjectItemCaseSensitive(body, "session_id");
    ASSERT_TRUE(cJSON_IsString(sid));
    ASSERT_STREQ(sid->valuestring, "hola-0123456789abcdef");
    cJSON_Delete(body);
}

TEST(extra_body_is_merged_and_wins) {
    g_extra_body = "{\"top_p\":0.95,\"temperature\":0.6,\"chat_template_kwargs\":{\"thinking\":true}}";
    for (int r = 0; r < 2; r++) {
        cJSON *body = captured_request_msgs(r ? "responses" : NULL, NULL, NULL);
        ASSERT_NOT_NULL(body);
        const cJSON *tp = cJSON_GetObjectItemCaseSensitive(body, "top_p");
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(body, "temperature");
        const cJSON *kw = cJSON_GetObjectItemCaseSensitive(body, "chat_template_kwargs");
        ASSERT_TRUE(cJSON_IsNumber(tp) && tp->valuedouble == 0.95);
        ASSERT_TRUE(cJSON_IsNumber(t) && t->valuedouble == 0.6);
        ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(kw, "thinking")));

        int n = 0;
        for (const cJSON *it = body->child; it; it = it->next) n += strcmp(it->string, "temperature") == 0;
        ASSERT_EQ(n, 1);
        cJSON_Delete(body);
    }
    g_extra_body = NULL;
}

TEST(prompt_cache_key_is_sent_only_when_set) {
    const char *key = "hola-0123456789abcdef";
    for (int r = 0; r < 2; r++) {
        const char *mode = r ? "responses" : NULL;
        g_prompt_cache_key = key;
        cJSON *a = captured_request_msgs(mode, NULL, NULL);
        cJSON *b = captured_request_msgs(mode, NULL, NULL);
        g_prompt_cache_key = NULL;
        ASSERT_NOT_NULL(a);
        ASSERT_NOT_NULL(b);
        const cJSON *ka = cJSON_GetObjectItemCaseSensitive(a, "prompt_cache_key");
        const cJSON *kb = cJSON_GetObjectItemCaseSensitive(b, "prompt_cache_key");
        ASSERT_TRUE(cJSON_IsString(ka));
        ASSERT_TRUE(cJSON_IsString(kb));
        ASSERT_STREQ(ka->valuestring, key);
        ASSERT_STREQ(kb->valuestring, key);

        ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(a, "session_id"));
        cJSON_Delete(a);
        cJSON_Delete(b);

        cJSON *off = captured_request_msgs(mode, NULL, NULL);
        ASSERT_NOT_NULL(off);
        ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(off, "prompt_cache_key"));
        cJSON_Delete(off);
    }

    g_prompt_cache_key = "hola-0123456789abcdef";
    cJSON *ant = captured_request_msgs("anthropic", NULL, NULL);
    g_prompt_cache_key = NULL;
    ASSERT_NOT_NULL(ant);
    ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(ant, "prompt_cache_key"));
    cJSON_Delete(ant);
}

TEST(reasoning_levels_include_max_and_reject_unknown) {
    ASSERT_STREQ(hola_reasoning_level_valid("xhigh"), "xhigh");
    ASSERT_STREQ(hola_reasoning_level_valid("max"), "max");
    ASSERT_NULL(hola_reasoning_level_valid("ultra"));
    ASSERT_NULL(hola_reasoning_level_valid(NULL));
}

int main(void) {
    RUN_TEST(reasoning_levels_include_max_and_reject_unknown);
    RUN_TEST(sse_deltas_arrive_while_the_transfer_is_running);
    RUN_TEST(prompt_cache_key_is_sent_only_when_set);
    RUN_TEST(openrouter_gets_session_id_with_the_cache_key);
    RUN_TEST(extra_body_is_merged_and_wins);
    RUN_TEST(api_name_reports_the_wire_api);
    RUN_TEST(reasoning_level_is_sent_on_chat_completions_and_responses);
    RUN_TEST(responses_function_tools_are_non_strict);
    RUN_TEST(cache_breakpoint_skips_the_volatile_state_frame);
    RUN_TEST(anthropic_usage_counts_cached_tokens_in_the_prompt);
    RUN_TEST(cache_reported_only_when_the_provider_sends_the_field);
    RUN_TEST(trace_file_gets_the_usage_line_after_the_request);
    RUN_TEST(anthropic_tool_result_carries_is_error_only_when_failed);
    return REPORT();
}
