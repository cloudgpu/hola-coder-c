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
#include "hola/json_utils.h"
#include "hola/token_estimator.h"
#include "hola/task_planner.h"
#include "hola/str.h"
#include "hola/env.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

typedef struct {
    int call_count;

} mock_state_t;

static int mock_chat(hola_provider_t *p,
                     const char *model,
                     const hola_message_t *messages,
                     const cJSON *tools,
                     float temperature,
                     unsigned max_tokens,
                     hola_response_t **out_resp) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    hola_response_t *r = hola_response_new();
    mock_state_t *st = (mock_state_t *)p->base_url;
    if (!st) {

        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    if (st->call_count == 0) {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("The sum is 5.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int mock_chat_stream(hola_provider_t *p,
                            const char *model,
                            const hola_message_t *messages,
                            const cJSON *tools,
                            float temperature,
                            unsigned max_tokens,
                            hola_response_t **out_resp,
                            void (*on_delta)(const char *text, void *ud),
                            void (*on_reasoning)(const char *text, void *ud),
                            void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;

    return mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void mock_destroy(hola_provider_t *p) {
    if (!p) return;
    free(p->provider_name);
    free(p->model);
    free(p->base_url);
    free(p->api_key);
    free(p);
}

static long mock_last_status(const hola_provider_t *p) { (void)p; return 200; }
static const char *mock_last_err(const hola_provider_t *p) { (void)p; return ""; }

static hola_provider_t *make_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = mock_chat,
        .chat_stream = mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");

    mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} plan_mock_state_t;

static int plan_mock_chat(hola_provider_t *p,
                          const char *model,
                          const hola_message_t *messages,
                          const cJSON *tools,
                          float temperature,
                          unsigned max_tokens,
                          hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;

    plan_mock_state_t *st = (plan_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("stop");
        r->content = strdup("I will use the calc tool to compute the sum.");
    } else if (st->call_count == 1) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("The sum is 5.");
    }
    st->call_count++;
    *out_resp = r;
    (void)messages;
    return 0;
}

static int plan_mock_chat_stream(hola_provider_t *p,
                                 const char *model,
                                 const hola_message_t *messages,
                                 const cJSON *tools,
                                 float temperature,
                                 unsigned max_tokens,
                                 hola_response_t **out_resp,
                                 void (*on_delta)(const char*, void*),
                                 void (*on_reasoning)(const char*, void*),
                                 void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return plan_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_plan_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = plan_mock_chat,
        .chat_stream = plan_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    plan_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} late_plan_mock_state_t;

static int late_plan_mock_chat(hola_provider_t *p,
                               const char *model,
                               const hola_message_t *messages,
                               const cJSON *tools,
                               float temperature,
                               unsigned max_tokens,
                               hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;

    late_plan_mock_state_t *st = (late_plan_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else if (st->call_count == 1) {

        r->finish_reason = strdup("stop");
        r->content = strdup("Next, I will compute the final result.");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("The sum is 5.");
    }
    st->call_count++;
    *out_resp = r;
    (void)messages;
    return 0;
}

static int late_plan_mock_chat_stream(hola_provider_t *p,
                                      const char *model,
                                      const hola_message_t *messages,
                                      const cJSON *tools,
                                      float temperature,
                                      unsigned max_tokens,
                                      hola_response_t **out_resp,
                                      void (*on_delta)(const char*, void*),
                                      void (*on_reasoning)(const char*, void*),
                                      void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return late_plan_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_late_plan_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = late_plan_mock_chat,
        .chat_stream = late_plan_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    late_plan_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} budget_mock_state_t;

static int budget_mock_chat(hola_provider_t *p,
                            const char *model,
                            const hola_message_t *messages,
                            const cJSON *tools,
                            float temperature,
                            unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    budget_mock_state_t *st = (budget_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
        r->prompt_tokens = 150;
        r->completion_tokens = 20;
    } else {

        r->finish_reason = strdup("stop");
        r->content = strdup("The sum is 5.");
        r->prompt_tokens = 200;
        r->completion_tokens = 10;
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int budget_mock_chat_stream(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp,
                                   void (*on_delta)(const char*, void*),
                                   void (*on_reasoning)(const char*, void*),
                                   void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return budget_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_budget_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = budget_mock_chat,
        .chat_stream = budget_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    budget_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} length_mock_state_t;

static int length_mock_chat(hola_provider_t *p,
                            const char *model,
                            const hola_message_t *messages,
                            const cJSON *tools,
                            float temperature,
                            unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    length_mock_state_t *st = (length_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("length");
        r->content = strdup("I will create the file by writing the");
    } else {

        r->finish_reason = strdup("stop");
        r->content = strdup("Done! The file has been created.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int length_mock_chat_stream(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp,
                                   void (*on_delta)(const char*, void*),
                                   void (*on_reasoning)(const char*, void*),
                                   void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return length_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_length_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = length_mock_chat,
        .chat_stream = length_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    length_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} final_response_mock_state_t;

static int final_response_mock_chat(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    final_response_mock_state_t *st = (final_response_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {

        r->finish_reason = strdup("stop");
        r->content = strdup("FINAL_RESPONSE: The sum is 5.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int final_response_mock_chat_stream(hola_provider_t *p,
                                           const char *model,
                                           const hola_message_t *messages,
                                           const cJSON *tools,
                                           float temperature,
                                           unsigned max_tokens,
                                           hola_response_t **out_resp,
                                           void (*on_delta)(const char*, void*),
                                           void (*on_reasoning)(const char*, void*),
                                           void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return final_response_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_final_response_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = final_response_mock_chat,
        .chat_stream = final_response_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    final_response_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} final_response_with_tools_mock_state_t;

static int final_response_with_tools_mock_chat(hola_provider_t *p,
                                               const char *model,
                                               const hola_message_t *messages,
                                               const cJSON *tools,
                                               float temperature,
                                               unsigned max_tokens,
                                               hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    final_response_with_tools_mock_state_t *st =
        (final_response_with_tools_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();

    r->finish_reason = strdup("tool_calls");
    r->content = strdup("FINAL_RESPONSE: Done, no more work needed.");
    cJSON *args = cJSON_Parse("{\"a\":2,\"b\":3,\"operation\":\"add\"}");
    hola_tool_call_t *tc = hola_tool_call_new("call1", "calc", args);
    cJSON_Delete(args);
    r->tools = tc;
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int final_response_with_tools_mock_chat_stream(hola_provider_t *p,
                                                      const char *model,
                                                      const hola_message_t *messages,
                                                      const cJSON *tools,
                                                      float temperature,
                                                      unsigned max_tokens,
                                                      hola_response_t **out_resp,
                                                      void (*on_delta)(const char*, void*),
                                                      void (*on_reasoning)(const char*, void*),
                                                      void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return final_response_with_tools_mock_chat(p, model, messages, tools,
                                               temperature, max_tokens, out_resp);
}

static hola_provider_t *make_final_response_with_tools_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = final_response_with_tools_mock_chat,
        .chat_stream = final_response_with_tools_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    final_response_with_tools_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} invalid_tool_mock_state_t;

static int invalid_tool_mock_chat(hola_provider_t *p,
                                  const char *model,
                                  const hola_message_t *messages,
                                  const cJSON *tools,
                                  float temperature,
                                  unsigned max_tokens,
                                  hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    invalid_tool_mock_state_t *st = (invalid_tool_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("tool_calls");
    cJSON *args = cJSON_Parse("{\"path\":\"index.html\"}");
    hola_tool_call_t *tc = hola_tool_call_new("call_bad", "write_file", args);
    cJSON_Delete(args);
    r->tools = tc;
    r->content = strdup("");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int invalid_tool_mock_chat_stream(hola_provider_t *p,
                                         const char *model,
                                         const hola_message_t *messages,
                                         const cJSON *tools,
                                         float temperature,
                                         unsigned max_tokens,
                                         hola_response_t **out_resp,
                                         void (*on_delta)(const char*, void*),
                                         void (*on_reasoning)(const char*, void*),
                                         void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return invalid_tool_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_invalid_tool_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = invalid_tool_mock_chat,
        .chat_stream = invalid_tool_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    invalid_tool_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} valid_then_invalid_mock_state_t;

static int valid_then_invalid_mock_chat(hola_provider_t *p,
                                        const char *model,
                                        const hola_message_t *messages,
                                        const cJSON *tools,
                                        float temperature,
                                        unsigned max_tokens,
                                        hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    valid_then_invalid_mock_state_t *st = (valid_then_invalid_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("tool_calls");
    cJSON *args = NULL;
    if (st->call_count == 0) {
        args = cJSON_Parse("{\"path\":\"index.html\",\"content\":\"hello\"}");
    } else {
        args = cJSON_Parse("{\"path\":\"index.html\"}");
    }
    hola_tool_call_t *tc = hola_tool_call_new("call_write", "write_file", args);
    cJSON_Delete(args);
    r->tools = tc;
    r->content = strdup("");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int valid_then_invalid_mock_chat_stream(hola_provider_t *p,
                                               const char *model,
                                               const hola_message_t *messages,
                                               const cJSON *tools,
                                               float temperature,
                                               unsigned max_tokens,
                                               hola_response_t **out_resp,
                                               void (*on_delta)(const char*, void*),
                                               void (*on_reasoning)(const char*, void*),
                                               void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return valid_then_invalid_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_valid_then_invalid_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = valid_then_invalid_mock_chat,
        .chat_stream = valid_then_invalid_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    valid_then_invalid_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_calc(const char *name, const cJSON *args,
                                     const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(args, "a");
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(args, "b");
    const cJSON *op = cJSON_GetObjectItemCaseSensitive(args, "operation");
    if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b) || !cJSON_IsString(op))
        return hola_tool_result_new_success("bad args");
    double res = 0;
    if (strcmp(op->valuestring, "add") == 0) res = a->valuedouble + b->valuedouble;
    char buf[32]; snprintf(buf, sizeof(buf), "%.0f", res);
    return hola_tool_result_new_success(buf);
}

static bool check_always(void) { return true; }

static int write_file_dispatch_count = 0;

static hola_tool_result_t *tool_write_file_test(const char *name, const cJSON *args,
                                                const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    write_file_dispatch_count++;
    return hola_tool_result_new_success("Successfully updated index.html\nSnapshot: none\nDiff:\n(no diff generated)\n");
}

static hola_tool_result_t *tool_custom_reader(const char *name, const cJSON *args,
                                              const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("custom read result");
}

static hola_tool_result_t *tool_custom_project_write(const char *name, const cJSON *args,
                                                     const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("Successfully updated project file");
}

static hola_tool_result_t *tool_custom_plan_write(const char *name, const cJSON *args,
                                                  const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("Plan created");
}

static hola_tool_result_t *tool_custom_skill_write(const char *name, const cJSON *args,
                                                   const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("Skill saved");
}

static hola_tool_result_t *tool_custom_external_write(const char *name, const cJSON *args,
                                                      const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("External action done");
}

static hola_tool_result_t *tool_custom_external_write_fail(const char *name, const cJSON *args,
                                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_error("MCP error: server disconnected", 0);
}

typedef struct {
    int tool_starts;
    int tool_finishes;
    char last_tool[64];
    char last_result[128];
} cb_state_t;

static void cb_tool_start(const char *name, const char *args, void *ud) {
    cb_state_t *s = (cb_state_t *)ud;
    s->tool_starts++;
    snprintf(s->last_tool, sizeof(s->last_tool), "%s", name ? name : "");
    (void)args;
}

static void cb_tool_finish(const char *name, const hola_tool_result_t *result, void *ud) {
    cb_state_t *s = (cb_state_t *)ud;
    s->tool_finishes++;
    if (result && result->content)
        snprintf(s->last_result, sizeof(s->last_result), "%s", result->content);
    (void)name;
}

TEST(simple_run_with_tool) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();

    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "5") != NULL);

    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);
    ASSERT_STREQ(cbs.last_tool, "calc");
    ASSERT_STREQ(cbs.last_result, "5");

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int g_switched_calc_calls;

static hola_tool_result_t *tool_calc_counted(const char *name, const cJSON *args,
                                             const char *task_id, void *ud) {
    g_switched_calc_calls++;
    return tool_calc(name, args, task_id, ud);
}

static void register_calc_in(hola_tool_registry_t *reg, const char *toolset) {
    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(reg, "calc", toolset, &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc_counted, check_always, false, "c", 0);
    cJSON_Delete(cp);
}

TEST(switched_off_toolset_refuses_a_call_by_name) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_calc_in(&reg, "mcp:math");

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    ASSERT_EQ(hola_agent_set_toolset_enabled(agent, "mcp:math", false), 0);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = { .on_tool_start = cb_tool_start, .on_tool_finish = cb_tool_finish };
    g_switched_calc_calls = 0;
    char *result = NULL;
    hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    free(result);
    ASSERT_EQ(g_switched_calc_calls, 0);
    ASSERT_TRUE(strstr(cbs.last_result, "switched off") != NULL);
    ASSERT_TRUE(strstr(cbs.last_result, "/mcp on math") != NULL);

    ASSERT_EQ(hola_agent_set_toolset_enabled(agent, "mcp:math", true), 0);
    ((mock_state_t *)prov->base_url)->call_count = 0;
    memset(&cbs, 0, sizeof(cbs));
    result = NULL;
    hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    free(result);
    ASSERT_EQ(g_switched_calc_calls, 1);
    ASSERT_STREQ(cbs.last_result, "5");

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(switching_one_server_on_splits_a_disabled_family) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_calc_in(&reg, "mcp:alpha");
    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ps = { .name = "other", .description = "other", .parameters = pp };
    hola_tool_registry_register(&reg, "other", "mcp:beta", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_calc, check_always, false, "o", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    ASSERT_EQ(hola_str_array_add(&cfg->disabled_toolsets, "mcp"), 0);
    ASSERT_EQ(hola_agent_config_set_toolset_enabled(cfg, &reg, "mcp:alpha", true), 0);
    ASSERT_FALSE(hola_str_array_contains((const char *const *)cfg->disabled_toolsets, "mcp"));
    ASSERT_TRUE(hola_str_array_contains((const char *const *)cfg->disabled_toolsets, "mcp:beta"));
    ASSERT_TRUE(hola_str_array_contains((const char *const *)cfg->pinned_toolsets, "mcp:alpha"));
    ASSERT_TRUE(hola_toolset_allowed("mcp:alpha", (const char **)cfg->enabled_toolsets, (const char **)cfg->disabled_toolsets));
    ASSERT_FALSE(hola_toolset_allowed("mcp:beta", (const char **)cfg->enabled_toolsets, (const char **)cfg->disabled_toolsets));

    ASSERT_EQ(hola_agent_config_set_toolset_enabled(cfg, &reg, "mcp:alpha", false), 0);
    ASSERT_FALSE(hola_str_array_contains((const char *const *)cfg->pinned_toolsets, "mcp:alpha"));
    ASSERT_FALSE(hola_toolset_allowed("mcp:alpha", (const char **)cfg->enabled_toolsets, (const char **)cfg->disabled_toolsets));

    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int calls;
    char seen[4][512];
} route_probe_t;

static int route_probe_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                            const cJSON *tools, float temperature, unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)messages; (void)temperature; (void)max_tokens;
    route_probe_t *st = (route_probe_t *)p->base_url;
    if (st->calls < 4) {
        const cJSON *it;
        cJSON_ArrayForEach(it, tools) {
            const cJSON *fn = cJSON_GetObjectItemCaseSensitive((cJSON *)it, "function");
            const cJSON *nm = cJSON_GetObjectItemCaseSensitive((cJSON *)fn, "name");
            if (cJSON_IsString(nm)) {
                strncat(st->seen[st->calls], nm->valuestring, 500 - strlen(st->seen[st->calls]));
                strncat(st->seen[st->calls], ",", 500 - strlen(st->seen[st->calls]));
            }
        }
    }
    st->calls++;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("done");
    *out_resp = r;
    return 0;
}

static int route_probe_stream(hola_provider_t *p, const char *model, const hola_message_t *messages,
                              const cJSON *tools, float temperature, unsigned max_tokens,
                              hola_response_t **out_resp,
                              void (*on_delta)(const char *, void *),
                              void (*on_reasoning)(const char *, void *), void *ud) {
    (void)on_delta; (void)on_reasoning; (void)ud;
    return route_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static int g_selector_mode;

static char **fake_selector(const char *request, const cJSON *catalog, void *ud) {
    (void)request; (void)ud;
    ASSERT_TRUE(cJSON_GetArraySize(catalog) >= 2);
    if (g_selector_mode == 0) {
        char **out = NULL;
        hola_str_array_add(&out, "calc");
        return out;
    }
    if (g_selector_mode == 1) return NULL;
    char **out = NULL;
    hola_str_array_add(&out, "no_such_tool");
    return out;
}

TEST(tool_selector_routes_once_per_turn_and_keeps_its_window) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_calc_in(&reg, "math");
    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ps = { .name = "other", .description = "other", .parameters = pp };
    hola_tool_registry_register(&reg, "other", "misc", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_calc, check_always, false, "o", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = route_probe_chat, .chat_stream = route_probe_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status, .last_error = mock_last_err };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    route_probe_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;

    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;

    g_selector_mode = 2;
    hola_agent_set_tool_selector(agent, fake_selector, NULL);
    hola_agent_run(agent, "add two numbers", NULL, NULL, &result);
    free(result); result = NULL;
    ASSERT_TRUE(strstr(st->seen[0], "calc,") != NULL);
    ASSERT_TRUE(strstr(st->seen[0], "other,") != NULL);
    ASSERT_TRUE(strstr(st->seen[0], "tool_search,") == NULL);

    g_selector_mode = 0;
    hola_agent_run(agent, "add two numbers", NULL, NULL, &result);
    free(result); result = NULL;
    ASSERT_TRUE(strstr(st->seen[1], "tool_search,") != NULL);
    ASSERT_TRUE(strstr(st->seen[1], "calc,") != NULL);
    ASSERT_TRUE(strstr(st->seen[1], "other,") == NULL);

    g_selector_mode = 1;
    hola_agent_run(agent, "and again", NULL, NULL, &result);
    free(result); result = NULL;
    ASSERT_STREQ(st->seen[2], st->seen[1]);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(plan_text_reply_is_a_final_answer) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_plan_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_EQ(cbs.tool_starts, 0);
    ASSERT_EQ(cbs.tool_finishes, 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(plan_text_reply_on_later_turn_is_final) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 5;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_late_plan_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(queued_images_are_accepted_and_rejected_like_message_images) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    ASSERT_EQ(hola_agent_queue_image(agent, "image/png", "iVBORw0KGgo="), 0);

    ASSERT_TRUE(hola_agent_queue_image(agent, "image/svg+xml", "PHN2Zy8+") != 0);

    hola_agent_reset(agent);
    ASSERT_EQ(hola_agent_queue_image(agent, "image/png", "iVBORw0KGgo="), 0);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(image_loader_accepts_png_magic_and_rejects_text) {
    char path[] = "/tmp/hola-img-XXXXXX";
    int fd = mkstemp(path);
    ASSERT_TRUE(fd >= 0);
    static const unsigned char png[] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0x00, 0x01
    };
    ASSERT_EQ(write(fd, png, sizeof(png)), (ssize_t)sizeof(png));
    close(fd);

    char *mime = NULL, *b64 = NULL;
    char err[256];
    ASSERT_EQ(hola_image_load_file(path, &mime, &b64, err, sizeof(err)), 0);
    ASSERT_NOT_NULL(mime);
    ASSERT_NOT_NULL(b64);
    ASSERT_TRUE(strcmp(mime, "image/png") == 0);
    free(mime);
    free(b64);
    unlink(path);

    char tpath[] = "/tmp/hola-txt-XXXXXX";
    int tfd = mkstemp(tpath);
    ASSERT_TRUE(tfd >= 0);
    ASSERT_EQ(write(tfd, "hello", 5), (ssize_t)5);
    close(tfd);
    mime = NULL; b64 = NULL;
    ASSERT_TRUE(hola_image_load_file(tpath, &mime, &b64, err, sizeof(err)) != 0);
    free(mime);
    free(b64);
    unlink(tpath);
}

TEST(reset_and_interrupt) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);

    hola_agent_reset(agent);
    ASSERT_FALSE(hola_agent_was_interrupted(agent));

    hola_agent_interrupt(agent);
    ASSERT_TRUE(hola_agent_was_interrupted(agent));

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(images_are_validated_before_the_run_starts) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    hola_image_t bad = { .mime = "image/svg+xml", .data_b64 = "PHN2Zy8+" };
    char *result = NULL;
    ASSERT_EQ(hola_agent_run_with_images(agent, "look", &bad, 1, NULL, NULL, &result), -1);
    ASSERT_TRUE(result == NULL);
    ASSERT_FALSE(hola_agent_images_refused(agent));

    hola_image_t good = { .mime = "image/png", .data_b64 = "iVBORw0KGgo=" };
    ASSERT_EQ(hola_agent_run_with_images(agent, "look", &good, 1, NULL, NULL, &result), 0);
    ASSERT_NOT_NULL(result);
    free(result);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(budget_json_tracks_tokens) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    char tmpdir[] = "/tmp/hola_budget_test_XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(tmpdir));

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->project_root = strdup(tmpdir);
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_budget_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "5") != NULL);
    free(result);

    char budget_path[4096];
    snprintf(budget_path, sizeof(budget_path), "%s/.hola/budget.json", tmpdir);
    FILE *f = fopen(budget_path, "rb");
    ASSERT_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    ASSERT_NOT_NULL(buf);
    size_t rd = fread(buf, 1, sz, f);
    buf[rd] = '\0';
    fclose(f);

    cJSON *budget = cJSON_Parse(buf);
    ASSERT_NOT_NULL(budget);
    free(buf);

    cJSON *j_pt = cJSON_GetObjectItemCaseSensitive(budget, "total_prompt_tokens");
    cJSON *j_ct = cJSON_GetObjectItemCaseSensitive(budget, "total_completion_tokens");
    cJSON *j_tt = cJSON_GetObjectItemCaseSensitive(budget, "total_tokens");
    ASSERT_TRUE(cJSON_IsNumber(j_pt));
    ASSERT_TRUE(cJSON_IsNumber(j_ct));
    ASSERT_TRUE(cJSON_IsNumber(j_tt));
    ASSERT_EQ((unsigned)j_pt->valuedouble, 350u);
    ASSERT_EQ((unsigned)j_ct->valuedouble, 30u);
    ASSERT_EQ((unsigned)j_tt->valuedouble, 380u);

    cJSON *sessions = cJSON_GetObjectItemCaseSensitive(budget, "sessions");
    ASSERT_TRUE(cJSON_IsObject(sessions));
    ASSERT_TRUE(cJSON_GetArraySize(sessions) > 0);

    cJSON_Delete(budget);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);

    char cmd[4200];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", tmpdir);
    int sysret = system(cmd);
    (void)sysret;
}

typedef struct {
    int call_count;
} truncated_tool_call_mock_state_t;

static int truncated_tool_call_mock_chat(hola_provider_t *p,
                                         const char *model,
                                         const hola_message_t *messages,
                                         const cJSON *tools,
                                         float temperature,
                                         unsigned max_tokens,
                                         hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;
    truncated_tool_call_mock_state_t *st = (truncated_tool_call_mock_state_t *)p->base_url;
    if (!st) { st = calloc(1, sizeof(*st)); p->base_url = (char *)st; }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("length");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "new_batch_orders", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("Now place grid orders — buys below entry and");
    } else if (st->call_count == 1) {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"orders\":[{\"price\":\"0.52\",\"side\":\"BUY\"}]}");
        hola_tool_call_t *tc = hola_tool_call_new("call2", "new_batch_orders", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Grid placed.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int truncated_tool_call_mock_chat_stream(hola_provider_t *p,
                                                const char *model,
                                                const hola_message_t *messages,
                                                const cJSON *tools,
                                                float temperature,
                                                unsigned max_tokens,
                                                hola_response_t **out_resp,
                                                void (*on_delta)(const char*, void*),
                                                void (*on_reasoning)(const char*, void*),
                                                void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return truncated_tool_call_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_truncated_tool_call_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = truncated_tool_call_mock_chat,
        .chat_stream = truncated_tool_call_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    truncated_tool_call_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_new_batch_orders_ok(const char *name, const cJSON *args,
                                                    const char *tool_call_id, void *ud) {
    (void)name; (void)tool_call_id; (void)ud;

    if (!args || !cJSON_GetObjectItemCaseSensitive(args, "orders"))
        return hola_tool_result_new_error("Tool call invalid: missing 'orders'", 0);
    return hola_tool_result_new_success("{\"placed\":1}");
}

TEST(truncated_tool_call_is_retried_not_dispatched_empty) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *pp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"orders\":{\"type\":\"array\"}},"
        "\"required\":[\"orders\"]}");
    hola_tool_schema_t ps = { .name = "new_batch_orders", .description = "grid", .parameters = pp };
    hola_tool_registry_register(&reg, "new_batch_orders", "mcp", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN, HOLA_TOOL_RISK_HIGH, false, false, false),
        tool_new_batch_orders_ok, check_always, false, "\xF0\x9F\x93\x8A", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_truncated_tool_call_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "place the grid", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);
    ASSERT_STREQ(cbs.last_result, "{\"placed\":1}");

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(length_truncation_recovers) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_length_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a file", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_TRUE(strstr(result, "Done") != NULL);

    ASSERT_EQ(cbs.tool_starts, 0);
    ASSERT_EQ(cbs.tool_finishes, 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_invalid_mutating_tool_stops_without_dispatch) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"content\":{\"type\":\"string\"}"
        "},\"required\":[\"path\",\"content\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_file", "edit", &ws,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
                                tool_write_file_test, check_always, false, "edit", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    write_file_dispatch_count = 0;
    hola_provider_t *prov = make_invalid_tool_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "create index.html", &cb, &cbs, &result);
    ASSERT_TRUE(rc != 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "repeated invalid tool call 'write_file'") != NULL);
    ASSERT_EQ(write_file_dispatch_count, 0);
    ASSERT_EQ(cbs.tool_starts, 5);
    ASSERT_EQ(cbs.tool_finishes, 5);
    ASSERT_TRUE(strstr(cbs.last_result, "missing required parameter 'content'") != NULL);

    int invalid_tool_msgs = 0;
    for (const hola_message_t *m = hola_agent_messages(agent); m; m = m->next) {
        if (m->role == HOLA_ROLE_USER && m->content)
            ASSERT_TRUE(strstr(m->content, "previous tool call was invalid") == NULL);
        if (m->role == HOLA_ROLE_TOOL && m->content &&
            strstr(m->content, "Tool call invalid") != NULL) {
            invalid_tool_msgs++;
            ASSERT_TRUE(hola_message_tool_failed(m));
        }
    }
    ASSERT_TRUE(invalid_tool_msgs >= 1);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
    const char *tool_name;
} unknown_tool_mock_state_t;

static int unknown_tool_mock_chat(hola_provider_t *p,
                                  const char *model,
                                  const hola_message_t *messages,
                                  const cJSON *tools,
                                  float temperature,
                                  unsigned max_tokens,
                                  hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    unknown_tool_mock_state_t *st = (unknown_tool_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"path\":\"index.html\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call_bad", st->tool_name, args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("giving up");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int unknown_tool_mock_chat_stream(hola_provider_t *p,
                                         const char *model,
                                         const hola_message_t *messages,
                                         const cJSON *tools,
                                         float temperature,
                                         unsigned max_tokens,
                                         hola_response_t **out_resp,
                                         void (*on_delta)(const char*, void*),
                                         void (*on_reasoning)(const char*, void*),
                                         void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return unknown_tool_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_unknown_tool_mock_provider(const char *tool_name) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = unknown_tool_mock_chat,
        .chat_stream = unknown_tool_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    unknown_tool_mock_state_t *st = calloc(1, sizeof(*st));
    st->tool_name = tool_name;
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} plan_then_empty_mock_state_t;

static int plan_then_empty_mock_chat(hola_provider_t *p,
                                     const char *model,
                                     const hola_message_t *messages,
                                     const cJSON *tools,
                                     float temperature,
                                     unsigned max_tokens,
                                     hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    plan_then_empty_mock_state_t *st = (plan_then_empty_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_plan_write", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else if (st->call_count == 1) {

        r->finish_reason = strdup("stop");
        r->content = strdup("");
        r->reasoning = strdup("Creating disk_analyzer.py with the dashboard now.");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int plan_then_empty_mock_chat_stream(hola_provider_t *p,
                                            const char *model,
                                            const hola_message_t *messages,
                                            const cJSON *tools,
                                            float temperature,
                                            unsigned max_tokens,
                                            hola_response_t **out_resp,
                                            void (*on_delta)(const char*, void*),
                                            void (*on_reasoning)(const char*, void*),
                                            void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return plan_then_empty_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_plan_then_empty_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = plan_then_empty_mock_chat,
        .chat_stream = plan_then_empty_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    plan_then_empty_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static int suggests_command_mock_chat(hola_provider_t *p,
                                      const char *model,
                                      const hola_message_t *messages,
                                      const cJSON *tools,
                                      float temperature,
                                      unsigned max_tokens,
                                      hola_response_t **out_resp) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("```bash\n$ ls -la\n```\nRun that to list files.");
    *out_resp = r;
    return 0;
}

static int suggests_command_mock_chat_stream(hola_provider_t *p,
                                             const char *model,
                                             const hola_message_t *messages,
                                             const cJSON *tools,
                                             float temperature,
                                             unsigned max_tokens,
                                             hola_response_t **out_resp,
                                             void (*on_delta)(const char*, void*),
                                             void (*on_reasoning)(const char*, void*),
                                             void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return suggests_command_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_suggests_command_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = suggests_command_mock_chat,
        .chat_stream = suggests_command_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

typedef struct {
    int call_count;
} empty_with_reasoning_mock_state_t;

static int empty_with_reasoning_mock_chat(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    empty_with_reasoning_mock_state_t *st =
        (empty_with_reasoning_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("");

    r->reasoning = strdup("disk_analyzer.py space.html LICENSE README.md");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int empty_with_reasoning_mock_chat_stream(hola_provider_t *p,
                                                 const char *model,
                                                 const hola_message_t *messages,
                                                 const cJSON *tools,
                                                 float temperature,
                                                 unsigned max_tokens,
                                                 hola_response_t **out_resp,
                                                 void (*on_delta)(const char*, void*),
                                                 void (*on_reasoning)(const char*, void*),
                                                 void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return empty_with_reasoning_mock_chat(p, model, messages, tools, temperature,
                                          max_tokens, out_resp);
}

static hola_provider_t *make_empty_with_reasoning_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = empty_with_reasoning_mock_chat,
        .chat_stream = empty_with_reasoning_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    empty_with_reasoning_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(unknown_tool_call_suggests_real_tool) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"}"
        "},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = "read_file", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "read_file", "fs", &rs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
                                tool_calc, check_always, false, "read", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 5;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_unknown_tool_mock_provider("cat");
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "read index.html", &cb, &cbs, &result);
    (void)rc;
    ASSERT_TRUE(strstr(cbs.last_result, "Did you mean 'read_file'") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} xml_tool_mock_state_t;

static int xml_tool_mock_chat(hola_provider_t *p,
                              const char *model,
                              const hola_message_t *messages,
                              const cJSON *tools,
                              float temperature,
                              unsigned max_tokens,
                              hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    xml_tool_mock_state_t *st = (xml_tool_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("<think>Reading index.html</think>\n"
                        "<tool_call>\n"
                        "{\"name\": \"read_file\", \"arguments\": {\"path\": \"index.html\"}}\n"
                        "</tool_call>");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int xml_tool_mock_chat_stream(hola_provider_t *p,
                                     const char *model,
                                     const hola_message_t *messages,
                                     const cJSON *tools,
                                     float temperature,
                                     unsigned max_tokens,
                                     hola_response_t **out_resp,
                                     void (*on_delta)(const char*, void*),
                                     void (*on_reasoning)(const char*, void*),
                                     void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return xml_tool_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_xml_tool_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = xml_tool_mock_chat,
        .chat_stream = xml_tool_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    xml_tool_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(xml_tool_call_in_content_gets_dispatched) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"}"
        "},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = "read_file", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "read_file", "fs", &rs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
                                tool_calc, check_always, false, "read", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_XML;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_xml_tool_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "read index.html", &cb, &cbs, &result);
    (void)rc;
    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);
    ASSERT_STREQ(cbs.last_tool, "read_file");

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int xml_tool_disabled_mock_chat(hola_provider_t *p,
                                       const char *model,
                                       const hola_message_t *messages,
                                       const cJSON *tools,
                                       float temperature,
                                       unsigned max_tokens,
                                       hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    (void)p;

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("<bash>ls -la</bash>");
    *out_resp = r;
    return 0;
}

static int xml_tool_disabled_mock_chat_stream(hola_provider_t *p,
                                              const char *model,
                                              const hola_message_t *messages,
                                              const cJSON *tools,
                                              float temperature,
                                              unsigned max_tokens,
                                              hola_response_t **out_resp,
                                              void (*on_delta)(const char*, void*),
                                              void (*on_reasoning)(const char*, void*),
                                              void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return xml_tool_disabled_mock_chat(p, model, messages, tools,
                                       temperature, max_tokens, out_resp);
}

static hola_provider_t *make_xml_tool_disabled_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = xml_tool_disabled_mock_chat,
        .chat_stream = xml_tool_disabled_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

TEST(xml_tool_call_ignored_when_tools_disabled) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"command\":{\"type\":\"string\"}"
        "},\"required\":[\"command\"]}");
    hola_tool_schema_t rs = { .name = "bash", .description = "run shell", .parameters = rp };
    hola_tool_registry_register(&reg, "bash", "shell", &rs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SHELL_EXEC, HOLA_TOOL_RISK_MEDIUM, true, false, false),
                                tool_calc, check_always, false, "bash", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = false;
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_XML;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_xml_tool_disabled_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "suggest a command", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(cbs.tool_starts, 0);
    ASSERT_EQ(cbs.tool_finishes, 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int json_tool_mock_chat(hola_provider_t *p,
                               const char *model,
                               const hola_message_t *messages,
                               const cJSON *tools,
                               float temperature,
                               unsigned max_tokens,
                               hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    (void)p;

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("I will read the file now.\n"
                        "{\"name\": \"read_file\", \"arguments\": {\"path\": \"index.html\"}}");
    *out_resp = r;
    return 0;
}

static int json_tool_mock_chat_stream(hola_provider_t *p,
                                      const char *model,
                                      const hola_message_t *messages,
                                      const cJSON *tools,
                                      float temperature,
                                      unsigned max_tokens,
                                      hola_response_t **out_resp,
                                      void (*on_delta)(const char*, void*),
                                      void (*on_reasoning)(const char*, void*),
                                      void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return json_tool_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_json_tool_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = json_tool_mock_chat,
        .chat_stream = json_tool_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

TEST(json_tool_call_in_content_gets_dispatched) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"}"
        "},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = "read_file", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "read_file", "fs", &rs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
                                tool_calc, check_always, false, "read", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_JSON;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_json_tool_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "read index.html", &cb, &cbs, &result);
    (void)rc;
    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);
    ASSERT_STREQ(cbs.last_tool, "read_file");

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int qwen_tool_mock_chat(hola_provider_t *p,
                               const char *model,
                               const hola_message_t *messages,
                               const cJSON *tools,
                               float temperature,
                               unsigned max_tokens,
                               hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    (void)p;

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("<function=read_file>\n"
                        "<parameter=path>index.html</parameter>\n"
                        "</function>");
    *out_resp = r;
    return 0;
}

static int qwen_tool_mock_chat_stream(hola_provider_t *p,
                                      const char *model,
                                      const hola_message_t *messages,
                                      const cJSON *tools,
                                      float temperature,
                                      unsigned max_tokens,
                                      hola_response_t **out_resp,
                                      void (*on_delta)(const char*, void*),
                                      void (*on_reasoning)(const char*, void*),
                                      void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return qwen_tool_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_qwen_tool_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = qwen_tool_mock_chat,
        .chat_stream = qwen_tool_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

TEST(qwen_tool_call_in_content_gets_dispatched) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"}"
        "},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = "read_file", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "read_file", "fs", &rs,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
                                tool_calc, check_always, false, "read", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->tool_call_parser = HOLA_TOOL_CALL_PARSER_QWEN;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_qwen_tool_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "read index.html", &cb, &cbs, &result);
    (void)rc;
    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);
    ASSERT_STREQ(cbs.last_tool, "read_file");

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(empty_content_with_reasoning_stops_the_run) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"content\":{\"type\":\"string\"}"
        "},\"required\":[\"path\",\"content\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_file", "edit", &ws,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
                                tool_write_file_test, check_always, false, "edit", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->convergence_policy.max_convergence_nudges = 2;

    hola_provider_t *prov = make_empty_with_reasoning_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create the python program", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the model returned empty replies") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} suggest_style_mock_state_t;

static int suggest_style_mock_chat(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;

    suggest_style_mock_state_t *st = (suggest_style_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("uv init my_project");

    r->reasoning = strdup("I will create a uv project. Let me output the command.");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int suggest_style_mock_chat_stream(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp,
                                          void (*on_delta)(const char*, void*),
                                          void (*on_reasoning)(const char*, void*),
                                          void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return suggest_style_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_suggest_style_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = suggest_style_mock_chat,
        .chat_stream = suggest_style_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    suggest_style_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(tools_disabled_accepts_content_despite_plan_reasoning) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = false;
    cfg->max_turns = 3;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->convergence_policy.max_convergence_nudges = 2;

    hola_provider_t *prov = make_suggest_style_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a python uv project", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "uv init") != NULL);
    ASSERT_FALSE(strstr(result, "Task incomplete") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(plan_then_empty_stall_stops_the_run) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ps = { .name = "custom_plan_write", .description = "plan", .parameters = pp };
    hola_tool_registry_register(&reg, "custom_plan_write", "test", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PLAN_WRITE, HOLA_TOOL_RISK_LOW, true, false, false),
        tool_custom_plan_write, check_always, false, "📝", 0);
    cJSON_Delete(pp);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"content\":{\"type\":\"string\"}"
        "},\"required\":[\"path\",\"content\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_file", "edit", &ws,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
                                tool_write_file_test, check_always, false, "edit", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    cfg->convergence_policy.max_convergence_nudges = 2;

    hola_provider_t *prov = make_plan_then_empty_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a python disk analyzer", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the model returned empty replies") != NULL);
    ASSERT_FALSE(hola_agent_run_project_changed(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(invalid_followup_after_success_stops_with_the_write_kept) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"content\":{\"type\":\"string\"}"
        "},\"required\":[\"path\",\"content\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_file", "edit", &ws,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
                                tool_write_file_test, check_always, false, "edit", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    write_file_dispatch_count = 0;
    hola_provider_t *prov = make_valid_then_invalid_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "create index.html", &cb, &cbs, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: ") != NULL);
    ASSERT_EQ(write_file_dispatch_count, 1);
    ASSERT_EQ(cbs.tool_starts, 6);
    ASSERT_EQ(cbs.tool_finishes, 6);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(final_response_stops_after_tool_call) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_final_response_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_TRUE(strstr(result, "FINAL_RESPONSE") != NULL);
    ASSERT_TRUE(strstr(result, "The sum is 5.") != NULL);

    ASSERT_EQ(cbs.tool_starts, 1);
    ASSERT_EQ(cbs.tool_finishes, 1);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(final_response_with_pending_tools_stops_immediately) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}"
        "},\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs, &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false), tool_calc, check_always, false, "🧮", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;

    hola_provider_t *prov = make_final_response_with_tools_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "what is 2+3?", &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_TRUE(strstr(result, "FINAL_RESPONSE") != NULL);

    ASSERT_EQ(cbs.tool_starts, 0);
    ASSERT_EQ(cbs.tool_finishes, 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(max_turns_after_success_stops_at_the_limit) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"path\":{\"type\":\"string\"},"
        "\"content\":{\"type\":\"string\"}"
        "},\"required\":[\"path\",\"content\"]}");
    hola_tool_schema_t ws = { .name = "write_file", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_file", "edit", &ws,
                                &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
                                tool_write_file_test, check_always, false, "edit", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    write_file_dispatch_count = 0;
    hola_provider_t *prov = make_valid_then_invalid_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create index.html", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);
    ASSERT_EQ(write_file_dispatch_count, 1);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} advisory_mock_state_t;

static int advisory_mock_chat(hola_provider_t *p,
                              const char *model,
                              const hola_message_t *messages,
                              const cJSON *tools,
                              float temperature,
                              unsigned max_tokens,
                              hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    advisory_mock_state_t *st = (advisory_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_reader", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Here is the review: no major risks.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int advisory_mock_chat_stream(hola_provider_t *p,
                                     const char *model,
                                     const hola_message_t *messages,
                                     const cJSON *tools,
                                     float temperature,
                                     unsigned max_tokens,
                                     hola_response_t **out_resp,
                                     void (*on_delta)(const char*, void*),
                                     void (*on_reasoning)(const char*, void*),
                                     void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return advisory_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_advisory_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = advisory_mock_chat,
        .chat_stream = advisory_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    advisory_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} project_write_mock_state_t;

static int project_write_mock_chat(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    project_write_mock_state_t *st = (project_write_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_project_write", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int project_write_mock_chat_stream(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp,
                                          void (*on_delta)(const char*, void*),
                                          void (*on_reasoning)(const char*, void*),
                                          void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return project_write_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_project_write_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = project_write_mock_chat,
        .chat_stream = project_write_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    project_write_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} plan_write_mock_state_t;

static int plan_write_mock_chat(hola_provider_t *p,
                                const char *model,
                                const hola_message_t *messages,
                                const cJSON *tools,
                                float temperature,
                                unsigned max_tokens,
                                hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    plan_write_mock_state_t *st = (plan_write_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_plan_write", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Plan is ready.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int plan_write_mock_chat_stream(hola_provider_t *p,
                                       const char *model,
                                       const hola_message_t *messages,
                                       const cJSON *tools,
                                       float temperature,
                                       unsigned max_tokens,
                                       hola_response_t **out_resp,
                                       void (*on_delta)(const char*, void*),
                                       void (*on_reasoning)(const char*, void*),
                                       void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return plan_write_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_plan_write_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = plan_write_mock_chat,
        .chat_stream = plan_write_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    plan_write_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} skill_write_mock_state_t;

static int skill_write_mock_chat(hola_provider_t *p,
                                 const char *model,
                                 const hola_message_t *messages,
                                 const cJSON *tools,
                                 float temperature,
                                 unsigned max_tokens,
                                 hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    skill_write_mock_state_t *st = (skill_write_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_skill_write", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Skill saved.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int skill_write_mock_chat_stream(hola_provider_t *p,
                                        const char *model,
                                        const hola_message_t *messages,
                                        const cJSON *tools,
                                        float temperature,
                                        unsigned max_tokens,
                                        hola_response_t **out_resp,
                                        void (*on_delta)(const char*, void*),
                                        void (*on_reasoning)(const char*, void*),
                                        void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return skill_write_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_skill_write_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = skill_write_mock_chat,
        .chat_stream = skill_write_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    skill_write_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} external_write_mock_state_t;

static int external_write_mock_chat(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    external_write_mock_state_t *st = (external_write_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_external_write", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("External action completed.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int external_write_mock_chat_stream(hola_provider_t *p,
                                           const char *model,
                                           const hola_message_t *messages,
                                           const cJSON *tools,
                                           float temperature,
                                           unsigned max_tokens,
                                           hola_response_t **out_resp,
                                           void (*on_delta)(const char*, void*),
                                           void (*on_reasoning)(const char*, void*),
                                           void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return external_write_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_external_write_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = external_write_mock_chat,
        .chat_stream = external_write_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    external_write_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} external_write_fail_mock_state_t;

static int external_write_fail_mock_chat(hola_provider_t *p,
                                         const char *model,
                                         const hola_message_t *messages,
                                         const cJSON *tools,
                                         float temperature,
                                         unsigned max_tokens,
                                         hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    external_write_fail_mock_state_t *st = (external_write_fail_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("tool_calls");
    cJSON *args = cJSON_Parse("{}");
    hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_external_write_fail", args);
    cJSON_Delete(args);
    r->tools = tc;
    r->content = strdup("");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int external_write_fail_mock_chat_stream(hola_provider_t *p,
                                                const char *model,
                                                const hola_message_t *messages,
                                                const cJSON *tools,
                                                float temperature,
                                                unsigned max_tokens,
                                                hola_response_t **out_resp,
                                                void (*on_delta)(const char*, void*),
                                                void (*on_reasoning)(const char*, void*),
                                                void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return external_write_fail_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_external_write_fail_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = external_write_fail_mock_chat,
        .chat_stream = external_write_fail_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    external_write_fail_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    int call_count;
} readonly_loop_mock_state_t;

static int readonly_loop_mock_chat(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    readonly_loop_mock_state_t *st = (readonly_loop_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count < 8) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        hola_tool_call_t *tc = hola_tool_call_new("call1", "custom_reader", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Final answer after exploration.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int readonly_loop_mock_chat_stream(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp,
                                          void (*on_delta)(const char*, void*),
                                          void (*on_reasoning)(const char*, void*),
                                          void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return readonly_loop_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_readonly_loop_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = readonly_loop_mock_chat,
        .chat_stream = readonly_loop_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    readonly_loop_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(session_search_registers_with_read_metadata) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->skip_context_files = true;

    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);

    const hola_tool_entry_t *e = hola_tool_registry_lookup(&reg, "session_search");
    ASSERT_NOT_NULL(e);
    ASSERT_EQ(e->metadata.effect, HOLA_TOOL_EFFECT_READ);
    ASSERT_FALSE(e->metadata.counts_as_progress);
    ASSERT_FALSE(e->metadata.counts_as_completion);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
}

TEST(session_search_defaults_to_current_session) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->skip_context_files = true;

    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);

    hola_provider_t *prov = make_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);
    const char *current_id = hola_agent_session_id(agent);
    ASSERT_NOT_NULL(current_id);

    hola_session_db_create_session(db, "sess-other", "cli", "mock-model", NULL);
    hola_message_t *other = hola_message_new(HOLA_ROLE_USER, "needle unrelated old deployment task");
    hola_message_t *current = hola_message_new(HOLA_ROLE_USER, "needle current store page task");
    ASSERT_EQ(hola_session_db_append_message(db, "sess-other", other), 0);
    ASSERT_EQ(hola_session_db_append_message(db, current_id, current), 0);
    hola_message_free(other);
    hola_message_free(current);

    cJSON *args = cJSON_Parse("{\"query\":\"needle\",\"limit\":10}");
    char *err = NULL;
    hola_tool_result_t *res = hola_tool_registry_dispatch(&reg, "session_search", args, "t1", agent, &err);
    ASSERT_NOT_NULL(res);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(res->content, "current store page task") != NULL);
    ASSERT_TRUE(strstr(res->content, "unrelated old deployment task") == NULL);
    hola_tool_result_free(res);
    cJSON_Delete(args);

    args = cJSON_Parse("{\"query\":\"needle\",\"scope\":\"all\",\"limit\":10}");
    res = hola_tool_registry_dispatch(&reg, "session_search", args, "t1", agent, &err);
    ASSERT_NOT_NULL(res);
    ASSERT_NULL(err);
    ASSERT_TRUE(strstr(res->content, "current store page task") != NULL);
    ASSERT_TRUE(strstr(res->content, "unrelated old deployment task") != NULL);
    hola_tool_result_free(res);
    cJSON_Delete(args);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
}

TEST(session_list_recent_reports_message_count) {
    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);

    ASSERT_EQ(hola_session_db_create_session(db, "sess-count", "cli", "mock-model", NULL), 0);
    hola_message_t *m1 = hola_message_new(HOLA_ROLE_USER, "first message");
    hola_message_t *m2 = hola_message_new(HOLA_ROLE_ASSISTANT, "second message");
    ASSERT_EQ(hola_session_db_append_message(db, "sess-count", m1), 0);
    ASSERT_EQ(hola_session_db_append_message(db, "sess-count", m2), 0);
    hola_message_free(m1);
    hola_message_free(m2);

    char *json = hola_session_db_list_recent(db, 5);
    ASSERT_NOT_NULL(json);
    cJSON *arr = cJSON_Parse(json);
    free(json);
    ASSERT_TRUE(cJSON_IsArray(arr));
    cJSON *first = cJSON_GetArrayItem(arr, 0);
    ASSERT_NOT_NULL(first);
    cJSON *count = cJSON_GetObjectItemCaseSensitive(first, "message_count");
    ASSERT_TRUE(cJSON_IsNumber(count));
    ASSERT_EQ(count->valueint, 2);
    cJSON_Delete(arr);

    hola_session_db_close(db);
}

TEST(read_only_advisory_final_answer_succeeds) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t rs = { .name = "custom_reader", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "custom_reader", "test", &rs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_custom_reader, check_always, false, "📖", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_advisory_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "review this repo and tell me risks", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "review") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(custom_project_write_then_turn_limit_stops) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ws = { .name = "custom_project_write", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "custom_project_write", "test", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        tool_custom_project_write, check_always, false, "✏️", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_project_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "make a project change", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(plan_write_does_not_count_as_project_edit) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ps = { .name = "custom_plan_write", .description = "plan", .parameters = pp };
    hola_tool_registry_register(&reg, "custom_plan_write", "test", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PLAN_WRITE, HOLA_TOOL_RISK_LOW, true, false, false),
        tool_custom_plan_write, check_always, false, "📝", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_plan_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a plan", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Plan is ready") != NULL);
    ASSERT_TRUE(strstr(result, "successful project changes") == NULL);
    ASSERT_TRUE(strstr(result, "successful edits") == NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(skill_write_then_turn_limit_stops) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *sp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ss = { .name = "custom_skill_write", .description = "skill", .parameters = sp };
    hola_tool_registry_register(&reg, "custom_skill_write", "test", &ss,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SKILL_WRITE, HOLA_TOOL_RISK_LOW, true, true, false),
        tool_custom_skill_write, check_always, false, "🧠", 0);
    cJSON_Delete(sp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->acceptable_completion_effects = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_SKILL_WRITE);
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_skill_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "save this workflow as a skill", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);
    ASSERT_TRUE(strstr(result, "successful edits") == NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(skill_write_does_not_complete_project_task) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *sp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ss = { .name = "custom_skill_write", .description = "skill", .parameters = sp };
    hola_tool_registry_register(&reg, "custom_skill_write", "test", &ss,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SKILL_WRITE, HOLA_TOOL_RISK_LOW, true, true, false),
        tool_custom_skill_write, check_always, false, "🧠", 0);
    cJSON_Delete(sp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_skill_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "fix the bug in the repo", NULL, NULL, &result);
    ASSERT_TRUE(rc != 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);

    ASSERT_TRUE(hola_agent_run_made_progress(agent));
    ASSERT_FALSE(hola_agent_run_completed_action(agent));
    ASSERT_FALSE(hola_agent_run_project_changed(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(external_write_does_not_complete_project_task) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *ep = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t es = { .name = "custom_external_write", .description = "external", .parameters = ep };
    hola_tool_registry_register(&reg, "custom_external_write", "test", &es,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
        tool_custom_external_write, check_always, false, "🌐", 0);
    cJSON_Delete(ep);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_external_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "fix the bug in the repo", NULL, NULL, &result);
    ASSERT_TRUE(rc != 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);

    ASSERT_TRUE(hola_agent_run_made_progress(agent));
    ASSERT_FALSE(hola_agent_run_completed_action(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(external_write_then_turn_limit_keeps_completed_action) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *ep = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t es = { .name = "custom_external_write", .description = "external", .parameters = ep };
    hola_tool_registry_register(&reg, "custom_external_write", "test", &es,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, false),
        tool_custom_external_write, check_always, false, "🌐", 0);
    cJSON_Delete(ep);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->acceptable_completion_effects = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_EXTERNAL_WRITE);
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_external_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a GitHub issue via MCP", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);

    ASSERT_TRUE(hola_agent_run_completed_action(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(failed_external_write_does_not_count_as_completion) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *ep = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t es = { .name = "custom_external_write_fail", .description = "external", .parameters = ep };
    hola_tool_registry_register(&reg, "custom_external_write_fail", "test", &es,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE, HOLA_TOOL_RISK_HIGH, true, true, false),
        tool_custom_external_write_fail, check_always, false, "🌐", 0);
    cJSON_Delete(ep);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->acceptable_completion_effects = HOLA_EFFECT_MASK(HOLA_TOOL_EFFECT_EXTERNAL_WRITE);
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_external_write_fail_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "create a GitHub issue via MCP", NULL, NULL, &result);
    ASSERT_TRUE(rc != 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the turn limit") != NULL);

    ASSERT_FALSE(hola_agent_run_made_progress(agent));
    ASSERT_FALSE(hola_agent_run_completed_action(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(requires_verification_is_propagated_to_run_result) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ws = { .name = "custom_project_write", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "custom_project_write", "test", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        tool_custom_project_write, check_always, false, "✏️", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 1;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_project_write_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "make a project change", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_TRUE(hola_agent_run_verification_required(agent));
    ASSERT_TRUE(hola_agent_run_project_changed(agent));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_read_only_triggers_generic_nudge) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *rp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t rs = { .name = "custom_reader", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "custom_reader", "test", &rs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_custom_reader, check_always, false, "📖", 0);
    cJSON_Delete(rp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_session_db_t *db = hola_session_db_open(":memory:");
    ASSERT_NOT_NULL(db);

    hola_provider_t *prov = make_readonly_loop_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "explore and then answer", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Final answer after exploration") != NULL);

    hola_message_t *msgs = hola_session_db_load_messages(db,
                                                          hola_agent_session_id(agent),
                                                          false);
    ASSERT_NOT_NULL(msgs);
    bool found_nudge = false;
    for (hola_message_t *m = msgs; m; m = m->next) {
        if (m->role == HOLA_ROLE_USER && m->content) {
            if (strstr(m->content, "repeating recent read-only") ||
                strstr(m->content, "without gaining new evidence")) {
                found_nudge = true;
                ASSERT_TRUE(strstr(m->content, "write_file") == NULL);
                ASSERT_TRUE(strstr(m->content, "edit_file") == NULL);
                ASSERT_TRUE(strstr(m->content, "search_replace") == NULL);
            }
        }
    }
    ASSERT_FALSE(found_nudge);
    hola_message_chain_free(msgs);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
}

TEST(suggested_command_without_fake_output_is_accepted) {

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 5;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;

    hola_provider_t *prov = make_suggests_command_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "how do I list files?", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "ls -la") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} spin_mock_state_t;

static int spin_mock_chat(hola_provider_t *p,
                          const char *model,
                          const hola_message_t *messages,
                          const cJSON *tools,
                          float temperature,
                          unsigned max_tokens,
                          hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    spin_mock_state_t *st = (spin_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("tool_calls");
    cJSON *args = cJSON_Parse("{\"symbol\":\"LTCUSDT\"}");
    hola_tool_call_t *tc = hola_tool_call_new("call", "check_price", args);
    cJSON_Delete(args);
    r->tools = tc;
    r->content = strdup("Checking price, waiting for the grid to fill...");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int spin_mock_chat_stream(hola_provider_t *p,
                                 const char *model,
                                 const hola_message_t *messages,
                                 const cJSON *tools,
                                 float temperature,
                                 unsigned max_tokens,
                                 hola_response_t **out_resp,
                                 void (*on_delta)(const char*, void*),
                                 void (*on_reasoning)(const char*, void*),
                                 void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return spin_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_spin_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = spin_mock_chat,
        .chat_stream = spin_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    spin_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_check_price(const char *name, const cJSON *args,
                                            const char *tool_call_id, void *ud) {
    (void)name; (void)args; (void)tool_call_id; (void)ud;

    return hola_tool_result_new_success("{\"price\":\"71.98\"}");
}

typedef struct {
    int call_count;
} confirm_mock_state_t;

static int confirm_mock_chat(hola_provider_t *p,
                             const char *model,
                             const hola_message_t *messages,
                             const cJSON *tools,
                             float temperature,
                             unsigned max_tokens,
                             hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    confirm_mock_state_t *st = (confirm_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count == 0) {

        r->finish_reason = strdup("stop");
        r->content = strdup(
            "## Next Move\n"
            "1. Convert $201 USDC to USDT\n"
            "2. Then start trading with the full ~$267 USDT\n\n"
            "Want me to convert the USDC to USDT and start trading? "
            "Say \"start trading\" and I'll execute.");
    } else {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"asset\":\"USDC\",\"amount\":\"201\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call", "wallet_transfer", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("Starting now.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int confirm_mock_chat_stream(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp,
                                    void (*on_delta)(const char*, void*),
                                    void (*on_reasoning)(const char*, void*),
                                    void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return confirm_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_confirm_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = confirm_mock_chat,
        .chat_stream = confirm_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    confirm_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

TEST(confirmation_question_is_final_not_nudged_past) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *wp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"asset\":{\"type\":\"string\"},\"amount\":{\"type\":\"string\"}},"
        "\"required\":[]}");
    hola_tool_schema_t ws = { .name = "wallet_transfer", .description = "transfer", .parameters = wp };
    hola_tool_registry_register(&reg, "wallet_transfer", "mcp", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_EXTERNAL_WRITE, HOLA_TOOL_RISK_HIGH, true, true, false),
        tool_check_price, check_always, false, "\xF0\x9F\x92\xB8", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;

    hola_provider_t *prov = make_confirm_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "check my account and get it ready to trade",
                            &cb, &cbs, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);

    ASSERT_TRUE(strstr(result, "Want me to convert") != NULL);

    ASSERT_EQ(cbs.tool_starts, 0);
    confirm_mock_state_t *st = (confirm_mock_state_t *)prov->base_url;
    ASSERT_EQ(st->call_count, 1);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} monitor_idle_mock_state_t;

static int monitor_idle_mock_chat(hola_provider_t *p,
                                  const char *model,
                                  const hola_message_t *messages,
                                  const cJSON *tools,
                                  float temperature,
                                  unsigned max_tokens,
                                  hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;

    monitor_idle_mock_state_t *st = (monitor_idle_mock_state_t *)p->base_url;
    if (!st) {
        st = calloc(1, sizeof(*st));
        p->base_url = (char *)st;
    }

    hola_response_t *r = hola_response_new();
    if (st->call_count < 2) {

        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"symbol\":\"SAGAUSDT\"}");
        hola_tool_call_t *tc = hola_tool_call_new("call", "check_price", args);
        cJSON_Delete(args);
        r->tools = tc;
        r->content = strdup("Checking SAGA price.");
    } else {

        r->finish_reason = strdup("stop");
        r->content = strdup(
            "Prices are stable and no grid needs restocking right now. "
            "I'll check again shortly.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int monitor_idle_mock_chat_stream(hola_provider_t *p,
                                         const char *model,
                                         const hola_message_t *messages,
                                         const cJSON *tools,
                                         float temperature,
                                         unsigned max_tokens,
                                         hola_response_t **out_resp,
                                         void (*on_delta)(const char*, void*),
                                         void (*on_reasoning)(const char*, void*),
                                         void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return monitor_idle_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_monitor_idle_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = monitor_idle_mock_chat,
        .chat_stream = monitor_idle_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    monitor_idle_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_check_price_idle(const char *name, const cJSON *args,
                                                 const char *tool_call_id, void *ud) {
    (void)name; (void)args; (void)tool_call_id; (void)ud;
    return hola_tool_result_new_success("{\"price\":\"0.0655\"}");
}

static void register_check_price_tool(hola_tool_registry_t *reg) {
    cJSON *pp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\"}},"
        "\"required\":[\"symbol\"]}");
    hola_tool_schema_t ps = { .name = "check_price", .description = "price", .parameters = pp };
    hola_tool_registry_register(reg, "check_price", "mcp", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_check_price_idle, check_always, false, "\xF0\x9F\x94\x8C", 0);
    cJSON_Delete(pp);
}

TEST(monitor_idle_cycle_is_accepted_as_an_answer) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_check_price_tool(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->convergence_policy.max_convergence_nudges = 2;

    hola_provider_t *prov = make_monitor_idle_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "monitor the grid", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "no grid needs restocking") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(monitor_idle_cycle_is_accepted_when_not_required) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    register_check_price_tool(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.require_completing_action = false;

    hola_provider_t *prov = make_monitor_idle_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "monitor the grid", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Task incomplete") == NULL);
    ASSERT_TRUE(strstr(result, "no grid needs restocking") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int empty_forever_mock_chat(hola_provider_t *p,
                                   const char *model,
                                   const hola_message_t *messages,
                                   const cJSON *tools,
                                   float temperature,
                                   unsigned max_tokens,
                                   hola_response_t **out_resp) {
    (void)p; (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("");
    *out_resp = r;
    return 0;
}

static int empty_forever_mock_chat_stream(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp,
                                          void (*on_delta)(const char*, void*),
                                          void (*on_reasoning)(const char*, void*),
                                          void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return empty_forever_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_empty_forever_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = empty_forever_mock_chat,
        .chat_stream = empty_forever_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(int));
    return prov;
}

TEST(require_completing_action_still_rejects_truly_empty_output) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.require_completing_action = false;

    hola_provider_t *prov = make_empty_forever_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "monitor the grid", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "Stopped: the model returned empty replies") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct {
    int call_count;
} rejected_order_mock_state_t;

static int rejected_order_mock_chat(hola_provider_t *p,
                                    const char *model,
                                    const hola_message_t *messages,
                                    const cJSON *tools,
                                    float temperature,
                                    unsigned max_tokens,
                                    hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens; (void)messages;
    rejected_order_mock_state_t *st = (rejected_order_mock_state_t *)p->base_url;
    if (!st) { st = calloc(1, sizeof(*st)); p->base_url = (char *)st; }

    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("tool_calls");
    cJSON *args = cJSON_Parse("{\"symbol\":\"NEARUSDT\",\"price\":\"4.41\"}");
    hola_tool_call_t *tc = hola_tool_call_new("call", "new_order", args);
    cJSON_Delete(args);
    r->tools = tc;
    r->content = strdup("Placing the buy order.");
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int rejected_order_mock_chat_stream(hola_provider_t *p,
                                           const char *model,
                                           const hola_message_t *messages,
                                           const cJSON *tools,
                                           float temperature,
                                           unsigned max_tokens,
                                           hola_response_t **out_resp,
                                           void (*on_delta)(const char*, void*),
                                           void (*on_reasoning)(const char*, void*),
                                           void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return rejected_order_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_rejected_order_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = rejected_order_mock_chat,
        .chat_stream = rejected_order_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    rejected_order_mock_state_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *tool_new_order_rejected(const char *name, const cJSON *args,
                                                   const char *tool_call_id, void *ud) {
    (void)name; (void)args; (void)tool_call_id; (void)ud;

    return hola_tool_result_new_success(
        "{\"content\":[{\"text\":\"{\\\"error\\\":\\\"BinanceAPIError\\\","
        "\\\"message\\\":\\\"Binance HTTP 400: Margin is insufficient.\\\"}\","
        "\"type\":\"text\"}],\"isError\":false}");
}

TEST(wrapped_mcp_error_is_caught_by_repeat_call_guard) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *pp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\"},"
        "\"price\":{\"type\":\"string\"}},\"required\":[]}");
    hola_tool_schema_t ps = { .name = "new_order", .description = "order", .parameters = pp };
    hola_tool_registry_register(&reg, "new_order", "mcp", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN, HOLA_TOOL_RISK_HIGH, false, false, false),
        tool_new_order_rejected, check_always, false, "\xF0\x9F\x92\xB8", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;

    hola_provider_t *prov = make_rejected_order_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "place the order", NULL, NULL, &result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "repeated identical failing tool call") != NULL);

    rejected_order_mock_state_t *st = (rejected_order_mock_state_t *)prov->base_url;

    ASSERT_TRUE(st->call_count < 10);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(unannotated_tool_spin_is_detected_not_run_to_max_turns) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);

    cJSON *pp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{\"symbol\":{\"type\":\"string\"}},"
        "\"required\":[\"symbol\"]}");
    hola_tool_schema_t ps = { .name = "check_price", .description = "price", .parameters = pp };

    hola_tool_registry_register(&reg, "check_price", "mcp", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_UNKNOWN, HOLA_TOOL_RISK_MEDIUM, false, false, false),
        tool_check_price, check_always, false, "\xF0\x9F\x94\x8C", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 50;
    cfg->max_tokens = 256;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_STRICT;
    cfg->convergence_policy.max_convergence_nudges = 2;
    cfg->convergence_policy.max_consecutive_readonly_turns = 3;

    hola_provider_t *prov = make_spin_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = {
        .on_tool_start = cb_tool_start,
        .on_tool_finish = cb_tool_finish,
    };

    char *result = NULL;
    int rc = hola_agent_run(agent, "get $10/hour trading me a profit", &cb, &cbs, &result);

    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_NOT_NULL(result);

    ASSERT_TRUE(strstr(result, "Stopped: ") != NULL);
    ASSERT_TRUE(strstr(result, "new evidence") != NULL ||
                strstr(result, "non-novel") != NULL ||
                strstr(result, "returned the same result") != NULL);

    ASSERT_TRUE(cbs.tool_starts <= 8);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static int compression_outcome_mock_chat(hola_provider_t *p,
                                        const char *model,
                                        const hola_message_t *messages,
                                        const cJSON *tools,
                                        float temperature,
                                        unsigned max_tokens,
                                        hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    mock_state_t *st = (mock_state_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (messages && messages->content &&
        strstr(messages->content, "You are a summarizer.")) {
        const char *input = messages->next->content;
        ASSERT_TRUE(strlen(input) < 65536);
        ASSERT_NOT_NULL(strstr(input, "-> write_file("));
        ASSERT_NOT_NULL(strstr(input, "/tmp/a1-gate.txt"));
        ASSERT_NOT_NULL(strstr(input, "Files created or changed"));
        ASSERT_NOT_NULL(strstr(input, "exit: 137"));
        ASSERT_NOT_NULL(strstr(input, "timed out after 30000ms"));
        ASSERT_NOT_NULL(strstr(input, "exit: 0"));
        ASSERT_NOT_NULL(strstr(input, "All tests passed."));
        ASSERT_NOT_NULL(strstr(input, "No failing tests remain."));
        r->content = strdup("The initial command timed out; the rerun passed all tests.");
        st->call_count++;
    } else {
        ASSERT_EQ(st->call_count, 1);
        r->content = strdup("The full test suite passed; no code changes were necessary.");
    }
    r->finish_reason = strdup("stop");
    *out_resp = r;
    return 0;
}

static int compression_outcome_mock_stream(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp,
                                          void (*on_delta)(const char *, void *),
                                          void (*on_reasoning)(const char *, void *),
                                          void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return compression_outcome_mock_chat(p, model, messages, tools,
                                         temperature, max_tokens, out_resp);
}

TEST(compression_preserves_late_outcomes_after_large_logs) {

    setenv("HOLA_CONTEXT_SEARCH", "0", 1);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = false;
    cfg->compression_threshold_percent = 0.0f;
    cfg->compression_minimum_tokens = 1;
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_mock_provider();
    hola_provider_vtable_t vt = *prov->vt;
    vt.chat = compression_outcome_mock_chat;
    vt.chat_stream = compression_outcome_mock_stream;
    prov->vt = &vt;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    hola_message_t *tail = (hola_message_t *)hola_agent_messages(agent);
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "Run tests."));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "Starting tests."));
    hola_message_t *wrote = hola_message_new(HOLA_ROLE_ASSISTANT, "Saving the inventory.");
    cJSON *wrote_args = cJSON_Parse("{\"path\":\"/tmp/a1-gate.txt\",\"content\":\"definitive list\"}");
    wrote->tool_calls = hola_tool_call_new("call-1", "write_file", wrote_args);
    cJSON_Delete(wrote_args);
    tail = hola_message_chain_append(tail, wrote);
    char *log = malloc(20000);
    ASSERT_NOT_NULL(log);
    memset(log, 'x', 19999);
    log[19999] = '\0';
    memcpy(log, "exit: 137\n", strlen("exit: 137\n"));
    strcpy(log + 19900, "timed out after 30000ms");
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, log));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "Retrying tests."));
    memcpy(log, "exit: 0\n", strlen("exit: 0\n"));
    strcpy(log + 19900, "All tests passed.");
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, log));
    free(log);
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "No failing tests remain."));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "Working tree clean."));
    hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "Ready to report."));

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Report the results.", NULL, NULL, &result), 0);
    ASSERT_EQ(((mock_state_t *)prov->base_url)->call_count, 1);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_CONTEXT_SEARCH");
}

typedef struct {
    int call_count;
    bool saw_previous_user;
    bool saw_previous_assistant;
    bool saw_current_user;
    bool saw_old_noise;
} continuation_context_mock_state_t;

static int continuation_context_mock_chat(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    continuation_context_mock_state_t *st =
        (continuation_context_mock_state_t *)p->base_url;
    for (const hola_message_t *m = messages; m; m = m->next) {
        const char *c = m->content ? m->content : "";
        if (strstr(c, "copy profiles from remote 192.168.1.5"))
            st->saw_previous_user = true;
        if (strstr(c, "Merge both sets into one combined profile file"))
            st->saw_previous_assistant = true;
        if (strcmp(c, "merge it") == 0)
            st->saw_current_user = true;
        if (strstr(c, "OLD_CONTEXT_NOISE"))
            st->saw_old_noise = true;
    }
    st->call_count++;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("Merged the local and remote profile sets.");
    *out_resp = r;
    return 0;
}

static int continuation_context_mock_stream(hola_provider_t *p,
                                            const char *model,
                                            const hola_message_t *messages,
                                            const cJSON *tools,
                                            float temperature,
                                            unsigned max_tokens,
                                            hola_response_t **out_resp,
                                            void (*on_delta)(const char*, void*),
                                            void (*on_reasoning)(const char*, void*),
                                            void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return continuation_context_mock_chat(p, model, messages, tools,
                                          temperature, max_tokens, out_resp);
}

static hola_provider_t *make_continuation_context_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = continuation_context_mock_chat,
        .chat_stream = continuation_context_mock_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(continuation_context_mock_state_t));
    return prov;
}

TEST(short_continuation_keeps_immediate_exchange_hot) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");

    char root[] = "/tmp/hola-continuation-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = false;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_continuation_context_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    hola_message_t *tail = (hola_message_t *)hola_agent_messages(agent);
    char *noise = malloc(12000);
    ASSERT_NOT_NULL(noise);
    strcpy(noise, "OLD_CONTEXT_NOISE ");
    size_t prefix = strlen(noise);
    memset(noise + prefix, 'x', 11980 - prefix);
    noise[11980] = '\0';
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_USER, noise));
    free(noise);
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_ASSISTANT, "Old unrelated response."));
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_USER,
            "copy profiles from remote 192.168.1.5 and compare them with local"));
    hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_ASSISTANT,
            "Got it. Want me to: 1. Merge both sets into one combined profile file? "
            "2. Overwrite remote with the newer local version?"));

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "merge it", NULL, NULL, &result), 0);
    ASSERT_NOT_NULL(result);

    continuation_context_mock_state_t *st =
        (continuation_context_mock_state_t *)prov->base_url;
    ASSERT_EQ(st->call_count, 1);
    ASSERT_TRUE(st->saw_previous_user);
    ASSERT_TRUE(st->saw_previous_assistant);
    ASSERT_TRUE(st->saw_current_user);
    ASSERT_FALSE(st->saw_old_noise);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);

    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
}

typedef struct {
    int calls, reads, wrote, ids;
    const char *paths[3];
    const char *marks[3];
    const char *tool;
} reread_loop_state_t;

static hola_tool_result_t *tool_reread_read(const char *name, const cJSON *args,
                                            const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(args, "path");
    FILE *f = (p && cJSON_IsString(p)) ? fopen(p->valuestring, "rb") : NULL;
    if (!f) return hola_tool_result_new_error("no such file", 0);
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return hola_tool_result_new_success(buf);
}

static int reread_loop_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                            const cJSON *tools, float temperature, unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    reread_loop_state_t *st = (reread_loop_state_t *)p->base_url;
    bool seen[3] = {false, false, false};
    for (const hola_message_t *m = messages; m; m = m->next)
        if (m->role == HOLA_ROLE_TOOL && m->content)
            for (int i = 0; i < 3; i++)
                if (strstr(m->content, st->marks[i])) seen[i] = true;
    st->calls++;
    hola_response_t *r = hola_response_new();
    if (st->wrote) {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
        *out_resp = r;
        return 0;
    }
    char id[32];
    snprintf(id, sizeof(id), "call%d", ++st->ids);
    hola_tool_call_t *tc;
    if (seen[0] && seen[1] && seen[2]) {
        cJSON *args = cJSON_CreateObject();
        tc = hola_tool_call_new(id, "custom_project_write", args);
        cJSON_Delete(args);
        st->wrote = 1;
    } else {
        int want = !seen[0] ? 0 : !seen[1] ? 1 : 2;
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "path", st->paths[want]);
        tc = hola_tool_call_new(id, st->tool, args);
        cJSON_Delete(args);
        st->reads++;
    }
    r->tools = tc;
    r->finish_reason = strdup("tool_calls");
    *out_resp = r;
    return 0;
}

static int reread_loop_stream(hola_provider_t *p, const char *model, const hola_message_t *messages,
                              const cJSON *tools, float temperature, unsigned max_tokens,
                              hola_response_t **out_resp, void (*on_delta)(const char*, void*),
                              void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return reread_loop_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void run_reread_loop(int working_set_tokens, const char *read_tool, reread_loop_state_t *out) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char tok[16];
    snprintf(tok, sizeof(tok), "%d", working_set_tokens);
    setenv("HOLA_WORKING_SET_TOKENS", tok, 1);

    char root[] = "/tmp/hola-reread-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    static const char *marks[3] = {"MARK_ALPHA", "MARK_BRAVO", "MARK_CHARLIE"};
    static char paths[3][128];
    for (int i = 0; i < 3; i++) {
        snprintf(paths[i], sizeof(paths[i]), "%s/file%d.txt", root, i);
        FILE *f = fopen(paths[i], "wb");
        ASSERT_NOT_NULL(f);
        fprintf(f, "%s ", marks[i]);
        for (int k = 0; k < 2400; k++) fputc('x', f);
        fclose(f);
    }

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *rp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = (char *)read_tool, .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, read_tool, "fs", &rs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_reread_read, check_always, false, "r", 0);
    cJSON_Delete(rp);
    cJSON *wp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t ws = { .name = "custom_project_write", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "custom_project_write", "test", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        tool_custom_project_write, check_always, false, "w", 0);
    cJSON_Delete(wp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->max_turns = 14;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = reread_loop_chat, .chat_stream = reread_loop_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    reread_loop_state_t *st = calloc(1, sizeof(*st));
    st->tool = read_tool;
    for (int i = 0; i < 3; i++) { st->paths[i] = paths[i]; st->marks[i] = marks[i]; }
    prov->base_url = (char *)st;

    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;
    hola_agent_run(agent, "read the three files then make the change", NULL, NULL, &result);
    *out = *st;
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);

    char path[1024];
    for (int i = 0; i < 3; i++) unlink(paths[i]);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
    unsetenv("HOLA_WORKING_SET_TOKENS");
}

typedef struct {
    int calls, framed, trail, unavailable_tools, advertised_plan;
    unsigned max_frame;
    char root[64];
} frame_probe_t;

static int frame_probe_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                            const cJSON *tools, float temperature, unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)temperature; (void)max_tokens;
    frame_probe_t *st = (frame_probe_t *)p->base_url;
    st->calls++;
    int in_this_request = 0;
    for (const hola_message_t *m = messages; m; m = m->next) {
        if (m->content && strncmp(m->content, "\xc2\xa7state", 7) == 0) {
            in_this_request++;
            if (strstr(m->content, "did:")) st->trail = 1;
            const char *listed = strstr(m->content, "tools:");
            const char *names[] = { "create_plan", "next_task", "mark_task_done",
                                    "delegate", "context_search", "context_get", NULL };
            for (int i = 0; listed && names[i]; i++) {
                if (!strstr(listed, names[i])) continue;
                if (!strcmp(names[i], "create_plan")) st->advertised_plan++;
                bool present = false;
                const cJSON *item;
                cJSON_ArrayForEach(item, tools) {
                    const cJSON *fn = cJSON_GetObjectItemCaseSensitive(item, "function");
                    const cJSON *name = cJSON_GetObjectItemCaseSensitive(fn, "name");
                    if (cJSON_IsString(name) && !strcmp(name->valuestring, names[i]))
                        present = true;
                }
                if (!present) st->unavailable_tools++;
            }
            unsigned n = (unsigned)strlen(m->content);
            if (n > st->max_frame) st->max_frame = n;
        }
    }
    if (in_this_request == 1) st->framed++;
    hola_response_t *r = hola_response_new();
    if (st->calls > 12) {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    } else {
        char id[16];
        snprintf(id, sizeof(id), "f%d", st->calls);
        cJSON *args = cJSON_CreateObject();
        char path[128];
        snprintf(path, sizeof(path), "%s/probe%d.txt", st->root, st->calls);
        cJSON_AddStringToObject(args, "path", path);
        r->tools = hola_tool_call_new(id, "read_file", args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
    }
    *out_resp = r;
    return 0;
}

static int frame_probe_stream(hola_provider_t *p, const char *model, const hola_message_t *messages,
                              const cJSON *tools, float temperature, unsigned max_tokens,
                              hola_response_t **out_resp, void (*on_delta)(const char*, void*),
                              void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return frame_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void run_frame_probe(const char *frame_env, bool plan_enabled,
                            frame_probe_t *out, int *leftover_in_history) {
    if (frame_env) setenv("HOLA_HPL_FRAME", frame_env, 1); else unsetenv("HOLA_HPL_FRAME");
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char root[] = "/tmp/hola-frame-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *rp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    hola_tool_schema_t rs = { .name = "read_file", .description = "read", .parameters = rp };
    hola_tool_registry_register(&reg, "read_file", "fs", &rs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_reread_read, check_always, false, "r", 0);
    cJSON_Delete(rp);
    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ps = { .name = "create_plan", .description = "plan", .parameters = pp };
    hola_tool_registry_register(&reg, "create_plan", "plan", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_reread_read, check_always, false, "p", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->convergence_policy.dynamic_tool_filtering = false;
    if (!plan_enabled) {
        cfg->disabled_toolsets = calloc(2, sizeof(char *));
        cfg->disabled_toolsets[0] = strdup("plan");
    }
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = frame_probe_chat, .chat_stream = frame_probe_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    frame_probe_t *st = calloc(1, sizeof(*st));
    snprintf(st->root, sizeof(st->root), "%s", root);
    for (int i = 1; i <= 13; i++) {
        char fp[128];
        snprintf(fp, sizeof(fp), "%s/probe%d.txt", root, i);
        FILE *f = fopen(fp, "wb");
        if (f) { fprintf(f, "probe file %d\n", i); fclose(f); }
    }
    prov->base_url = (char *)st;

    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;
    hola_agent_run(agent, "probe the frame", NULL, NULL, &result);
    *out = *st;
    *leftover_in_history = 0;
    for (const hola_message_t *m = hola_agent_messages(agent); m; m = m->next)
        if (m->content && strncmp(m->content, "\xc2\xa7state", 7) == 0) (*leftover_in_history)++;
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);

    char path[1024];
    for (int i = 1; i <= 13; i++) {
        snprintf(path, sizeof(path), "%s/probe%d.txt", root, i);
        unlink(path);
    }
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HPL_FRAME");
}

TEST(hpl_frame_rides_each_request_and_never_stays_in_history) {
    frame_probe_t st;
    int leftover = -1;
    run_frame_probe(NULL, false, &st, &leftover);
    ASSERT_TRUE(st.calls > 10);
    ASSERT_EQ(st.framed, st.calls);
    ASSERT_EQ(st.trail, 1);
    ASSERT_EQ(leftover, 0);
    ASSERT_TRUE(st.max_frame < 3400);
    ASSERT_EQ(st.advertised_plan, 0);
    ASSERT_EQ(st.unavailable_tools, 0);
}

TEST(hpl_frame_advertises_plan_only_when_its_schema_is_sent) {
    frame_probe_t st;
    int leftover = -1;
    run_frame_probe(NULL, true, &st, &leftover);
    ASSERT_EQ(st.advertised_plan, st.calls);
    ASSERT_EQ(st.unavailable_tools, 0);
    ASSERT_EQ(leftover, 0);
}

typedef struct { int calls; int phase; int saw_changed; int saw_goal; int saw_stale_goal; int saw_did; int saw_err; int invalid; } seed_probe_t;

static int seed_probe_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                           const cJSON *tools, float temperature, unsigned max_tokens,
                           hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    seed_probe_t *st = (seed_probe_t *)p->base_url;
    st->calls++;
    for (const hola_message_t *m = messages; m; m = m->next) {
        if (!m->content || strncmp(m->content, "\xc2\xa7state", 7) != 0) continue;
        if (strstr(m->content, "changed: site/index.html")) st->saw_changed = 1;
        if (strstr(m->content, st->phase == 0
                 ? "goal: build the website for the browser"
                 : "goal: change it to light mode")) st->saw_goal = 1;
        if (st->phase == 1 && strstr(m->content, "goal: build the website"))
            st->saw_stale_goal = 1;
        if (strstr(m->content, "write_probe")) st->saw_did = 1;
        if (strstr(m->content, "write_probe ERR")) st->saw_err = 1;
    }
    hola_response_t *r = hola_response_new();
    if (st->phase == 0 && st->calls == 1) {
        cJSON *args = cJSON_CreateObject();
        if (!st->invalid) cJSON_AddStringToObject(args, "path", "site/index.html");
        r->tools = hola_tool_call_new("w1", "write_probe", args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    }
    *out_resp = r;
    return 0;
}

static int seed_probe_stream(hola_provider_t *p, const char *model, const hola_message_t *messages,
                             const cJSON *tools, float temperature, unsigned max_tokens,
                             hola_response_t **out_resp, void (*on_delta)(const char*, void*),
                             void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return seed_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_tool_result_t *tool_write_probe(const char *name, const cJSON *args,
                                            const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("Successfully updated site/index.html");
}

static void run_seed_resume(int invalid, int *saw_err_out) {
    unsetenv("HOLA_HPL_FRAME");
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char root[] = "/tmp/hola-seed-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    char dbp[256];
    snprintf(dbp, sizeof(dbp), "%s/s.db", root);
    hola_session_db_t *db = hola_session_db_open(dbp);
    ASSERT_NOT_NULL(db);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *wp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    hola_tool_schema_t ws = { .name = "write_probe", .description = "write", .parameters = wp };
    hola_tool_registry_register(&reg, "write_probe", "fs", &ws,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_MEDIUM, true, true, true),
        tool_write_probe, check_always, false, "w", 0);
    cJSON_Delete(wp);

    static const hola_provider_vtable_t vt = {
        .chat = seed_probe_chat, .chat_stream = seed_probe_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err };
    char *sid = NULL;
    for (int phase = 0; phase < 2; phase++) {
        hola_agent_config_t *cfg = hola_agent_config_default();
        cfg->streaming = false;
        cfg->tools_enabled = true;
        cfg->compression_enabled = false;
        cfg->skip_context_files = true;
        free(cfg->project_root);
        cfg->project_root = strdup(root);
        hola_provider_t *prov = calloc(1, sizeof(*prov));
        prov->vt = &vt;
        prov->provider_name = strdup("mock");
        prov->model = strdup("mock-model");
        seed_probe_t *st = calloc(1, sizeof(*st));
        st->phase = phase;
        st->invalid = invalid;
        prov->base_url = (char *)st;
        hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
        ASSERT_NOT_NULL(agent);
        char *result = NULL;
        if (phase == 0) {
            sid = strdup(hola_agent_session_id(agent));
            hola_agent_run(agent, "build the website for the browser", NULL, NULL, &result);
        } else {
            ASSERT_EQ(hola_agent_load_session(agent, sid), 0);
            hola_agent_run(agent, "change it to light mode", NULL, NULL, &result);

            ASSERT_EQ(st->saw_goal, 0);
            ASSERT_EQ(st->saw_stale_goal, 0);
            ASSERT_EQ(st->saw_did, 1);
            if (!invalid) ASSERT_EQ(st->saw_changed, 1);
            if (saw_err_out) *saw_err_out = st->saw_err;
        }
        ASSERT_EQ(st->saw_goal, 0);
        free(result);
        hola_agent_destroy(agent);
        hola_provider_destroy(prov);
        hola_agent_config_free(cfg);
    }
    free(sid);
    hola_tool_registry_destroy(&reg);
    hola_session_db_close(db);
    char path[300];
    snprintf(path, sizeof(path), "%s/s.db", root); unlink(path);
    snprintf(path, sizeof(path), "%s/s.db-wal", root); unlink(path);
    snprintf(path, sizeof(path), "%s/s.db-shm", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root); rmdir(path);
    rmdir(root);
}

TEST(hpl_frame_is_rebuilt_when_a_session_resumes) {
    int saw_err = -1;
    run_seed_resume(0, &saw_err);
    ASSERT_EQ(saw_err, 0);
}

TEST(hpl_frame_rebuild_marks_invalid_calls_as_errors) {
    int saw_err = -1;
    run_seed_resume(1, &saw_err);
    ASSERT_EQ(saw_err, 1);
}

TEST(hpl_frame_can_be_disabled) {
    frame_probe_t st;
    int leftover = -1;
    run_frame_probe("0", false, &st, &leftover);
    ASSERT_TRUE(st.calls > 10);
    ASSERT_EQ(st.framed, 0);
    ASSERT_EQ(leftover, 0);
}

TEST(read_loop_never_writes_without_working_set) {
    reread_loop_state_t st;
    run_reread_loop(0, "read_file", &st);
    ASSERT_EQ(st.wrote, 0);
    ASSERT_TRUE(st.reads >= 8);
}

TEST(spilled_rerun_of_any_read_only_tool_is_pinned) {
    reread_loop_state_t st;
    run_reread_loop(6000, "list_dir", &st);
    ASSERT_EQ(st.wrote, 1);
    ASSERT_TRUE(st.reads <= 7);
}

TEST(tiny_working_set_cap_keeps_history_valid) {
    reread_loop_state_t st;
    run_reread_loop(1000, "read_file", &st);
    ASSERT_TRUE(st.calls <= 15);
}

TEST(spilled_reread_is_pinned_and_run_reaches_write) {
    reread_loop_state_t st;
    run_reread_loop(6000, "read_file", &st);
    ASSERT_EQ(st.wrote, 1);
    ASSERT_TRUE(st.reads <= 7);
}

typedef struct {
    unsigned calls;
    const char *first_tool, *second_tool;
    cJSON *first_args, *second_args;
    char filler_path[256];
} read_identity_probe_t;

static hola_tool_result_t *identity_page_read(const char *name, const cJSON *args,
                                             const char *tid, void *ud) {
    (void)name; (void)args; (void)tid; (void)ud;
    char body[5001];
    memset(body, 'x', sizeof(body) - 1);
    body[sizeof(body) - 1] = '\0';
    return hola_tool_result_new_success(body);
}

static int identity_page_chat(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    read_identity_probe_t *st = (read_identity_probe_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (st->calls < 3) {
        cJSON *args;
        const char *tool = st->calls == 2 ? st->second_tool : st->first_tool;
        if (st->calls == 1) {
            args = cJSON_CreateObject();
            cJSON_AddStringToObject(args, "path", st->filler_path);
        } else {
            args = cJSON_Duplicate(st->calls == 0 ? st->first_args : st->second_args, 1);
        }
        char id[16];
        snprintf(id, sizeof(id), "page%u", st->calls);
        r->tools = hola_tool_call_new(id, tool, args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("The page investigation is complete.");
    }
    st->calls++;
    *out = r;
    return 0;
}

static int identity_page_stream(hola_provider_t *p, const char *model,
                                const hola_message_t *messages, const cJSON *tools,
                                float temperature, unsigned max_tokens,
                                hola_response_t **out,
                                void (*delta)(const char *, void *),
                                void (*reasoning)(const char *, void *), void *ud) {
    (void)delta; (void)reasoning; (void)ud;
    return identity_page_chat(p, model, messages, tools, temperature, max_tokens, out);
}

static unsigned run_read_identity_case(const char *first_tool, const char *first_json,
                                       const char *second_tool, const char *second_json) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    setenv("HOLA_WORKING_SET_TOKENS", "6000", 1);
    setenv("HOLA_CONVERSATION_TOKENS", "0", 1);
    char root[] = "/tmp/hola-read-identity-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    char page_path[256], filler_path[256];
    snprintf(page_path, sizeof(page_path), "%s/pages.txt", root);
    snprintf(filler_path, sizeof(filler_path), "%s/filler.txt", root);
    FILE *file = fopen(page_path, "w");
    ASSERT_NOT_NULL(file); fputs("page content\n", file); fclose(file);
    file = fopen(filler_path, "w");
    ASSERT_NOT_NULL(file); fputs("filler content\n", file); fclose(file);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    const char *names[] = { "read_file", "l16_read" };
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}");
    for (unsigned i = 0; i < 2; i++) {
        hola_tool_schema_t schema = { .name = (char *)names[i], .description = "read page", .parameters = params };
        hola_tool_registry_register(&reg, names[i], "fs", &schema,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            identity_page_read, check_always, false, "", 0);
    }
    cJSON_Delete(params);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->max_turns = 4;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = identity_page_chat, .chat_stream = identity_page_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt; prov->model = strdup("mock-model"); prov->provider_name = strdup("mock");
    read_identity_probe_t *st = calloc(1, sizeof(*st));
    st->first_tool = first_tool; st->second_tool = second_tool;
    st->first_args = cJSON_Parse(first_json); st->second_args = cJSON_Parse(second_json);
    cJSON_AddStringToObject(st->first_args, "path", page_path);
    cJSON_AddStringToObject(st->second_args, "path", page_path);
    snprintf(st->filler_path, sizeof(st->filler_path), "%s", filler_path);
    prov->base_url = (char *)st;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "inspect the file pages", NULL, NULL, &result), 0);
    free(result);
    char metrics_path[300];
    snprintf(metrics_path, sizeof(metrics_path), "%s/.hola/context-metrics.jsonl", root);
    file = fopen(metrics_path, "r");
    ASSERT_NOT_NULL(file);
    unsigned promotions = 0, cold = 0;
    char line[4096];
    while (fgets(line, sizeof(line), file)) {
        cJSON *row = cJSON_Parse(line);
        promotions = (unsigned)cJSON_GetObjectItemCaseSensitive(row, "ws_promotions")->valueint;
        cold = (unsigned)cJSON_GetObjectItemCaseSensitive(row, "cold_records")->valueint;
        cJSON_Delete(row);
    }
    fclose(file);
    ASSERT_TRUE(cold > 0);
    cJSON_Delete(st->first_args); cJSON_Delete(st->second_args);
    hola_agent_destroy(agent); hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg); hola_agent_config_free(cfg);
    char cleanup[300]; snprintf(cleanup, sizeof(cleanup), "rm -rf %s", root);
    (void)system(cleanup);
    unsetenv("HOLA_HOT_HISTORY_TOKENS"); unsetenv("HOLA_WORKING_SET_TOKENS");
    unsetenv("HOLA_CONVERSATION_TOKENS");
    return promotions;
}

TEST(read_tracking_distinguishes_pages_and_normalizes_defaults) {
    unsigned promotions = run_read_identity_case("read_file", "{\"byte_offset\":0}",
                                                "read_file", "{\"byte_offset\":8192}");
    ASSERT_EQ(promotions, 0);
    promotions = run_read_identity_case("read_file", "{}", "read_file",
                                       "{\"offset\":1,\"limit\":200,\"max_bytes\":8192}");
    ASSERT_EQ(promotions, 1);
    promotions = run_read_identity_case("l16_read", "{\"start_line\":1,\"end_line\":100}",
                                       "l16_read", "{\"start_line\":101,\"end_line\":200}");
    ASSERT_EQ(promotions, 0);
    promotions = run_read_identity_case("read_file", "{}", "l16_read", "{}");
    ASSERT_EQ(promotions, 0);
}

typedef struct {
    int calls;
    bool all_calls_answered;
    bool saw_first_user, saw_reply, saw_second_user, saw_done, saw_big, saw_nudge;
} continuity_state_t;

static int continuity_chat(hola_provider_t *p, const char *model, const hola_message_t *messages,
                           const cJSON *tools, float t, unsigned mt, hola_response_t **out) {
    (void)model; (void)tools; (void)t; (void)mt;
    continuity_state_t *st = (continuity_state_t *)p->base_url;
    st->calls++;
    st->all_calls_answered = true;
    for (const hola_message_t *m = messages; m; m = m->next) {
        const char *c = m->content ? m->content : "";
        if (strstr(c, "FIRST_INSTRUCTION")) st->saw_first_user = true;
        if (strstr(c, "REPLY_ONE")) st->saw_reply = true;
        if (strstr(c, "SECOND_REQUEST")) st->saw_second_user = true;
        if (strstr(c, "DONE_SCANNING")) st->saw_done = true;
        if (strstr(c, "BIG_PAYLOAD_ONE")) st->saw_big = true;
        if (strstr(c, "NUDGE_MARK")) st->saw_nudge = true;
        if (m->role == HOLA_ROLE_ASSISTANT && m->tool_calls) {
            for (const hola_tool_call_t *tc = m->tool_calls; tc; tc = tc->next) {
                bool ok = false;
                for (const hola_message_t *q = m->next; q && q->role == HOLA_ROLE_TOOL; q = q->next)
                    if (q->tool_call_id && tc->id && !strcmp(q->tool_call_id, tc->id)) ok = true;
                if (!ok) st->all_calls_answered = false;
            }
        }
    }
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("ok");
    *out = r;
    return 0;
}
static int continuity_stream(hola_provider_t *p, const char *m, const hola_message_t *ms, const cJSON *t,
                             float te, unsigned mt, hola_response_t **o, void (*d)(const char *, void *),
                             void (*r)(const char *, void *), void *u) {
    (void)d; (void)r; (void)u;
    return continuity_chat(p, m, ms, t, te, mt, o);
}
static hola_provider_t *make_continuity_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = { .chat = continuity_chat, .chat_stream = continuity_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status, .last_error = mock_last_err };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(continuity_state_t));
    return prov;
}
static hola_message_t *assistant_with_call(const char *id, const char *name) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_ASSISTANT, "");
    cJSON *args = cJSON_CreateObject();
    m->tool_calls = hola_tool_call_new(id, name, args);
    cJSON_Delete(args);
    return m;
}

TEST(interrupted_tool_batch_does_not_brick_the_session) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    char root[] = "/tmp/hola-interrupt-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false; cfg->tools_enabled = false; cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_tool_registry_t reg; hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_continuity_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    hola_message_t *tail = (hola_message_t *)hola_agent_messages(agent);
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "look around"));
    hola_message_t *batch = assistant_with_call("call_a", "list_dir");
    cJSON *args2 = cJSON_CreateObject();
    batch->tool_calls->next = hola_tool_call_new("call_b", "context_search", args2);
    cJSON_Delete(args2);
    tail = hola_message_chain_append(tail, batch);
    hola_message_chain_append(tail, hola_message_tool_result("call_a", "list_dir", "listing"));

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "carry on", NULL, NULL, &result), 0);
    continuity_state_t *st = (continuity_state_t *)prov->base_url;
    ASSERT_EQ(st->calls, 1);
    ASSERT_TRUE(st->all_calls_answered);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    rmdir(root);
}

TEST(conversation_spine_keeps_turns_and_replies_but_not_bulk_or_nudges) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_CONTEXT_SEARCH");
    char root[] = "/tmp/hola-spine-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false; cfg->tools_enabled = false; cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_tool_registry_t reg; hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_continuity_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *big1 = malloc(6001), *big2 = malloc(6001);
    memset(big1, 'x', 6000); big1[6000] = 0; memcpy(big1, "BIG_PAYLOAD_ONE ", 16);
    memset(big2, 'y', 6000); big2[6000] = 0;
    hola_message_t *tail = (hola_message_t *)hola_agent_messages(agent);
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "FIRST_INSTRUCTION use the binance mcp"));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "REPLY_ONE understood"));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "SECOND_REQUEST scan the files"));
    tail = hola_message_chain_append(tail, assistant_with_call("c1", "list_dir"));
    tail = hola_message_chain_append(tail, hola_message_tool_result("c1", "list_dir", big1));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "NUDGE_MARK stop exploring now"));
    tail = hola_message_chain_append(tail, assistant_with_call("c2", "list_dir"));
    tail = hola_message_chain_append(tail, hola_message_tool_result("c2", "list_dir", big2));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "DONE_SCANNING all good"));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_USER, "THIRD_REQUEST thanks"));
    tail = hola_message_chain_append(tail, hola_message_new(HOLA_ROLE_ASSISTANT, "ANSWER_THREE you are welcome"));
    free(big1); free(big2);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "what now?", NULL, NULL, &result), 0);
    continuity_state_t *st = (continuity_state_t *)prov->base_url;
    ASSERT_TRUE(st->saw_first_user);
    ASSERT_TRUE(st->saw_reply);
    ASSERT_TRUE(st->saw_second_user);
    ASSERT_TRUE(st->saw_done);
    ASSERT_FALSE(st->saw_big);
    ASSERT_FALSE(st->saw_nudge);
    ASSERT_TRUE(st->all_calls_answered);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root); rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
}

typedef struct {
    int call_count;
    bool final_saw_task;
    bool final_saw_mutation;
    bool final_saw_verification;
} progress_anchor_mock_state_t;

static bool messages_contain_text(const hola_message_t *messages, const char *needle) {
    for (const hola_message_t *m = messages; m; m = m->next) {
        if (m->content && strstr(m->content, needle)) return true;
        for (const hola_tool_call_t *tc = m->tool_calls; tc; tc = tc->next) {
            char *args = tc->arguments ? cJSON_PrintUnformatted(tc->arguments) : NULL;
            bool found = args && strstr(args, needle);
            free(args);
            if (found) return true;
        }
    }
    return false;
}

static int progress_anchor_mock_chat(hola_provider_t *p,
                                     const char *model,
                                     const hola_message_t *messages,
                                     const cJSON *tools,
                                     float temperature,
                                     unsigned max_tokens,
                                     hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    progress_anchor_mock_state_t *st = (progress_anchor_mock_state_t *)p->base_url;
    hola_response_t *r = hola_response_new();

    if (st->call_count == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{\"value\":\"MUTATION_ARG_SENTINEL\"}");
        r->tools = hola_tool_call_new("mut-1", "mutation_write", args);
        cJSON_Delete(args);
        r->content = strdup("");
    } else if (st->call_count >= 1 && st->call_count <= 3) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_CreateObject();
        cJSON_AddNumberToObject(args, "id", st->call_count);
        r->tools = hola_tool_call_new("read-1", "large_read", args);
        cJSON_Delete(args);
        r->content = strdup("");
    } else if (st->call_count == 4) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        r->tools = hola_tool_call_new("verify-1", "verify_state", args);
        cJSON_Delete(args);
        r->content = strdup("");
    } else {
        st->final_saw_task = messages_contain_text(
            messages, "Create the requested state and verify it.");
        st->final_saw_mutation =
            messages_contain_text(messages, "MUTATION_ARG_SENTINEL") ||
            messages_contain_text(messages, "MUTATION_RESULT_SENTINEL");
        st->final_saw_verification =
            messages_contain_text(messages, "VERIFY_RESULT_SENTINEL");
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int progress_anchor_mock_stream(hola_provider_t *p,
                                       const char *model,
                                       const hola_message_t *messages,
                                       const cJSON *tools,
                                       float temperature,
                                       unsigned max_tokens,
                                       hola_response_t **out_resp,
                                       void (*on_delta)(const char*, void*),
                                       void (*on_reasoning)(const char*, void*),
                                       void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return progress_anchor_mock_chat(p, model, messages, tools,
                                     temperature, max_tokens, out_resp);
}

static hola_provider_t *make_progress_anchor_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = progress_anchor_mock_chat,
        .chat_stream = progress_anchor_mock_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(progress_anchor_mock_state_t));
    return prov;
}

static hola_tool_result_t *tool_mutation_write_anchor(const char *name,
                                                       const cJSON *args,
                                                       const char *task_id,
                                                       void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("MUTATION_RESULT_SENTINEL");
}

static hola_tool_result_t *tool_large_read_anchor(const char *name,
                                                   const cJSON *args,
                                                   const char *task_id,
                                                   void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(args, "id");
    int n = cJSON_IsNumber(id) ? id->valueint : 0;
    char *buf = malloc(9000);
    ASSERT_NOT_NULL(buf);
    int head = snprintf(buf, 9000, "LARGE_READ_%d ", n);
    memset(buf + head, 'A' + (n % 20), 8998 - (size_t)head);
    buf[8998] = '\0';
    hola_tool_result_t *out = hola_tool_result_new_success(buf);
    free(buf);
    return out;
}

static hola_tool_result_t *tool_verify_state_anchor(const char *name,
                                                     const cJSON *args,
                                                     const char *task_id,
                                                     void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("VERIFY_RESULT_SENTINEL exit: 0");
}

TEST(hot_history_retains_latest_mutation_until_verified) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    unsetenv("HOLA_CONTEXT_SEARCH");

    char root[] = "/tmp/hola-progress-anchor-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *empty = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t write_schema = {
        .name = "mutation_write", .description = "mutate project", .parameters = empty
    };
    hola_tool_registry_register(&reg, "mutation_write", "edit", &write_schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_PROJECT_WRITE, HOLA_TOOL_RISK_LOW,
                        true, true, false),
        tool_mutation_write_anchor, check_always, false, "e", 0);
    cJSON_Delete(empty);

    empty = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t read_schema = {
        .name = "large_read", .description = "large read", .parameters = empty
    };
    hola_tool_registry_register(&reg, "large_read", "fs", &read_schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW,
                        false, false, false),
        tool_large_read_anchor, check_always, false, "r", 0);
    cJSON_Delete(empty);

    empty = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t verify_schema = {
        .name = "verify_state", .description = "verify state", .parameters = empty
    };
    hola_tool_registry_register(&reg, "verify_state", "exec", &verify_schema,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_SHELL_EXEC, HOLA_TOOL_RISK_LOW,
                        true, false, false),
        tool_verify_state_anchor, check_always, false, "$", 0);
    cJSON_Delete(empty);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->max_turns = 8;
    cfg->max_tokens = 128;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    cfg->convergence_policy.dynamic_tool_filtering = false;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_provider_t *prov = make_progress_anchor_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent,
        "Create the requested state and verify it.", NULL, NULL, &result), 0);
    ASSERT_NOT_NULL(result);

    progress_anchor_mock_state_t *st =
        (progress_anchor_mock_state_t *)prov->base_url;
    ASSERT_EQ(st->call_count, 6);
    ASSERT_TRUE(st->final_saw_task);
    ASSERT_TRUE(st->final_saw_mutation);
    ASSERT_TRUE(st->final_saw_verification);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);

    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
}

typedef struct {
    int summary_calls;
    int normal_calls;
    bool normal_history_valid;
} compression_protocol_mock_state_t;

static bool test_assistant_has_call_id(const hola_message_t *assistant,
                                       const char *id) {
    if (!assistant || assistant->role != HOLA_ROLE_ASSISTANT || !id) return false;
    for (const hola_tool_call_t *tc = assistant->tool_calls; tc; tc = tc->next)
        if (tc->id && strcmp(tc->id, id) == 0) return true;
    return false;
}

static bool test_tool_history_valid(const hola_message_t *messages) {
    for (const hola_message_t *m = messages; m; m = m->next) {
        if (m->role == HOLA_ROLE_TOOL) {
            const hola_message_t *owner = m->prev;
            while (owner && owner->role == HOLA_ROLE_TOOL) owner = owner->prev;
            if (!owner || owner->role != HOLA_ROLE_ASSISTANT ||
                !test_assistant_has_call_id(owner, m->tool_call_id))
                return false;
        }
        if (m->role == HOLA_ROLE_ASSISTANT && m->tool_calls) {
            for (const hola_tool_call_t *tc = m->tool_calls; tc; tc = tc->next) {
                bool matched = false;
                for (const hola_message_t *q = m->next;
                     q && q->role == HOLA_ROLE_TOOL; q = q->next) {
                    if (q->tool_call_id && tc->id &&
                        strcmp(q->tool_call_id, tc->id) == 0) {
                        matched = true;
                        break;
                    }
                }
                if (!matched) return false;
            }
        }
    }
    return true;
}

static int compression_protocol_mock_chat(hola_provider_t *p,
                                          const char *model,
                                          const hola_message_t *messages,
                                          const cJSON *tools,
                                          float temperature,
                                          unsigned max_tokens,
                                          hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    compression_protocol_mock_state_t *st =
        (compression_protocol_mock_state_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (messages && messages->role == HOLA_ROLE_SYSTEM && messages->content &&
        strstr(messages->content, "You are a summarizer.")) {
        st->summary_calls++;
        r->finish_reason = strdup("stop");
        r->content = strdup("Older tool work summarized.");
    } else {
        st->normal_calls++;
        st->normal_history_valid = test_tool_history_valid(messages);
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    }
    *out_resp = r;
    return 0;
}

static int compression_protocol_mock_stream(hola_provider_t *p,
                                            const char *model,
                                            const hola_message_t *messages,
                                            const cJSON *tools,
                                            float temperature,
                                            unsigned max_tokens,
                                            hola_response_t **out_resp,
                                            void (*on_delta)(const char*, void*),
                                            void (*on_reasoning)(const char*, void*),
                                            void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return compression_protocol_mock_chat(p, model, messages, tools,
                                          temperature, max_tokens, out_resp);
}

static hola_provider_t *make_compression_protocol_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = compression_protocol_mock_chat,
        .chat_stream = compression_protocol_mock_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(compression_protocol_mock_state_t));
    return prov;
}

static hola_message_t *append_test_tool_group(hola_message_t *tail,
                                              const char *id,
                                              const char *name,
                                              const char *result) {
    hola_message_t *assistant = hola_message_new(HOLA_ROLE_ASSISTANT, "");
    cJSON *args = cJSON_Parse("{}");
    assistant->tool_calls = hola_tool_call_new(id, name, args);
    cJSON_Delete(args);
    tail = hola_message_chain_append(tail, assistant);
    tail = hola_message_chain_append(tail,
        hola_message_tool_result(id, name, result));
    return tail;
}

TEST(compression_keeps_tool_protocol_groups_atomic) {
    setenv("HOLA_CONTEXT_SEARCH", "0", 1);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = false;
    cfg->compression_threshold_percent = 0.0f;
    cfg->compression_minimum_tokens = 1;
    cfg->skip_context_files = true;
    cfg->max_turns = 1;

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_compression_protocol_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *chat_before = strdup(hola_agent_chat_id(agent));

    hola_message_t *tail = (hola_message_t *)hola_agent_messages(agent);
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_USER, "Earlier task."));
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_ASSISTANT, "Inspecting balances."));
    tail = hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_USER, "Continue."));
    tail = append_test_tool_group(tail, "call-A", "wallet_balance", "A result");
    tail = append_test_tool_group(tail, "call-B", "exchange_info", "B result");
    hola_message_chain_append(tail,
        hola_message_new(HOLA_ROLE_ASSISTANT, "Ready for the final check."));

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Finish the check.", NULL, NULL, &result), 0);
    ASSERT_NOT_NULL(result);

    compression_protocol_mock_state_t *st =
        (compression_protocol_mock_state_t *)prov->base_url;
    ASSERT_EQ(st->summary_calls, 1);
    ASSERT_EQ(st->normal_calls, 1);
    ASSERT_TRUE(st->normal_history_valid);

    ASSERT_TRUE(strcmp(hola_agent_session_id(agent), chat_before) != 0);
    ASSERT_STREQ(hola_agent_chat_id(agent), chat_before);
    free(chat_before);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    unsetenv("HOLA_CONTEXT_SEARCH");
}

static unsigned budget_probe_calls;
static unsigned budget_probe_base_tokens;

static int budget_probe_mock_chat(hola_provider_t *p, const char *model,
                                  const hola_message_t *messages, const cJSON *tools,
                                  float temperature, unsigned max_tokens,
                                  hola_response_t **out_resp) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    budget_probe_calls++;
    budget_probe_base_tokens = 0;
    for (const hola_message_t *m = messages; m; m = m->next)
        if (!m->volatile_tail) budget_probe_base_tokens += hola_estimate_message_tokens(m);
    char *schemas = tools ? cJSON_PrintUnformatted(tools) : NULL;
    budget_probe_base_tokens += hola_estimate_tokens(schemas);
    free(schemas);
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("ok");
    *out_resp = r;
    return 0;
}

static int budget_probe_mock_stream(hola_provider_t *p, const char *model,
                                    const hola_message_t *messages, const cJSON *tools,
                                    float temperature, unsigned max_tokens,
                                    hola_response_t **out_resp,
                                    void (*on_delta)(const char*, void*),
                                    void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return budget_probe_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_budget_probe_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = budget_probe_mock_chat, .chat_stream = budget_probe_mock_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = strdup("");
    return prov;
}

static long metrics_budget_with(unsigned context_length, unsigned max_tokens, unsigned request_budget) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_CONTEXT_METRICS");
    unsetenv("HOLA_CONTEXT_LENGTH");
    char root[] = "/tmp/hola-budget-XXXXXX";
    if (!mkdtemp(root)) return -1;

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = false;
    cfg->skip_context_files = true;
    cfg->context_length = context_length;
    cfg->max_tokens = max_tokens;
    cfg->request_token_budget = request_budget;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_budget_probe_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    hola_agent_run(agent, "say ok", NULL, NULL, &result);
    free(result);

    long budget = -1;
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-metrics.jsonl", root);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[4096];
        while (fgets(line, sizeof(line), f)) {
            const char *b = strstr(line, "\"budget\":");
            if (b) budget = strtol(b + 9, NULL, 10);
        }
        fclose(f);
    }
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    return budget;
}

static long metrics_budget_for_context(unsigned context_length, unsigned max_tokens) {
    return metrics_budget_with(context_length, max_tokens, 0);
}

TEST(request_budget_defaults_to_16k_capped_by_the_window) {
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");

    ASSERT_EQ(metrics_budget_for_context(200000, 8000), 16000);
    ASSERT_EQ(metrics_budget_for_context(1000000, 16384), 16000);
    ASSERT_EQ(metrics_budget_for_context(32768, 4096), 16000);

    ASSERT_EQ(metrics_budget_for_context(12000, 2000), 12000 - (2000 + 600));
}

TEST(profile_request_budget_can_raise_the_ceiling) {
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    ASSERT_EQ(metrics_budget_with(1000000, 8000, 64000), 64000);
}

TEST(profile_request_budget_caps_the_prompt) {
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    ASSERT_EQ(metrics_budget_with(1000000, 128000, 8000), 8000);

    setenv("HOLA_REQUEST_TOKEN_BUDGET", "50000", 1);
    ASSERT_EQ(metrics_budget_with(1000000, 128000, 8000), 50000);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
}

TEST(request_budget_env_override_wins) {
    setenv("HOLA_REQUEST_TOKEN_BUDGET", "50000", 1);
    ASSERT_EQ(metrics_budget_for_context(1000000, 8000), 50000);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
}

TEST(request_budget_override_cannot_exceed_model_window) {
    setenv("HOLA_REQUEST_TOKEN_BUDGET", "50000", 1);
    ASSERT_EQ(metrics_budget_for_context(12000, 2000), 9400);
    ASSERT_EQ(metrics_budget_for_context(6000, 3000), 3000);
    ASSERT_EQ(metrics_budget_for_context(2000, 4000), 1000);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
}

TEST(request_budget_does_not_charge_builtin_tool_schemas) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_TOOL_SEARCH");
    setenv("HOLA_REQUEST_TOKEN_BUDGET", "3000", 1);
    char root[] = "/tmp/hola-wide-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->skip_context_files = true;
    cfg->context_length = 200000;
    cfg->convergence_policy.dynamic_tool_filtering = false;
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    char desc[400];
    memset(desc, 'd', sizeof(desc) - 1); desc[sizeof(desc) - 1] = '\0';
    for (int i = 0; i < 40; i++) {
        char name[32]; snprintf(name, sizeof(name), "wide_tool_%d", i);
        cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
        hola_tool_schema_t schema = { .name = name, .description = desc, .parameters = params };
        hola_tool_metadata_t meta = HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false);
        hola_tool_registry_register(&reg, name, "wide", &schema, &meta, tool_calc, check_always, false, "", 0);
    }
    hola_provider_t *prov = make_budget_probe_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_EQ(hola_agent_request_budget(agent), 3000u);
    budget_probe_calls = 0;
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "say ok", NULL, NULL, &result), 0);
    ASSERT_EQ(budget_probe_calls, 1);
    ASSERT_TRUE(budget_probe_base_tokens > 3000);
    free(result); hola_agent_destroy(agent); hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg); hola_agent_config_free(cfg);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-metrics.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root); rmdir(path); rmdir(root);
}

TEST(request_budget_blocks_oversized_input_including_frame) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    setenv("HOLA_REQUEST_TOKEN_BUDGET", "1000", 1);
    unsetenv("HOLA_CONTEXT_SEARCH");
    setenv("HOLA_HPL_FRAME", "1", 1);
    char root[] = "/tmp/hola-final-budget-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = false;
    cfg->skip_context_files = true;
    cfg->context_length = 200000;
    free(cfg->system_prompt); cfg->system_prompt = strdup("");
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_budget_probe_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "say ok", NULL, NULL, &result), 0);
    unsigned baseline = budget_probe_base_tokens;
    ASSERT_TRUE(baseline < 998);
    free(result); hola_agent_destroy(agent); hola_provider_destroy(prov);

    for (int pass = 0; pass < 2; pass++) {
        free(cfg->system_prompt);
        size_t len = pass && baseline < 998 ? 4 * (998 - baseline) : 8000;
        cfg->system_prompt = malloc(len + 1);
        memset(cfg->system_prompt, 'a', len); cfg->system_prompt[len] = '\0';
        if (pass) ASSERT_EQ(hola_estimate_tokens(cfg->system_prompt) + baseline, 998);
        prov = make_budget_probe_provider();
        agent = hola_agent_create(cfg, &reg, prov, NULL);
        budget_probe_calls = 0;
        result = NULL;
        ASSERT_TRUE(hola_agent_run(agent, "say ok", NULL, NULL, &result) != 0);
        ASSERT_EQ(budget_probe_calls, 0);
        ASSERT_NOT_NULL(result);
        ASSERT_TRUE(strstr(result, "request was not sent") != NULL);
        free(result); hola_agent_destroy(agent); hola_provider_destroy(prov);
    }
    hola_tool_registry_destroy(&reg); hola_agent_config_free(cfg);
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-metrics.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root); rmdir(path); rmdir(root);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    unsetenv("HOLA_HPL_FRAME");
}

TEST(default_request_ceiling_yields_to_the_model_window_but_explicit_ceilings_do_not) {
    unsetenv("HOLA_TOKEN_EFFICIENT");
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    unsetenv("HOLA_CONTEXT_SEARCH");
    char root[] = "/tmp/hola-default-ceiling-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = false;
    cfg->skip_context_files = true;
    cfg->context_length = 200000;
    free(cfg->system_prompt);
    size_t len = 4 * 17000;
    cfg->system_prompt = malloc(len + 1);
    memset(cfg->system_prompt, 'a', len); cfg->system_prompt[len] = '\0';
    free(cfg->project_root); cfg->project_root = strdup(root);
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_provider_t *prov = make_budget_probe_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    budget_probe_calls = 0;
    ASSERT_EQ(hola_agent_run(agent, "say ok", NULL, NULL, &result), 0);
    ASSERT_EQ(budget_probe_calls, 1);
    free(result); hola_agent_destroy(agent); hola_provider_destroy(prov);

    setenv("HOLA_REQUEST_TOKEN_BUDGET", "16000", 1);
    prov = make_budget_probe_provider();
    agent = hola_agent_create(cfg, &reg, prov, NULL);
    budget_probe_calls = 0;
    result = NULL;
    ASSERT_TRUE(hola_agent_run(agent, "say ok", NULL, NULL, &result) != 0);
    ASSERT_EQ(budget_probe_calls, 0);
    ASSERT_TRUE(result && strstr(result, "request was not sent") != NULL);
    ASSERT_TRUE(strstr(result, "raise request_token_budget") != NULL);
    free(result); hola_agent_destroy(agent); hola_provider_destroy(prov);
    unsetenv("HOLA_REQUEST_TOKEN_BUDGET");
    hola_tool_registry_destroy(&reg); hola_agent_config_free(cfg);
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-metrics.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root); unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root); rmdir(path); rmdir(root);
}

#define PREFIX_TURNS 16
typedef struct {
    int call_count;
    int first_mark[PREFIX_TURNS + 2];
} prefix_probe_state_t;

static int prefix_probe_counter;

static hola_tool_result_t *prefix_probe_tool(const char *name, const cJSON *args,
                                             const char *tool_call_id, void *ud) {
    (void)name; (void)args; (void)tool_call_id; (void)ud;
    char *body = malloc(2401);
    if (!body) return hola_tool_result_new_success("x");
    memset(body, 'x', 2400);
    body[2400] = '\0';
    char tag[16];
    snprintf(tag, sizeof(tag), "MARK_%02d ", prefix_probe_counter++);
    memcpy(body, tag, strlen(tag));
    hola_tool_result_t *r = hola_tool_result_new_success(body);
    free(body);
    return r;
}

static int prefix_probe_mock_chat(hola_provider_t *p, const char *model,
                                  const hola_message_t *messages, const cJSON *tools,
                                  float temperature, unsigned max_tokens,
                                  hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    prefix_probe_state_t *st = (prefix_probe_state_t *)p->base_url;
    int idx = st->call_count < PREFIX_TURNS + 2 ? st->call_count : PREFIX_TURNS + 1;
    st->first_mark[idx] = -1;
    for (const hola_message_t *m = messages; m; m = m->next) {
        const char *mk = m->content ? strstr(m->content, "MARK_") : NULL;
        if (mk) { st->first_mark[idx] = atoi(mk + 5); break; }
    }
    hola_response_t *r = hola_response_new();
    if (st->call_count < PREFIX_TURNS) {
        r->finish_reason = strdup("tool_calls");
        char argbuf[48];
        snprintf(argbuf, sizeof(argbuf), "{\"n\":%d}", st->call_count);
        cJSON *args = cJSON_Parse(argbuf);
        char id[24];
        snprintf(id, sizeof(id), "call_%d", st->call_count);
        r->tools = hola_tool_call_new(id, "bulk", args);
        cJSON_Delete(args);
        r->content = strdup("Reading the next chunk.");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("All chunks reviewed.");
    }
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int prefix_probe_mock_stream(hola_provider_t *p, const char *model,
                                    const hola_message_t *messages, const cJSON *tools,
                                    float temperature, unsigned max_tokens,
                                    hola_response_t **out_resp,
                                    void (*on_delta)(const char*, void*),
                                    void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return prefix_probe_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

TEST(spill_is_batched_so_the_prefix_stays_stable) {
    setenv("HOLA_HOT_HISTORY_TOKENS", "4000", 1);
    setenv("HOLA_CONVERSATION_TOKENS", "500", 1);
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    prefix_probe_counter = 0;

    char root[] = "/tmp/hola-prefix-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{\"n\":{\"type\":\"integer\"}}}");
    hola_tool_schema_t ps = { .name = "bulk", .description = "bulk", .parameters = pp };
    hola_tool_registry_register(&reg, "bulk", "fs", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        prefix_probe_tool, check_always, false, "\xF0\x9F\x94\x8C", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->max_turns = PREFIX_TURNS + 4;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = prefix_probe_mock_chat, .chat_stream = prefix_probe_mock_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(prefix_probe_state_t));
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "Review every chunk of the repository and report", NULL, NULL, &result), 0);

    prefix_probe_state_t *st = (prefix_probe_state_t *)prov->base_url;
    ASSERT_TRUE(st->call_count >= PREFIX_TURNS);

    int moved = 0;
    for (int i = 1; i < PREFIX_TURNS; i++)
        if (st->first_mark[i] != st->first_mark[i - 1]) moved++;
    ASSERT_TRUE(moved > 0);
    ASSERT_TRUE(moved <= 5);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    char path[1024];
    snprintf(path, sizeof(path), "%s/.hola/context-store.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola/context-metrics.jsonl", root);
    unlink(path);
    snprintf(path, sizeof(path), "%s/.hola", root);
    rmdir(path);
    rmdir(root);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
    unsetenv("HOLA_CONVERSATION_TOKENS");
}

typedef struct { int call_count; const char *first; const char *second; } think_mock_state_t;

static int think_mock_chat(hola_provider_t *p, const char *model,
                           const hola_message_t *messages, const cJSON *tools,
                           float temperature, unsigned max_tokens,
                           hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    think_mock_state_t *st = (think_mock_state_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup(st->call_count == 0 ? st->first : st->second);
    st->call_count++;
    *out_resp = r;
    return 0;
}

static int think_mock_stream(hola_provider_t *p, const char *model,
                             const hola_message_t *messages, const cJSON *tools,
                             float temperature, unsigned max_tokens,
                             hola_response_t **out_resp,
                             void (*on_delta)(const char*, void*),
                             void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return think_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void run_think_case(const char *first, const char *second,
                           hola_tool_call_parser_t parser,
                           int *tool_starts, char **result) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *cp = cJSON_Parse(
        "{\"type\":\"object\",\"properties\":{"
        "\"a\":{\"type\":\"number\"},\"b\":{\"type\":\"number\"},"
        "\"operation\":{\"type\":\"string\"}},"
        "\"required\":[\"a\",\"b\",\"operation\"]}");
    hola_tool_schema_t cs = { .name = "calc", .description = "add etc", .parameters = cp };
    hola_tool_registry_register(&reg, "calc", "math", &cs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_calc, check_always, false, "calc", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->streaming = false;
    cfg->max_turns = 4;
    cfg->skip_context_files = true;
    cfg->tool_call_parser = parser;

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = think_mock_chat, .chat_stream = think_mock_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    think_mock_state_t *st = calloc(1, sizeof(*st));
    st->first = first;
    st->second = second;
    prov->base_url = (char *)st;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);

    cb_state_t cbs = {0};
    hola_agent_callbacks_t cb = { .on_tool_start = cb_tool_start, .on_tool_finish = cb_tool_finish };
    hola_agent_run(agent, "what is 2+3?", &cb, &cbs, result);
    *tool_starts = cbs.tool_starts;

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(tool_call_drafted_inside_thinking_is_not_executed) {
    const char *call = "<tool_call>{\"name\":\"calc\",\"arguments\":"
                       "{\"a\":2,\"b\":3,\"operation\":\"add\"}}</tool_call>";
    char text[512];
    char *result = NULL;
    int starts = -1;

    snprintf(text, sizeof(text), "<think>I could use %s here.</think>The answer is 5.", call);
    run_think_case(text, "x", HOLA_TOOL_CALL_PARSER_XML, &starts, &result);
    ASSERT_EQ(starts, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_STREQ(result, "The answer is 5.");
    free(result); result = NULL;

    snprintf(text, sizeof(text), "Maybe %s works.\n</think>\nThe answer is 5.", call);
    run_think_case(text, "x", HOLA_TOOL_CALL_PARSER_XML, &starts, &result);
    ASSERT_EQ(starts, 0);
    ASSERT_STREQ(result, "The answer is 5.");
    free(result); result = NULL;

    run_think_case("<think>{\"name\":\"calc\",\"arguments\":{\"a\":2,\"b\":3,\"operation\":\"add\"}}</think>5",
                   "x", HOLA_TOOL_CALL_PARSER_JSON, &starts, &result);
    ASSERT_EQ(starts, 0);
    ASSERT_STREQ(result, "5");
    free(result); result = NULL;

    snprintf(text, sizeof(text), "Done thinking.<think>now %s", call);
    run_think_case(text, "x", HOLA_TOOL_CALL_PARSER_XML, &starts, &result);
    ASSERT_EQ(starts, 0);
    ASSERT_STREQ(result, "Done thinking.");
    free(result);
}

TEST(real_tool_call_after_thinking_still_runs) {
    const char *call = "<tool_call>{\"name\":\"calc\",\"arguments\":"
                       "{\"a\":2,\"b\":3,\"operation\":\"add\"}}</tool_call>";
    char text[512];
    char *result = NULL;
    int starts = -1;
    snprintf(text, sizeof(text), "<think>I need to add them.</think>%s", call);
    run_think_case(text, "The sum is 5.", HOLA_TOOL_CALL_PARSER_XML, &starts, &result);
    ASSERT_EQ(starts, 1);
    ASSERT_NOT_NULL(result);
    ASSERT_STREQ(result, "The sum is 5.");
    free(result);
}

typedef struct { char seen[16]; } effort_probe_state_t;

static int effort_probe_chat(hola_provider_t *p, const char *model,
                             const hola_message_t *messages, const cJSON *tools,
                             float temperature, unsigned max_tokens,
                             hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    effort_probe_state_t *st = (effort_probe_state_t *)p->base_url;
    snprintf(st->seen, sizeof(st->seen), "%s", p->reasoning_effort ? p->reasoning_effort : "(none)");
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup("ok");
    *out_resp = r;
    return 0;
}

static int effort_probe_stream(hola_provider_t *p, const char *model,
                               const hola_message_t *messages, const cJSON *tools,
                               float temperature, unsigned max_tokens,
                               hola_response_t **out_resp,
                               void (*on_delta)(const char*, void*),
                               void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return effort_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

typedef struct { int calls; int counts[4]; bool emit_tool; } tool_routing_probe_t;
static const char *g_tool_routing_reply;
static const char *g_social_routing_reply;
static char g_tool_routing_request[8192];
static int g_tool_routing_asks;

static int tool_routing_decider(const char *request, char **out, void *ud) {
    (void)ud;
    cJSON *req = cJSON_Parse(request);
    const cJSON *questions = cJSON_GetObjectItemCaseSensitive(req, "questions");
    bool routing = cJSON_HasObjectItem(questions, "tool_use");
    bool greeting = cJSON_HasObjectItem(questions, "greeting");
    cJSON_Delete(req);
    if (greeting && g_social_routing_reply) {
        *out = strdup(g_social_routing_reply);
        return 0;
    }
    if (!routing) return -1;
    g_tool_routing_asks++;
    snprintf(g_tool_routing_request, sizeof(g_tool_routing_request), "%s", request);
    if (!g_tool_routing_reply) return -1;
    *out = strdup(g_tool_routing_reply);
    return 0;
}

static int tool_routing_chat(hola_provider_t *p, const char *model,
                            const hola_message_t *messages, const cJSON *tools,
                            float temperature, unsigned max_tokens,
                            hola_response_t **out_resp) {
    (void)model; (void)messages; (void)temperature; (void)max_tokens;
    tool_routing_probe_t *st = (tool_routing_probe_t *)p->base_url;
    if (st->calls < 4) st->counts[st->calls] = cJSON_GetArraySize(tools);
    st->calls++;
    hola_response_t *r = hola_response_new();
    if (st->emit_tool) {
        st->emit_tool = false;
        cJSON *args = cJSON_CreateObject();
        r->tools = hola_tool_call_new("call_routing", "plugin_tool_00", args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Here is the answer.");
    }
    *out_resp = r;
    return 0;
}

static int tool_routing_stream(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out_resp,
                              void (*on_delta)(const char *, void *),
                              void (*on_reasoning)(const char *, void *), void *ud) {
    (void)on_delta; (void)on_reasoning; (void)ud;
    return tool_routing_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static tool_routing_probe_t run_tool_routing_case(const char *reply, bool enabled,
                                                 bool recover, bool history) {
    char root[] = "/tmp/hola-tool-routing-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *params = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    for (int i = 0; i < 40; i++) {
        char name[64];
        snprintf(name, sizeof(name), "plugin_tool_%02d", i);
        hola_tool_schema_t schema = { .name = name, .description = "Plugin tool", .parameters = params };
        hola_tool_registry_register(&reg, name, "plugin", &schema,
            &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
            tool_calc, check_always, false, "", 0);
    }
    cJSON_Delete(params);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = enabled;
    cfg->skip_context_files = true;
    cfg->compression_enabled = false;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    cfg->convergence_policy.dynamic_tool_filtering = false;
    free(cfg->project_root);
    cfg->project_root = strdup(root);
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = tool_routing_chat, .chat_stream = tool_routing_stream, .destroy = mock_destroy,
        .last_http_status = mock_last_status, .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(tool_routing_probe_t));
    hola_decision_set_provider(tool_routing_decider, NULL);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    tool_routing_probe_t *st = (tool_routing_probe_t *)prov->base_url;
    char *result = NULL;
    if (history) {
        g_tool_routing_reply = NULL;
        ASSERT_EQ(hola_agent_run(agent, "Check my Kraken wallet balances", NULL, NULL, &result), 0);
        free(result);
        memset(st, 0, sizeof(*st));
    }
    g_tool_routing_reply = reply;
    g_tool_routing_asks = 0;
    g_tool_routing_request[0] = '\0';
    st->emit_tool = recover;
    ASSERT_EQ(hola_agent_run(agent, history ? "check again" : "Hi", NULL, NULL, &result), 0);
    free(result);
    tool_routing_probe_t observed = *st;
    hola_decision_set_provider(NULL, NULL);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    char cleanup[256];
    snprintf(cleanup, sizeof(cleanup), "rm -rf %s", root);
    (void)system(cleanup);
    return observed;
}

TEST(laya_tool_routing_omits_only_confident_conversation) {
    unsetenv("HOLA_ADAPTIVE_TOOLS");
    unsetenv("HOLA_TOOL_SEARCH");
    const char *confident = "{\"answers\":{\"tool_use\":{\"choice\":\"no_tools\",\"probabilities\":{\"no_tools\":0.95,\"tools\":0.05}}}}";
    tool_routing_probe_t st = run_tool_routing_case(confident, true, false, false);
    ASSERT_EQ(st.counts[0], 0);
    ASSERT_EQ(g_tool_routing_asks, 1);
    const char *fallbacks[] = {
        NULL, "not json", "{\"answers\":{\"tool_use\":{\"choice\":\"no_tools\"}}}",
        "{\"answers\":{\"tool_use\":{\"choice\":\"no_tools\",\"probabilities\":{\"no_tools\":0.7}}}}",
        "{\"answers\":{\"tool_use\":{\"choice\":\"tools\",\"probabilities\":{\"no_tools\":0.95}}}}"
    };
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(*fallbacks); i++) {
        st = run_tool_routing_case(fallbacks[i], true, false, false);
        ASSERT_EQ(st.counts[0], 42);
    }
    setenv("HOLA_ADAPTIVE_TOOLS", "0", 1);
    st = run_tool_routing_case(confident, true, false, false);
    ASSERT_EQ(st.counts[0], 42);
    ASSERT_EQ(g_tool_routing_asks, 0);
    unsetenv("HOLA_ADAPTIVE_TOOLS");
    st = run_tool_routing_case(confident, false, false, false);
    ASSERT_EQ(st.counts[0], 0);
    ASSERT_EQ(g_tool_routing_asks, 0);
}

TEST(laya_tool_routing_keeps_history_and_recovers_full_catalog) {
    const char *needs = "{\"answers\":{\"tool_use\":{\"choice\":\"tools\",\"probabilities\":{\"tools\":0.95}}}}";
    tool_routing_probe_t st = run_tool_routing_case(needs, true, false, true);
    ASSERT_EQ(st.counts[0], 42);
    ASSERT_NOT_NULL(strstr(g_tool_routing_request, "Check my Kraken wallet balances"));
    ASSERT_NOT_NULL(strstr(g_tool_routing_request, "check again"));
    const char *confident = "{\"answers\":{\"tool_use\":{\"choice\":\"no_tools\",\"probabilities\":{\"no_tools\":0.95}}}}";
    st = run_tool_routing_case(confident, true, true, false);
    ASSERT_EQ(st.calls, 2);
    ASSERT_EQ(st.counts[0], 0);
    ASSERT_EQ(st.counts[1], 42);
    ASSERT_EQ(g_tool_routing_asks, 1);
}

TEST(laya_tool_routing_social_second_opinion_is_bounded) {
    const char *uncertain = "{\"answers\":{\"tool_use\":{\"choice\":\"no_tools\",\"probabilities\":{\"no_tools\":0.65}}}}";
    g_social_routing_reply = "{\"answers\":{\"greeting\":{\"choice\":\"greeting\",\"probabilities\":{\"greeting\":0.85}}}}";
    tool_routing_probe_t st = run_tool_routing_case(uncertain, true, false, false);
    ASSERT_EQ(st.counts[0], 0);
    g_social_routing_reply = "{\"answers\":{\"greeting\":{\"choice\":\"greeting\",\"probabilities\":{\"greeting\":0.79}}}}";
    st = run_tool_routing_case(uncertain, true, false, false);
    ASSERT_EQ(st.counts[0], 42);
    g_social_routing_reply = "{\"answers\":{\"greeting\":{\"choice\":\"tools\",\"probabilities\":{\"greeting\":0.95}}}}";
    st = run_tool_routing_case(uncertain, true, false, false);
    ASSERT_EQ(st.counts[0], 42);
    g_social_routing_reply = NULL;
}

static const char *g_effort_decider_reply;

static int effort_decider(const char *req, char **out, void *ud) {
    (void)req; (void)ud;
    *out = strdup(g_effort_decider_reply);
    return 0;
}

static void run_effort_case(const char *reply, char seen[16]) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = effort_probe_chat, .chat_stream = effort_probe_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    prov->base_url = (char *)calloc(1, sizeof(effort_probe_state_t));
    g_effort_decider_reply = reply;
    hola_decision_set_provider(reply ? effort_decider : NULL, NULL);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    char *result = NULL;
    hola_agent_run(agent, "what port does ssh use?", NULL, NULL, &result);
    free(result);
    snprintf(seen, 16, "%s", ((effort_probe_state_t *)prov->base_url)->seen);
    hola_decision_set_provider(NULL, NULL);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(decision_model_lowers_reasoning_only_when_confident) {
    char buf[16];
    char *seen = buf;
    setenv("HOLA_REASONING_STRENGTH", "high", 1);
    unsetenv("HOLA_REASONING_DIRECT");
    unsetenv("HOLA_ADAPTIVE_REASONING");

    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "minimal");

    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.45,\"direct\":0.55}}}}", seen);
    ASSERT_STREQ(seen, "high");

    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"think\",\"confidence\":0.08,\"probabilities\":{\"think\":0.95,\"direct\":0.05}}}}", seen);
    ASSERT_STREQ(seen, "high");

    run_effort_case(NULL, seen);
    ASSERT_STREQ(seen, "(none)");

    setenv("HOLA_REASONING_DIRECT", "low", 1);
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "low");
    unsetenv("HOLA_REASONING_DIRECT");

    setenv("HOLA_ADAPTIVE_REASONING", "0", 1);
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "(none)");
    unsetenv("HOLA_ADAPTIVE_REASONING");

    hola_env_set_default("HOLA_ADAPTIVE_REASONING", "0");
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "(none)");
    setenv("HOLA_REASONING_DIRECT", "low", 1);
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "low");
    setenv("HOLA_ADAPTIVE_REASONING", "0", 1);
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "(none)");
    unsetenv("HOLA_ADAPTIVE_REASONING");
    unsetenv("HOLA_REASONING_DIRECT");
    hola_env_set_default("HOLA_ADAPTIVE_REASONING", NULL);

    unsetenv("HOLA_REASONING_STRENGTH");
    run_effort_case("{\"answers\":{\"reasoning\":{\"choice\":\"direct\",\"confidence\":0.08,\"probabilities\":{\"think\":0.10,\"direct\":0.90}}}}", seen);
    ASSERT_STREQ(seen, "(none)");
}

typedef struct { int phase; int call; int rc; char state[2][600]; char result[400]; } plan_probe_t;

static hola_tool_result_t *plan_probe_next_task(const char *name, const cJSON *args,
                                                const char *tid, void *ud) {
    (void)name; (void)args; (void)tid; (void)ud;
    return hola_tool_result_new_success("Next task: Consolidate project locations");
}

static int plan_probe_chat(hola_provider_t *p, const char *model,
                           const hola_message_t *messages, const cJSON *tools,
                           float temperature, unsigned max_tokens,
                           hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    plan_probe_t *st = (plan_probe_t *)p->base_url;
    int slot = st->call < 2 ? st->call : 1;
    st->state[slot][0] = '\0';
    for (const hola_message_t *m = messages; m; m = m->next)
        if (m->role == HOLA_ROLE_USER && m->content && !strncmp(m->content, "\xc2\xa7state", 7))
            snprintf(st->state[slot], sizeof(st->state[slot]), "%s", m->content);
    hola_response_t *r = hola_response_new();
    if ((st->phase == 1 || st->phase == 3) && st->call == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_CreateObject();
        r->tools = hola_tool_call_new("call_1", "next_task", args);
        cJSON_Delete(args);
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("ok");
    }
    st->call++;
    *out_resp = r;
    return 0;
}

static int plan_probe_stream(hola_provider_t *p, const char *model,
                             const hola_message_t *messages, const cJSON *tools,
                             float temperature, unsigned max_tokens,
                             hola_response_t **out_resp,
                             void (*on_delta)(const char*, void*),
                             void (*on_reasoning)(const char*, void*), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return plan_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static void seed_probe_plan(const char *root, const char *session, int seed_done,
                            const char *goal, const char *title) {
    hola_task_plan_t *plan = hola_task_plan_create(goal);
    hola_task_plan_add_task(plan, title, "d", 1, NULL);
    if (seed_done) plan->tasks[0].status = HOLA_TASK_DONE;
    hola_task_plan_set_session(plan, session);
    hola_task_plan_save(root, plan);
    hola_task_plan_free(plan);
}

static void run_plan_probe(const char *root, int phase, plan_probe_t *out, int seed_done) {
    unsetenv("HOLA_HPL_FRAME");
    unsetenv("HOLA_CONTEXT_SEARCH");
    unsetenv("HOLA_TOKEN_EFFICIENT");
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *pp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t ps = { .name = "next_task", .description = "next", .parameters = pp };
    hola_tool_registry_register(&reg, "next_task", "plan", &ps,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        plan_probe_next_task, check_always, false, "p", 0);
    cJSON_Delete(pp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    if (phase == 3) cfg->max_turns = 1;
    if (phase == 4) cfg->include_active_plan = true;
    free(cfg->project_root);
    cfg->project_root = strdup(root);

    static const hola_provider_vtable_t vt = {
        .chat = plan_probe_chat, .chat_stream = plan_probe_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    plan_probe_t *st = calloc(1, sizeof(*st));
    st->phase = phase;
    prov->base_url = (char *)st;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    if (phase == 4)
        seed_probe_plan(root, hola_agent_session_id(agent), 0, "Hi there", "Finish greeting");
    else
        seed_probe_plan(root, hola_agent_session_id(agent), seed_done,
                        "Organize projects and home directory", "Consolidate project locations");
    char *result = NULL;
    st->rc = hola_agent_run(agent, "Hi there", NULL, NULL, &result);
    snprintf(st->result, sizeof(st->result), "%s", result ? result : "");
    free(result);
    *out = *st;
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(stale_plan_is_not_shown_until_a_plan_tool_is_used) {
    char root[] = "/tmp/hola-plan-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));

    plan_probe_t seen;
    run_plan_probe(root, 0, &seen, 0);

    ASSERT_TRUE(strstr(seen.state[0], "goal: Hi there") == NULL);
    ASSERT_TRUE(strstr(seen.state[0], "plan:") == NULL);
    ASSERT_TRUE(strstr(seen.state[0], "Consolidate") == NULL);

    run_plan_probe(root, 1, &seen, 0);
    ASSERT_TRUE(strstr(seen.state[0], "plan:") == NULL);
    ASSERT_TRUE(strstr(seen.state[1], "plan: 0/1 done") != NULL);

    ASSERT_EQ(seen.rc, 0);

    run_plan_probe(root, 3, &seen, 0);
    ASSERT_EQ(seen.rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_TRUE(strstr(seen.result, "Stopped: the turn limit") != NULL);

    run_plan_probe(root, 1, &seen, 1);
    ASSERT_EQ(seen.rc, 0);
    ASSERT_STREQ(seen.result, "ok");

    run_plan_probe(root, 4, &seen, 0);
    ASSERT_EQ(seen.rc, 0);

    char cmd[300];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    ASSERT_EQ(system(cmd), 0);
}

typedef struct { int calls; bool found_request; bool fetched_request; } history_probe_t;

static int history_probe_chat(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    history_probe_t *st = (history_probe_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (st->calls == 0) {
        cJSON *args = cJSON_Parse("{\"query\":\"chart features requested\",\"scope\":\"all\"}");
        r->tools = hola_tool_call_new("history-search", "context_search", args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else if (st->calls == 1) {
        char mid[40] = {0};
        for (const hola_message_t *m = messages; m; m = m->next) {
            if (m->role != HOLA_ROLE_TOOL || !m->content ||
                !strstr(m->content, "bezier curves and webgl")) continue;
            st->found_request = true;
            cJSON *json = cJSON_Parse(m->content);
            const cJSON *hits = cJSON_GetObjectItemCaseSensitive(json, "results");
            const cJSON *hit;
            cJSON_ArrayForEach(hit, hits) {
                const cJSON *excerpt = cJSON_GetObjectItemCaseSensitive(hit, "excerpt");
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(hit, "id");
                if (cJSON_IsString(excerpt) && cJSON_IsString(id) &&
                    strstr(excerpt->valuestring, "bezier curves and webgl"))
                    snprintf(mid, sizeof(mid), "%s", id->valuestring);
            }
            cJSON_Delete(json);
        }
        cJSON *args = cJSON_CreateObject();
        cJSON_AddStringToObject(args, "id", mid);
        r->tools = hola_tool_call_new("history-get", "context_get", args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else {
        for (const hola_message_t *m = messages; m; m = m->next)
            if (m->role == HOLA_ROLE_TOOL && m->content &&
                strstr(m->content, "\"kind\":\"user\"") &&
                strstr(m->content, "bezier curves and webgl"))
                st->fetched_request = true;
        r->finish_reason = strdup("stop");
        r->content = strdup("found");
    }
    st->calls++;
    *out_resp = r;
    return 0;
}

static int history_probe_stream(hola_provider_t *p, const char *model,
                                 const hola_message_t *messages, const cJSON *tools,
                                 float temperature, unsigned max_tokens,
                                 hola_response_t **out_resp,
                                 void (*on_delta)(const char *, void *),
                                 void (*on_reasoning)(const char *, void *), void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return history_probe_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

TEST(context_search_recovers_user_request_from_session_db) {
    char root[] = "/tmp/hola-history-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    char db_path[1024];
    snprintf(db_path, sizeof(db_path), "%s/sessions.db", root);
    hola_session_db_t *db = hola_session_db_open(db_path);
    ASSERT_NOT_NULL(db);
    ASSERT_EQ(hola_session_db_create_session(db, "earlier", "cli", "mock", "sys"), 0);
    hola_message_t *prior = hola_message_new(HOLA_ROLE_USER,
        "show the signal visually on a graph with bezier curves and webgl");
    ASSERT_EQ(hola_session_db_append_message(db, "earlier", prior), 0);
    hola_message_free(prior);

    hola_tool_registry_t reg; hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->streaming = false;
    cfg->tools_enabled = true;
    cfg->skip_context_files = true;
    cfg->compression_enabled = false;
    cfg->convergence_policy.mode = HOLA_CONVERGENCE_OFF;
    free(cfg->project_root); cfg->project_root = strdup(root);
    static const hola_provider_vtable_t vt = {
        .chat = history_probe_chat, .chat_stream = history_probe_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status, .last_error = mock_last_err };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    history_probe_t *st = calloc(1, sizeof(*st));
    prov->base_url = (char *)st;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;
    int rc = hola_agent_run(agent, "What chart features did I request?", NULL, NULL, &result);
    if (rc != 0) fprintf(stderr, "history probe: %s (calls=%d)\n", result ? result : "", st->calls);
    ASSERT_EQ(rc, 0);
    ASSERT_TRUE(st->found_request);
    ASSERT_TRUE(st->fetched_request);
    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
    hola_session_db_close(db);
    char command[1200];
    snprintf(command, sizeof(command), "rm -rf %s", root);
    ASSERT_EQ(system(command), 0);
}

typedef struct {
    int call_count;
    bool saw_tool_result;
    bool all_valid_utf8;
} utf8_cut_mock_state_t;

static bool utf8_is_valid(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int n = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2
              : (*p & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0) return false;
        p++;
        while (n--) {
            if ((*p & 0xC0) != 0x80) return false;
            p++;
        }
    }
    return true;
}

static int utf8_cut_mock_chat(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out_resp) {
    (void)model; (void)tools; (void)temperature; (void)max_tokens;
    utf8_cut_mock_state_t *st = (utf8_cut_mock_state_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (st->call_count++ == 0) {
        r->finish_reason = strdup("tool_calls");
        cJSON *args = cJSON_Parse("{}");
        r->tools = hola_tool_call_new("call1", "bigout", args);
        cJSON_Delete(args);
        r->content = strdup("");
    } else {
        for (const hola_message_t *m = messages; m; m = m->next) {
            if (m->role == HOLA_ROLE_TOOL) st->saw_tool_result = true;
            if (m->content && !utf8_is_valid(m->content)) st->all_valid_utf8 = false;
        }
        r->finish_reason = strdup("stop");
        r->content = strdup("done");
    }
    *out_resp = r;
    return 0;
}

static int utf8_cut_mock_chat_stream(hola_provider_t *p, const char *model,
                                     const hola_message_t *messages, const cJSON *tools,
                                     float temperature, unsigned max_tokens,
                                     hola_response_t **out_resp,
                                     void (*on_delta)(const char *, void *),
                                     void (*on_reasoning)(const char *, void *),
                                     void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return utf8_cut_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_tool_result_t *tool_bigout(const char *name, const cJSON *args,
                                       const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;

    char *buf = malloc(5000 * 3 + 1);
    for (int i = 0; i < 5000; i++) memcpy(buf + i * 3, "\xE2\x80\x94", 3);
    buf[15000] = '\0';
    hola_tool_result_t *r = hola_tool_result_new_success(buf);
    free(buf);
    return r;
}

TEST(truncated_tool_result_stays_valid_utf8) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    cJSON *cp = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}");
    hola_tool_schema_t cs = { .name = "bigout", .description = "big output", .parameters = cp };
    hola_tool_registry_register(&reg, "bigout", "test", &cs,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        tool_bigout, check_always, false, "x", 0);
    cJSON_Delete(cp);

    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->max_tokens = 256;

    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = utf8_cut_mock_chat, .chat_stream = utf8_cut_mock_chat_stream,
        .destroy = mock_destroy, .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    utf8_cut_mock_state_t *st = calloc(1, sizeof(*st));
    st->all_valid_utf8 = true;
    prov->base_url = (char *)st;

    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);
    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "run bigout", NULL, NULL, &result), 0);
    ASSERT_TRUE(st->saw_tool_result);
    ASSERT_TRUE(st->all_valid_utf8);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(utf8_valid_dup_replaces_only_ill_formed_sequences) {

    char *out = hola_utf8_valid_dup(
        "a\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \x80 \xe2\x82 \xed\xa0\x80 \xc0\xaf z");
    ASSERT_NOT_NULL(out);
    ASSERT_STREQ(out, "a\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xef\xbf\xbd \xef\xbf\xbd "
                      "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd \xef\xbf\xbd\xef\xbf\xbd z");
    free(out);
    ASSERT_NULL(hola_utf8_valid_dup(NULL));

    hola_message_t *m = hola_message_tool_result("c1", "run_command", "ok \xe2\x82");
    ASSERT_STREQ(m->content, "ok \xef\xbf\xbd");
    hola_message_free(m);
}

TEST(utf_sanitize_moves_cuts_to_character_boundaries) {
    const char *s = "a\xE2\x80\x94z";
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 2, HOLA_UTF_FLOOR), 1);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 3, HOLA_UTF_FLOOR), 1);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 2, HOLA_UTF_CEIL), 4);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 3, HOLA_UTF_CEIL), 4);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 1, HOLA_UTF_FLOOR), 1);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 4, HOLA_UTF_CEIL), 4);
    ASSERT_EQ(hola_utf8_sanitize(s, 5, 9, HOLA_UTF_CEIL), 5);
}

static const char *fixed_reply_text = "";

static int fixed_reply_mock_chat(hola_provider_t *p, const char *model,
                                 const hola_message_t *messages, const cJSON *tools,
                                 float temperature, unsigned max_tokens,
                                 hola_response_t **out_resp) {
    (void)p; (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    hola_response_t *r = hola_response_new();
    r->finish_reason = strdup("stop");
    r->content = strdup(fixed_reply_text);
    *out_resp = r;
    return 0;
}

static int fixed_reply_mock_chat_stream(hola_provider_t *p, const char *model,
                                        const hola_message_t *messages, const cJSON *tools,
                                        float temperature, unsigned max_tokens,
                                        hola_response_t **out_resp,
                                        void (*on_delta)(const char*, void*),
                                        void (*on_reasoning)(const char*, void*),
                                        void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return fixed_reply_mock_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_fixed_reply_mock_provider(void) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = fixed_reply_mock_chat,
        .chat_stream = fixed_reply_mock_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    return prov;
}

TEST(asks_user_heuristic) {
    ASSERT_FALSE(hola_response_asks_user(NULL));
    ASSERT_FALSE(hola_response_asks_user(""));
    ASSERT_TRUE(hola_response_asks_user(
        "I need to know what you want before I can build anything.\n\n"
        "1. **What should the language do?**\n"
        "2. **What syntax style do you prefer?**\n"
        "3. **Should it be compiled or interpreted?**\n"));
    ASSERT_TRUE(hola_response_asks_user("Which database should I use?"));
    ASSERT_TRUE(hola_response_asks_user("Which one? (the fast one?)\n"));
    ASSERT_FALSE(hola_response_asks_user("Done. All tests pass."));
    ASSERT_FALSE(hola_response_asks_user("Fixed the bug in foo()? No - it was in bar().\nAll done."));
    ASSERT_FALSE(hola_response_asks_user(
        "Here is the change:\n```c\nif (x) { /* why? */ }\n```\nAll done."));
    ASSERT_FALSE(hola_response_asks_user(
        "Look at this:\n```\nwhy?\nwhat?\n```\nDone."));

    ASSERT_FALSE(hola_response_asks_user("Why?\nBecause.\nDone."));
}

TEST(question_reply_is_answer_when_questions_allowed) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    fixed_reply_text = "What syntax style do you prefer?\n"
                       "1. **Should it be compiled or interpreted?**\n";
    hola_provider_t *prov = make_fixed_reply_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    hola_agent_set_allow_questions(agent, true);
    char *answer = NULL;
    int rc = hola_agent_run(agent, "I want to create a new programming language",
                            NULL, NULL, &answer);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(answer);
    ASSERT_STREQ(answer, fixed_reply_text);
    ASSERT_TRUE(hola_agent_last_turn_asked_user(agent));
    free(answer);

    fixed_reply_text = "Done.";
    answer = NULL;
    rc = hola_agent_run(agent, "thanks", NULL, NULL, &answer);
    ASSERT_FALSE(hola_agent_last_turn_asked_user(agent));
    free(answer);

    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(plain_statement_completes_the_run) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 4;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    fixed_reply_text = "Done.";
    hola_provider_t *prov = make_fixed_reply_mock_provider();
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    hola_agent_set_allow_questions(agent, true);
    char *answer = NULL;
    int rc = hola_agent_run(agent, "I want to create a new programming language",
                            NULL, NULL, &answer);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(answer);
    ASSERT_STREQ(answer, "Done.");
    ASSERT_FALSE(hola_agent_last_turn_asked_user(agent));
    free(answer);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

typedef struct { const char *tool; const char *args; } repeat_step_t;
typedef struct { const repeat_step_t *steps; unsigned n; unsigned i; } repeat_script_t;

static unsigned repeat_page_bytes = 1500;
static bool repeat_page_counter = false;
static unsigned repeat_page_dispatch = 0;
static unsigned repeat_bulk_dispatch = 0;
static unsigned repeat_bulk_bytes = 4000;

static hola_tool_result_t *repeat_fill_result(size_t n) {
    char *buf = malloc(n + 1);
    if (!buf) return hola_tool_result_new_success("");
    for (size_t i = 0; i < n; i++) buf[i] = (i % 40 == 39) ? '\n' : (char)('a' + (i % 26));
    buf[n] = '\0';
    hola_tool_result_t *r = hola_tool_result_new_success(buf);
    free(buf);
    return r;
}

static hola_tool_result_t *tool_repeat_page(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    repeat_page_dispatch++;
    if (!repeat_page_counter) return repeat_fill_result(repeat_page_bytes);
    char *buf = malloc(repeat_page_bytes + 64);
    int head = snprintf(buf, repeat_page_bytes + 64, "dispatch %u\n", repeat_page_dispatch);
    for (size_t i = (size_t)head; i < repeat_page_bytes; i++)
        buf[i] = (i % 40 == 39) ? '\n' : (char)('a' + (i % 26));
    buf[repeat_page_bytes] = '\0';
    hola_tool_result_t *r = hola_tool_result_new_success(buf);
    free(buf);
    return r;
}

static hola_tool_result_t *tool_repeat_bulk(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    repeat_bulk_dispatch++;
    char *buf = malloc(4096);
    int head = snprintf(buf, 4096, "bulk %u\n", repeat_bulk_dispatch);
    for (unsigned i = (unsigned)head; i < repeat_bulk_bytes; i++) buf[i] = (char)('x' + (i % 3));
    buf[repeat_bulk_bytes] = '\0';
    hola_tool_result_t *r = hola_tool_result_new_success(buf);
    free(buf);
    return r;
}

static hola_tool_result_t *tool_repeat_fail(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    char *buf = malloc(1501);
    memset(buf, 'e', 1500);
    buf[1500] = '\0';
    hola_tool_result_t *r = hola_tool_result_new_error(buf, 1);
    free(buf);
    return r;
}

static hola_tool_result_t *tool_repeat_tiny(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return repeat_fill_result(700);
}

static hola_tool_result_t *tool_repeat_context(const char *name, const cJSON *args,
                                              const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return repeat_fill_result(1500);
}

#define DELTA_LINE_BYTES 60

static void delta_line_text(char *dst, unsigned i) {
    int n = snprintf(dst, DELTA_LINE_BYTES + 1, "L%04u ", i);
    memset(dst + n, 'x', DELTA_LINE_BYTES - 1 - n);
    dst[DELTA_LINE_BYTES - 1] = '\n';
}

static char *delta_expected(unsigned first, unsigned last) {
    size_t n = (size_t)(last - first + 1) * DELTA_LINE_BYTES;
    char *s = malloc(n + 1);
    if (!s) return NULL;
    for (unsigned i = first; i <= last; i++)
        delta_line_text(s + (size_t)(i - first) * DELTA_LINE_BYTES, i);
    s[n] = '\0';
    return s;
}

static char *delta_make_file(unsigned lines) {
    char tmpl[] = "/tmp/hola_read_delta_XXXXXX";
    int fd = mkstemp(tmpl);
    if (fd < 0) return NULL;
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); return NULL; }
    char line[DELTA_LINE_BYTES + 1];
    for (unsigned i = 1; i <= lines; i++) {
        delta_line_text(line, i);
        fwrite(line, 1, DELTA_LINE_BYTES, f);
    }
    fclose(f);
    return strdup(tmpl);
}

static void delta_args(char *buf, size_t n, const char *path, unsigned off, unsigned lim) {
    snprintf(buf, n, "{\"path\":\"%s\",\"offset\":%u,\"limit\":%u}", path, off, lim);
}

static hola_tool_result_t *tool_delta_read(const char *name, const cJSON *args,
                                           const char *task_id, void *ud) {
    (void)name; (void)task_id; (void)ud;
    const cJSON *pj = cJSON_GetObjectItemCaseSensitive(args, "path");
    if (!cJSON_IsString(pj)) return hola_tool_result_new_error("path required", 0);
    const char *path = pj->valuestring;
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "fail")))
        return hola_tool_result_new_error("Error: test failure", 0);
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "grow"))) {
        FILE *g = fopen(path, "ab");
        if (g) {
            char line[DELTA_LINE_BYTES + 1];
            delta_line_text(line, 401);
            fwrite(line, 1, DELTA_LINE_BYTES, g);
            fclose(g);
        }
    }
    const cJSON *oj = cJSON_GetObjectItemCaseSensitive(args, "offset");
    const cJSON *lj = cJSON_GetObjectItemCaseSensitive(args, "limit");
    unsigned first = cJSON_IsNumber(oj) ? (unsigned)oj->valuedouble : 1;
    unsigned limit = cJSON_IsNumber(lj) ? (unsigned)lj->valuedouble : 200;

    FILE *f = fopen(path, "rb");
    if (!f) return hola_tool_result_new_error("Error: cannot open file for reading", 0);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    char *buf = malloc((size_t)size + 1);
    if (!buf) { fclose(f); return hola_tool_result_new_error("Error: out of memory", 0); }
    size_t n = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[n] = '\0';
    unsigned total = 0;
    for (size_t i = 0; i < n; i++) if (buf[i] == '\n') total++;
    if (first < 1 || first > total) { free(buf); return hola_tool_result_new_error("past end", 0); }
    unsigned last = first + limit - 1 > total ? total : first + limit - 1;

    size_t start = 0;
    unsigned ln = 1;
    while (ln < first) if (buf[start++] == '\n') ln++;
    size_t end = start;
    for (unsigned k = first; k <= last; k++) {
        while (end < n && buf[end] != '\n') end++;
        if (end < n) end++;
    }
    char head[512], marker[96];
    int hl = snprintf(head, sizeof(head), "=== %s (lines %u-%u; bytes %zu-%zu) ===\n",
                      path, first, last, start, end);
    if (last == total) snprintf(marker, sizeof(marker), "=== end of file ===");
    else snprintf(marker, sizeof(marker), "=== more: read_file offset=%u ===", last + 1);
    size_t body = end - start;
    char *out = malloc((size_t)hl + body + strlen(marker) + 1);
    if (!out) { free(buf); return hola_tool_result_new_error("Error: out of memory", 0); }
    memcpy(out, head, (size_t)hl);
    memcpy(out + hl, buf + start, body);
    strcpy(out + hl + body, marker);
    free(buf);
    hola_tool_result_t *r = hola_tool_result_new_success(out);
    free(out);
    return r;
}

static void register_repeat_tool(hola_tool_registry_t *reg, char *name,
                                 hola_tool_result_t *(*fn)(const char *, const cJSON *,
                                                           const char *, void *)) {
    cJSON *rp = cJSON_Parse("{\"type\":\"object\",\"properties\":{},\"required\":[]}");
    hola_tool_schema_t s = { .name = name, .description = "test read", .parameters = rp };
    hola_tool_registry_register(reg, name, "test", &s,
        &HOLA_TOOL_META(HOLA_TOOL_EFFECT_READ, HOLA_TOOL_RISK_LOW, false, false, false),
        fn, check_always, false, "📖", 0);
    cJSON_Delete(rp);
}

static int repeat_script_chat(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    repeat_script_t *st = (repeat_script_t *)p->base_url;
    hola_response_t *r = hola_response_new();
    if (st->i < st->n) {
        char id[32];
        snprintf(id, sizeof(id), "call%u", st->i + 1);
        cJSON *args = cJSON_Parse(st->steps[st->i].args);
        hola_tool_call_t *tc = hola_tool_call_new(id, st->steps[st->i].tool, args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->tools = tc;
        r->content = strdup("");
        st->i++;
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup("Done.");
    }
    *out_resp = r;
    return 0;
}

static int repeat_script_stream(hola_provider_t *p, const char *model,
                                const hola_message_t *messages, const cJSON *tools,
                                float temperature, unsigned max_tokens,
                                hola_response_t **out_resp,
                                void (*on_delta)(const char *, void *),
                                void (*on_reasoning)(const char *, void *),
                                void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return repeat_script_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_repeat_script_provider(const repeat_step_t *steps, unsigned n) {
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    static const hola_provider_vtable_t vt = {
        .chat = repeat_script_chat,
        .chat_stream = repeat_script_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    repeat_script_t *st = calloc(1, sizeof(*st));
    st->steps = steps;
    st->n = n;
    prov->base_url = (char *)st;
    return prov;
}

typedef struct {
    hola_tool_registry_t reg;
    hola_agent_config_t *cfg;
    hola_session_db_t *db;
    hola_provider_t *prov;
    hola_agent_t *agent;
} repeat_fixture_t;

static void repeat_fixture_open(repeat_fixture_t *fx, const repeat_step_t *steps, unsigned n) {
    hola_tool_registry_init(&fx->reg);
    register_repeat_tool(&fx->reg, "read_page", tool_repeat_page);
    register_repeat_tool(&fx->reg, "bulk_read", tool_repeat_bulk);
    register_repeat_tool(&fx->reg, "read_fail", tool_repeat_fail);
    register_repeat_tool(&fx->reg, "tiny_read", tool_repeat_tiny);
    register_repeat_tool(&fx->reg, "context_search", tool_repeat_context);
    register_repeat_tool(&fx->reg, "context_get", tool_repeat_context);
    register_repeat_tool(&fx->reg, "read_file", tool_delta_read);

    fx->cfg = hola_agent_config_default();
    fx->cfg->tools_enabled = true;
    fx->cfg->max_turns = 40;
    fx->cfg->max_tokens = 256;
    fx->cfg->compression_enabled = false;
    fx->cfg->skip_context_files = true;

    fx->db = hola_session_db_open(":memory:");
    fx->prov = make_repeat_script_provider(steps, n);
    fx->agent = hola_agent_create(fx->cfg, &fx->reg, fx->prov, fx->db);
}

static void repeat_fixture_run(repeat_fixture_t *fx) {
    char *result = NULL;
    int rc = hola_agent_run(fx->agent, "read the page and tell me what it says", NULL, NULL, &result);
    (void)rc;
    free(result);
}

static void repeat_fixture_close(repeat_fixture_t *fx) {
    hola_agent_destroy(fx->agent);
    hola_provider_destroy(fx->prov);
    hola_tool_registry_destroy(&fx->reg);
    hola_agent_config_free(fx->cfg);
    hola_session_db_close(fx->db);
}

static const hola_message_t *repeat_tool_msg(const hola_message_t *head, const char *id) {
    for (const hola_message_t *m = head; m; m = m->next)
        if (m->role == HOLA_ROLE_TOOL && m->tool_call_id && strcmp(m->tool_call_id, id) == 0)
            return m;
    return NULL;
}

static bool repeat_protocol_valid(const hola_message_t *head) {
    for (const hola_message_t *m = head; m; m = m->next) {
        if (m->role == HOLA_ROLE_TOOL) {
            bool found = false;
            for (const hola_message_t *a = head; a && a != m && !found; a = a->next) {
                if (a->role != HOLA_ROLE_ASSISTANT) continue;
                for (const hola_tool_call_t *tc = a->tool_calls; tc; tc = tc->next)
                    if (tc->id && m->tool_call_id && strcmp(tc->id, m->tool_call_id) == 0)
                        found = true;
            }
            if (!found) return false;
        }
        if (m->role == HOLA_ROLE_ASSISTANT)
            for (const hola_tool_call_t *tc = m->tool_calls; tc; tc = tc->next)
                if (!tc->id || !repeat_tool_msg(head, tc->id)) return false;
    }
    return true;
}

static bool is_repeat_stub(const hola_message_t *m) {
    return m && m->content && strncmp(m->content, "[unchanged:", 11) == 0;
}

TEST(identical_tool_result_is_stubbed_and_first_stays_intact) {
    static const repeat_step_t steps[] = {
        { "read_page", "{\"path\":\"src/page.c\",\"offset\":0}" },
        { "read_page", "{\"path\":\"src/page.c\",\"offset\":0}" },
    };
    repeat_page_bytes = 1500;
    repeat_page_counter = false;
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *first = repeat_tool_msg(head, "call1");
    const hola_message_t *second = repeat_tool_msg(head, "call2");
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(second);
    ASSERT_EQ(strlen(first->content), (size_t)1500);
    ASSERT_FALSE(is_repeat_stub(first));
    ASSERT_TRUE(is_repeat_stub(second));
    ASSERT_TRUE(strstr(second->content, "call1") != NULL);
    ASSERT_TRUE(strstr(second->content, "read_page") != NULL);
    ASSERT_TRUE(strstr(second->content, "src/page.c") != NULL);
    ASSERT_STREQ(second->name, "read_page");
    ASSERT_TRUE(repeat_protocol_valid(head));

    repeat_fixture_close(&fx);
}

TEST(different_bytes_on_repeat_get_full_content) {
    static const repeat_step_t steps[] = {
        { "read_page", "{\"path\":\"src/page.c\",\"offset\":0}" },
        { "read_page", "{\"path\":\"src/page.c\",\"offset\":0}" },
    };
    repeat_page_bytes = 1500;
    repeat_page_counter = true;
    repeat_page_dispatch = 0;
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *second = repeat_tool_msg(head, "call2");
    ASSERT_NOT_NULL(second);
    ASSERT_FALSE(is_repeat_stub(second));
    ASSERT_EQ(strlen(second->content), (size_t)1500);
    ASSERT_TRUE(strncmp(second->content, "dispatch 2\n", 11) == 0);
    ASSERT_TRUE(repeat_protocol_valid(head));

    repeat_page_counter = false;
    repeat_fixture_close(&fx);
}

TEST(third_identical_call_after_a_stub_gets_full_content) {
    static const repeat_step_t steps[] = {
        { "read_page", "{\"path\":\"src/page.c\"}" },
        { "read_page", "{\"path\":\"src/page.c\"}" },
        { "read_page", "{\"path\":\"src/page.c\"}" },
    };
    repeat_page_bytes = 1500;
    repeat_page_counter = false;
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 3);
    repeat_fixture_run(&fx);

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *second = repeat_tool_msg(head, "call2");
    const hola_message_t *third = repeat_tool_msg(head, "call3");
    ASSERT_NOT_NULL(second);
    ASSERT_NOT_NULL(third);
    ASSERT_TRUE(is_repeat_stub(second));
    ASSERT_FALSE(is_repeat_stub(third));
    ASSERT_EQ(strlen(third->content), (size_t)1500);
    ASSERT_TRUE(repeat_protocol_valid(head));

    repeat_fixture_close(&fx);
}

TEST(repeat_outside_newest_sixty_percent_gets_full_content) {

    static repeat_step_t steps[1 + 16 + 1];
    steps[0] = (repeat_step_t){ "read_page", "{\"path\":\"src/page.c\"}" };
    static char bulk_args[16][32];
    for (unsigned i = 0; i < 16; i++) {
        snprintf(bulk_args[i], sizeof(bulk_args[i]), "{\"n\":%u}", i);
        steps[1 + i] = (repeat_step_t){ "bulk_read", bulk_args[i] };
    }
    steps[17] = (repeat_step_t){ "read_page", "{\"path\":\"src/page.c\"}" };
    repeat_page_bytes = 1500;
    repeat_page_counter = false;
    repeat_bulk_dispatch = 0;
    repeat_bulk_bytes = 2000;
    setenv("HOLA_HOT_HISTORY_TOKENS", "10000", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 18);
    repeat_fixture_run(&fx);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
    repeat_bulk_bytes = 4000;

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *first = repeat_tool_msg(head, "call1");
    const hola_message_t *last = repeat_tool_msg(head, "call18");
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(last);
    ASSERT_FALSE(is_repeat_stub(last));
    ASSERT_EQ(strlen(last->content), (size_t)1500);
    ASSERT_TRUE(repeat_protocol_valid(head));

    repeat_fixture_close(&fx);
}

TEST(error_and_context_tool_results_are_never_stubbed) {
    static const repeat_step_t steps[] = {
        { "read_fail", "{}" },
        { "read_fail", "{}" },
        { "context_search", "{\"query\":\"page\"}" },
        { "context_search", "{\"query\":\"page\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" },
    };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 6);
    repeat_fixture_run(&fx);

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *fail2 = repeat_tool_msg(head, "call2");
    ASSERT_NOT_NULL(fail2);
    ASSERT_FALSE(is_repeat_stub(fail2));
    ASSERT_TRUE(strlen(fail2->content) >= 1500);
    ASSERT_TRUE(fail2->finish_reason && strcmp(fail2->finish_reason, "error") == 0);
    ASSERT_FALSE(is_repeat_stub(repeat_tool_msg(head, "call4")));
    ASSERT_FALSE(is_repeat_stub(repeat_tool_msg(head, "call6")));
    ASSERT_TRUE(repeat_protocol_valid(head));

    repeat_fixture_close(&fx);
}

TEST(short_results_are_never_stubbed) {
    static const repeat_step_t steps[] = {
        { "tiny_read", "{}" },
        { "tiny_read", "{}" },
    };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const hola_message_t *head = hola_agent_messages(fx.agent);
    const hola_message_t *second = repeat_tool_msg(head, "call2");
    ASSERT_NOT_NULL(second);
    ASSERT_FALSE(is_repeat_stub(second));
    ASSERT_EQ(strlen(second->content), (size_t)700);

    repeat_fixture_close(&fx);
}

TEST(repeat_stubs_can_be_disabled_by_env) {
    static const repeat_step_t steps[] = {
        { "read_page", "{\"path\":\"src/page.c\"}" },
        { "read_page", "{\"path\":\"src/page.c\"}" },
    };
    repeat_page_bytes = 1500;
    repeat_page_counter = false;
    setenv("HOLA_REPEAT_STUBS", "0", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);
    unsetenv("HOLA_REPEAT_STUBS");

    const hola_message_t *second = repeat_tool_msg(hola_agent_messages(fx.agent), "call2");
    ASSERT_NOT_NULL(second);
    ASSERT_FALSE(is_repeat_stub(second));
    ASSERT_EQ(strlen(second->content), (size_t)1500);

    repeat_fixture_close(&fx);
}

static unsigned repeat_chain_tokens(unsigned page_bytes, bool stubs_on) {
    static const repeat_step_t steps[] = {
        { "read_page", "{\"path\":\"src/page.c\"}" },
        { "read_page", "{\"path\":\"src/page.c\"}" },
    };
    repeat_page_bytes = page_bytes;
    repeat_page_counter = false;
    if (stubs_on) unsetenv("HOLA_REPEAT_STUBS");
    else setenv("HOLA_REPEAT_STUBS", "0", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);
    unsigned tokens = hola_estimate_chain_tokens(hola_agent_messages(fx.agent));
    repeat_fixture_close(&fx);
    unsetenv("HOLA_REPEAT_STUBS");
    return tokens;
}

TEST(repeat_stub_token_accounting) {
    unsigned on_1500 = repeat_chain_tokens(1500, true);
    unsigned off_1500 = repeat_chain_tokens(1500, false);
    unsigned on_6000 = repeat_chain_tokens(6000, true);
    unsigned off_6000 = repeat_chain_tokens(6000, false);
    printf("    repeat stubs: 1500-byte page chain tokens on=%u off=%u saved=%d; "
           "6000-byte page chain tokens on=%u off=%u saved=%d\n",
           on_1500, off_1500, (int)off_1500 - (int)on_1500,
           on_6000, off_6000, (int)off_6000 - (int)on_6000);

    ASSERT_TRUE(off_6000 >= on_6000);
    ASSERT_TRUE(off_6000 - on_6000 >= 1000);
    repeat_page_bytes = 1500;
}

static const hola_message_t *delta_msg(const hola_agent_t *agent, const char *id) {
    return repeat_tool_msg(hola_agent_messages(agent), id);
}

static const char *delta_text(const hola_agent_t *agent, const char *id) {
    const hola_message_t *m = delta_msg(agent, id);
    return m ? m->content : "";
}

static void delta_remove_file(char *path) {
    if (path) unlink(path);
    free(path);
}

TEST(read_delta_sends_only_the_unseen_lines) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    delta_args(a2, sizeof(a2), path, 1, 200);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const char *full = delta_text(fx.agent, "call1");
    ASSERT_TRUE(strstr(full, "(lines 1-120; bytes 0-7200) ===") != NULL);

    const char *d = delta_text(fx.agent, "call2");
    char header[1024];
    snprintf(header, sizeof(header),
             "=== %s (lines 121-200; bytes 7200-12000) ===\n"
             "[lines 1-120 of this page were already returned by call call1 and are still "
             "above; showing 121-200]\n", path);
    size_t hl = strlen(header);
    ASSERT_TRUE(strncmp(d, header, hl) == 0);
    char *expect = delta_expected(121, 200);
    ASSERT_NOT_NULL(expect);
    ASSERT_TRUE(strncmp(d + hl, expect, 80 * DELTA_LINE_BYTES) == 0);
    ASSERT_STREQ(d + hl + 80 * DELTA_LINE_BYTES, "=== more: read_file offset=201 ===");
    free(expect);
    ASSERT_TRUE(repeat_protocol_valid(hola_agent_messages(fx.agent)));

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_fully_seen_page_is_a_stub_with_continuation) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 200);
    delta_args(a2, sizeof(a2), path, 50, 101);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const char *s = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strncmp(s, "[unchanged:", 11) == 0);
    ASSERT_TRUE(strstr(s, "call1") != NULL);
    ASSERT_TRUE(strstr(s, "nothing new here") != NULL);
    const char *tail = "=== more: read_file offset=151 ===";
    size_t sl = strlen(s), tl = strlen(tail);
    ASSERT_TRUE(sl >= tl && strcmp(s + sl - tl, tail) == 0);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_no_overlap_sends_full_page) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 100);
    delta_args(a2, sizeof(a2), path, 101, 100);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const char *d = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(d, "(lines 101-200; bytes 6000-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d, "already returned") == NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_changed_file_sends_full_page) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[300];
    delta_args(a1, sizeof(a1), path, 1, 120);
    snprintf(a2, sizeof(a2),
             "{\"path\":\"%s\",\"offset\":1,\"limit\":200,\"grow\":true}", path);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const char *d = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(d, "(lines 1-200; bytes 0-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d, "already returned") == NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_spilled_or_old_coverage_sends_full_page) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a3[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    delta_args(a3, sizeof(a3), path, 1, 200);
    repeat_step_t steps[] = { { "read_file", a1 }, { "bulk_read", "{}" }, { "read_file", a3 } };
    setenv("HOLA_HOT_HISTORY_TOKENS", "1000", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 3);
    repeat_fixture_run(&fx);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");

    const char *d = delta_text(fx.agent, "call3");
    ASSERT_TRUE(strstr(d, "(lines 1-200; bytes 0-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d, "already returned") == NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_ignores_byte_offset_calls) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    snprintf(a2, sizeof(a2), "{\"path\":\"%s\",\"byte_offset\":7200,\"limit\":200}", path);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);

    const char *d = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(d, "(lines 1-200; bytes 0-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d, "already returned") == NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_never_touches_error_results) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[300], a3[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    snprintf(a2, sizeof(a2),
             "{\"path\":\"%s\",\"offset\":1,\"limit\":200,\"fail\":true}", path);
    delta_args(a3, sizeof(a3), path, 1, 200);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 }, { "read_file", a3 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 3);
    repeat_fixture_run(&fx);

    const char *e = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(e, "test failure") != NULL);
    ASSERT_TRUE(strstr(e, "=== ") == NULL);

    const char *d = delta_text(fx.agent, "call3");
    ASSERT_TRUE(strstr(d, "showing 121-200]") != NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_can_be_disabled_by_env) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    delta_args(a2, sizeof(a2), path, 1, 200);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 } };
    setenv("HOLA_READ_DELTA", "0", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 2);
    repeat_fixture_run(&fx);
    unsetenv("HOLA_READ_DELTA");

    const char *d = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(d, "(lines 1-200; bytes 0-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d, "already returned") == NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

TEST(read_delta_same_requested_page_again_is_sent_in_full) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a1[256], a2[256];
    delta_args(a1, sizeof(a1), path, 1, 120);
    delta_args(a2, sizeof(a2), path, 1, 200);
    repeat_step_t steps[] = { { "read_file", a1 }, { "read_file", a2 }, { "read_file", a2 },
                              { "read_file", a2 } };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 4);
    repeat_fixture_run(&fx);

    const char *d2 = delta_text(fx.agent, "call2");
    ASSERT_TRUE(strstr(d2, "showing 121-200]") != NULL);
    const char *d3 = delta_text(fx.agent, "call3");
    ASSERT_TRUE(strstr(d3, "(lines 1-200; bytes 0-12000) ===\n") != NULL);
    ASSERT_TRUE(strstr(d3, "already returned") == NULL);
    const char *d4 = delta_text(fx.agent, "call4");
    ASSERT_TRUE(strncmp(d4, "[unchanged:", 11) == 0);
    ASSERT_TRUE(strstr(d4, "call3") != NULL);

    repeat_fixture_close(&fx);
    delta_remove_file(path);
}

static unsigned delta_chain_read_tokens(const repeat_step_t *steps, unsigned n,
                                        const char *env_value, unsigned *calls_out) {
    if (env_value) setenv("HOLA_READ_DELTA", env_value, 1);
    else unsetenv("HOLA_READ_DELTA");

    setenv("HOLA_HOT_HISTORY_TOKENS", "1000000", 1);
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, n);
    repeat_fixture_run(&fx);
    unsetenv("HOLA_HOT_HISTORY_TOKENS");
    unsetenv("HOLA_READ_DELTA");
    unsigned total = 0, calls = 0;
    for (const hola_message_t *m = hola_agent_messages(fx.agent); m; m = m->next) {
        if (m->role == HOLA_ROLE_TOOL && m->name && strcmp(m->name, "read_file") == 0 &&
            m->content) {
            total += hola_estimate_tokens(m->content);
            calls++;
        }
    }
    if (calls_out) *calls_out = calls;
    repeat_fixture_close(&fx);
    return total;
}

TEST(read_delta_cuts_repeated_page_chain_tokens) {
    char *path = delta_make_file(400);
    ASSERT_NOT_NULL(path);
    char a[5][256];
    delta_args(a[0], sizeof(a[0]), path, 1, 120);
    delta_args(a[1], sizeof(a[1]), path, 1, 196);
    delta_args(a[2], sizeof(a[2]), path, 1, 200);
    delta_args(a[3], sizeof(a[3]), path, 1, 202);
    delta_args(a[4], sizeof(a[4]), path, 150, 94);
    repeat_step_t steps[] = {
        { "read_file", a[0] }, { "read_file", a[1] }, { "read_file", a[2] },
        { "read_file", a[3] }, { "read_file", a[4] },
    };
    unsigned calls_on = 0, calls_off = 0;
    unsigned on = delta_chain_read_tokens(steps, 5, NULL, &calls_on);
    unsigned off = delta_chain_read_tokens(steps, 5, "0", &calls_off);
    printf("    read deltas: read_file chain tokens on=%u off=%u (%u results) "
           "saved=%d (%.1f%%)\n",
           on, off, calls_on, (int)off - (int)on,
           off ? 100.0 * ((double)off - (double)on) / (double)off : 0.0);
    ASSERT_EQ(calls_on, 5u);
    ASSERT_EQ(calls_off, 5u);
    ASSERT_TRUE(on * 10 <= off * 6);

    delta_remove_file(path);
}

typedef struct { const char *text; const char *tool; } script_step_t;
typedef struct {
    const script_step_t *steps;
    unsigned n;
    unsigned calls;
} script_state_t;

static int script_chat(hola_provider_t *p, const char *model,
                       const hola_message_t *messages, const cJSON *tools,
                       float temperature, unsigned max_tokens,
                       hola_response_t **out_resp) {
    (void)model; (void)messages; (void)tools; (void)temperature; (void)max_tokens;
    script_state_t *st = (script_state_t *)p->base_url;
    unsigned i = st->calls < st->n ? st->calls : st->n - 1;
    hola_response_t *r = hola_response_new();
    if (st->steps[i].tool) {
        char id[32];
        snprintf(id, sizeof(id), "call%u", st->calls + 1);
        cJSON *args = cJSON_Parse("{}");
        r->tools = hola_tool_call_new(id, st->steps[i].tool, args);
        cJSON_Delete(args);
        r->finish_reason = strdup("tool_calls");
        r->content = strdup("");
    } else {
        r->finish_reason = strdup("stop");
        r->content = strdup(st->steps[i].text);
    }
    st->calls++;
    *out_resp = r;
    return 0;
}

static int script_chat_stream(hola_provider_t *p, const char *model,
                              const hola_message_t *messages, const cJSON *tools,
                              float temperature, unsigned max_tokens,
                              hola_response_t **out_resp,
                              void (*on_delta)(const char *, void *),
                              void (*on_reasoning)(const char *, void *),
                              void *userdata) {
    (void)on_delta; (void)on_reasoning; (void)userdata;
    return script_chat(p, model, messages, tools, temperature, max_tokens, out_resp);
}

static hola_provider_t *make_script_provider(const script_step_t *steps, unsigned n) {
    static const hola_provider_vtable_t vt = {
        .chat = script_chat,
        .chat_stream = script_chat_stream,
        .destroy = mock_destroy,
        .last_http_status = mock_last_status,
        .last_error = mock_last_err
    };
    hola_provider_t *prov = calloc(1, sizeof(*prov));
    prov->vt = &vt;
    prov->provider_name = strdup("mock");
    prov->model = strdup("mock-model");
    script_state_t *st = calloc(1, sizeof(*st));
    st->steps = steps;
    st->n = n;
    prov->base_url = (char *)st;
    return prov;
}

static hola_tool_result_t *script_tool_ok(const char *name, const cJSON *args,
                                          const char *task_id, void *ud) {
    (void)name; (void)args; (void)task_id; (void)ud;
    return hola_tool_result_new_success("ok");
}

static void script_register(hola_tool_registry_t *reg, const char *name,
                            hola_tool_effect_t effect, bool verify) {
    hola_tool_schema_t sc = { .name = (char *)name, .description = "scripted",
                              .parameters = cJSON_Parse("{\"type\":\"object\",\"properties\":{}}") };
    hola_tool_registry_register(reg, name, "test", &sc,
                                &HOLA_TOOL_META(effect, HOLA_TOOL_RISK_LOW, true, false, verify),
                                script_tool_ok, NULL, false, "*", 0);
    cJSON_Delete(sc.parameters);
}

static bool chain_has_control(const hola_message_t *head, const char *needle) {
    for (const hola_message_t *m = head; m; m = m->next)
        if (m->control && m->content && strstr(m->content, needle)) return true;
    return false;
}

static bool session_has_text(hola_session_db_t *db, const char *sid, const char *needle) {
    hola_message_t *loaded = hola_session_db_load_messages(db, sid, false);
    bool found = false;
    for (const hola_message_t *m = loaded; m; m = m->next)
        if (m->content && strstr(m->content, needle)) found = true;
    hola_message_chain_free(loaded);
    return found;
}

static double g_promise_prob = -1;
static int g_promise_asks;

static int promise_decider(const char *request, char **out, void *ud) {
    (void)ud;
    cJSON *req = cJSON_Parse(request);
    bool asked = req && cJSON_HasObjectItem(
        cJSON_GetObjectItemCaseSensitive(req, "questions"), "promise");
    cJSON_Delete(req);
    if (!asked || g_promise_prob < 0) return -1;
    g_promise_asks++;
    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"answers\":{\"promise\":{\"choice\":\"%s\",\"probabilities\":"
             "{\"promise\":%.2f,\"final\":%.2f}}}}",
             g_promise_prob >= 0.5 ? "promise" : "final",
             g_promise_prob, 1.0 - g_promise_prob);
    *out = strdup(buf);
    return 0;
}

static const script_step_t announce_once[] = {
    { "Acting now. Reading the guide...", NULL },
    { "The guide says the cache is per session.", NULL },
};

TEST(announced_step_gets_one_control_nudge_and_is_not_persisted) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_session_db_t *db = hola_session_db_open(":memory:");
    hola_provider_t *prov = make_script_provider(announce_once, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, db);
    ASSERT_NOT_NULL(agent);

    g_promise_prob = 0.9;
    g_promise_asks = 0;
    hola_decision_set_provider(promise_decider, NULL);
    char *result = NULL;
    int rc = hola_agent_run(agent, "explain how the guide caches data", NULL, NULL, &result);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strstr(result, "cache is per session") != NULL);
    ASSERT_EQ(st->calls, 2u);
    ASSERT_EQ(g_promise_asks, 1);
    ASSERT_TRUE(chain_has_control(hola_agent_messages(agent), "did not take it"));
    ASSERT_FALSE(session_has_text(db, hola_agent_session_id(agent), "did not take it"));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_session_db_close(db);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static const script_step_t announce_twice[] = {
    { "Acting now. Reading the guide...", NULL },
    { "Next I will check the config:", NULL },
    { "This reply must not be reached.", NULL },
};

TEST(second_announcement_ends_the_run_normally) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(announce_twice, 3);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    g_promise_prob = 0.9;
    hola_decision_set_provider(promise_decider, NULL);
    char *result = NULL;
    int rc = hola_agent_run(agent, "explain how the guide caches data", NULL, NULL, &result);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strcmp(result, "Next I will check the config:") == 0);
    ASSERT_EQ(st->calls, 2u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(promise_below_high_confidence_is_not_nudged) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(announce_once, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    g_promise_prob = 0.7;
    g_promise_asks = 0;
    hola_decision_set_provider(promise_decider, NULL);
    char *result = NULL;
    int rc = hola_agent_run(agent, "explain how the guide caches data", NULL, NULL, &result);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "Acting now. Reading the guide...");
    ASSERT_EQ(g_promise_asks, 1);
    ASSERT_EQ(st->calls, 1u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(promise_without_a_decider_is_an_answer) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(announce_once, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "explain how the guide caches data", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "Acting now. Reading the guide...");
    ASSERT_EQ(st->calls, 1u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static const script_step_t write_then_announce[] = {
    { NULL, "write_probe" },
    { "Acting now. Checking the result...", NULL },
};

TEST(no_promise_nudge_after_a_successful_side_effect) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "write_probe", HOLA_TOOL_EFFECT_PROJECT_WRITE, true);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(write_then_announce, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    g_promise_prob = 0.99;
    g_promise_asks = 0;
    hola_decision_set_provider(promise_decider, NULL);
    char *result = NULL;
    int rc = hola_agent_run(agent, "tidy the notes file", NULL, NULL, &result);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "Acting now. Checking the result...");
    ASSERT_EQ(st->calls, 2u);
    ASSERT_EQ(g_promise_asks, 0);
    ASSERT_FALSE(chain_has_control(hola_agent_messages(agent), "did not take it"));

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static const script_step_t ask_question[] = {
    { "Which port should the site use?", NULL },
};

TEST(question_reply_ends_the_run_completed) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(ask_question, 1);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "set up the website", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "Which port should the site use?");
    ASSERT_EQ(st->calls, 1u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static const script_step_t run_site[] = {
    { NULL, "run_command" },
    { "The site is running on http://localhost:8080.", NULL },
};

TEST(run_website_job_completes_after_start_and_report) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "run_command", HOLA_TOOL_EFFECT_SHELL_EXEC, false);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(run_site, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "run this website", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "The site is running on http://localhost:8080.");
    ASSERT_EQ(st->calls, 2u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

static const script_step_t commit_deploy[] = {
    { NULL, "run_command" },
    { "Committed and deployed.", NULL },
};

TEST(commit_and_deploy_run_does_not_repeat_the_side_effect) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "run_command", HOLA_TOOL_EFFECT_SHELL_EXEC, false);
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(commit_deploy, 2);
    script_state_t *st = (script_state_t *)prov->base_url;
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "commit and deploy", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_STREQ(result, "Committed and deployed.");
    ASSERT_EQ(st->calls, 2u);
    hola_run_summary_t summary;
    hola_agent_run_summary(agent, &summary);
    ASSERT_EQ(summary.commands, 1u);
    ASSERT_EQ(summary.commands_failed, 0u);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(run_summary_line_names_only_what_happened) {
    char *line = hola_run_summary_line(&(hola_run_summary_t){0});
    ASSERT_TRUE(line == NULL);

    const char *paths[] = { "src/index.css", ".gitignore", "README.md", "docs/a.md" };
    hola_run_summary_t s = {
        .files_changed = 4, .changed_paths = (const char *const *)paths,
        .changed_path_count = 4, .commands = 5, .commands_failed = 1,
        .plan_tasks = 3, .plan_done = 2, .plan_next = "Write\ttests\n now",
    };
    line = hola_run_summary_line(&s);
    ASSERT_NOT_NULL(line);
    ASSERT_STREQ(line, "files changed: 4 (src/index.css, .gitignore, README.md, +1 more) "
                       "\xc2\xb7 commands: 5 (1 failed) \xc2\xb7 plan: 2/3 done (next: Write tests  now)");
    free(line);

    hola_run_summary_t only_plan = { .plan_tasks = 3, .plan_done = 3 };
    line = hola_run_summary_line(&only_plan);
    ASSERT_STREQ(line, "plan: 3/3 done");
    free(line);

    hola_run_summary_t one_write = { .files_changed = 1 };
    line = hola_run_summary_line(&one_write);
    ASSERT_STREQ(line, "files changed: 1");
    free(line);
}

TEST(run_summary_reports_writes_and_failed_commands) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "write_probe", HOLA_TOOL_EFFECT_PROJECT_WRITE, true);
    script_register(&reg, "run_command", HOLA_TOOL_EFFECT_SHELL_EXEC, false);
    static const script_step_t steps[] = {
        { NULL, "write_probe" },
        { NULL, "run_command" },
        { "Done.", NULL },
    };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(steps, 3);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    ASSERT_EQ(hola_agent_run(agent, "tidy and check", NULL, NULL, &result), 0);
    hola_run_summary_t summary;
    hola_agent_run_summary(agent, &summary);

    ASSERT_EQ(summary.files_changed, 1u);
    ASSERT_EQ(summary.changed_path_count, 0u);
    ASSERT_EQ(summary.commands, 1u);
    ASSERT_EQ(summary.commands_failed, 0u);
    char *line = hola_run_summary_line(&summary);
    ASSERT_STREQ(line, "files changed: 1 \xc2\xb7 commands: 1");
    free(line);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(read_only_list_tasks_does_not_adopt_an_old_plan) {
    char root[] = "/tmp/hola-plan-adopt-XXXXXX";
    ASSERT_NOT_NULL(mkdtemp(root));
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "list_tasks", HOLA_TOOL_EFFECT_READ, false);
    static const script_step_t steps[] = {
        { NULL, "list_tasks" },
        { "Plan status reported.", NULL },
    };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 10;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    cfg->project_root = strdup(root);
    hola_provider_t *prov = make_script_provider(steps, 2);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    hola_task_plan_t *old = hola_task_plan_create("earlier request");
    hola_task_plan_add_task(old, "old step", NULL, 0, NULL);
    hola_task_plan_set_session(old, hola_agent_session_id(agent));
    ASSERT_EQ(hola_task_plan_save(root, old), 0);
    hola_task_plan_free(old);

    char *result = NULL;
    int rc = hola_agent_run(agent, "report the plan status", NULL, NULL, &result);
    ASSERT_EQ(rc, 0);
    ASSERT_NOT_NULL(result);
    ASSERT_TRUE(strcmp(result, "Plan status reported.") == 0);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(project_change_then_invalid_calls_stops_the_run) {
    hola_tool_registry_t reg;
    hola_tool_registry_init(&reg);
    script_register(&reg, "write_probe", HOLA_TOOL_EFFECT_PROJECT_WRITE, true);
    static const script_step_t steps[] = {
        { NULL, "write_probe" },
        { NULL, "no_such_tool" },
        { NULL, "no_such_tool" },
        { NULL, "no_such_tool" },
        { NULL, "no_such_tool" },
        { NULL, "no_such_tool" },
        { NULL, "no_such_tool" },
    };
    hola_agent_config_t *cfg = hola_agent_config_default();
    cfg->tools_enabled = true;
    cfg->max_turns = 20;
    cfg->max_tokens = 256;
    cfg->compression_enabled = false;
    cfg->skip_context_files = true;
    hola_provider_t *prov = make_script_provider(steps, 7);
    hola_agent_t *agent = hola_agent_create(cfg, &reg, prov, NULL);
    ASSERT_NOT_NULL(agent);

    char *result = NULL;
    int rc = hola_agent_run(agent, "Fix the typo in notes.txt", NULL, NULL, &result);
    ASSERT_NOT_NULL(result);
    ASSERT_EQ(rc, HOLA_AGENT_RUN_STOPPED);
    ASSERT_TRUE(strstr(result, "Stopped: ") != NULL);

    free(result);
    hola_agent_destroy(agent);
    hola_provider_destroy(prov);
    hola_tool_registry_destroy(&reg);
    hola_agent_config_free(cfg);
}

TEST(repeated_context_get_is_seen_by_the_loop_guard) {

    static const repeat_step_t steps[] = {
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
        { "context_get", "{\"id\":\"ctx1\"}" }, { "context_get", "{\"id\":\"ctx1\"}" },
    };
    repeat_fixture_t fx;
    repeat_fixture_open(&fx, steps, 12);
    repeat_fixture_run(&fx);
    ASSERT_TRUE(chain_has_control(hola_agent_messages(fx.agent), "repeat"));
    repeat_fixture_close(&fx);
}

int main(void) {
    RUN_TEST(announced_step_gets_one_control_nudge_and_is_not_persisted);
    RUN_TEST(second_announcement_ends_the_run_normally);
    RUN_TEST(promise_below_high_confidence_is_not_nudged);
    RUN_TEST(promise_without_a_decider_is_an_answer);
    RUN_TEST(no_promise_nudge_after_a_successful_side_effect);
    RUN_TEST(question_reply_ends_the_run_completed);
    RUN_TEST(run_website_job_completes_after_start_and_report);
    RUN_TEST(commit_and_deploy_run_does_not_repeat_the_side_effect);
    RUN_TEST(run_summary_line_names_only_what_happened);
    RUN_TEST(run_summary_reports_writes_and_failed_commands);
    RUN_TEST(read_only_list_tasks_does_not_adopt_an_old_plan);
    RUN_TEST(project_change_then_invalid_calls_stops_the_run);
    RUN_TEST(repeated_context_get_is_seen_by_the_loop_guard);
    RUN_TEST(asks_user_heuristic);
    RUN_TEST(question_reply_is_answer_when_questions_allowed);
    RUN_TEST(plain_statement_completes_the_run);
    RUN_TEST(utf8_valid_dup_replaces_only_ill_formed_sequences);
    RUN_TEST(utf_sanitize_moves_cuts_to_character_boundaries);
    RUN_TEST(truncated_tool_result_stays_valid_utf8);
    RUN_TEST(compression_keeps_tool_protocol_groups_atomic);
    RUN_TEST(short_continuation_keeps_immediate_exchange_hot);
    RUN_TEST(decision_model_lowers_reasoning_only_when_confident);
    RUN_TEST(laya_tool_routing_omits_only_confident_conversation);
    RUN_TEST(laya_tool_routing_keeps_history_and_recovers_full_catalog);
    RUN_TEST(laya_tool_routing_social_second_opinion_is_bounded);
    RUN_TEST(stale_plan_is_not_shown_until_a_plan_tool_is_used);
    RUN_TEST(context_search_recovers_user_request_from_session_db);
    RUN_TEST(tool_call_drafted_inside_thinking_is_not_executed);
    RUN_TEST(real_tool_call_after_thinking_still_runs);
    RUN_TEST(request_budget_does_not_charge_builtin_tool_schemas);
    RUN_TEST(request_budget_defaults_to_16k_capped_by_the_window);
    RUN_TEST(profile_request_budget_can_raise_the_ceiling);
    RUN_TEST(profile_request_budget_caps_the_prompt);
    RUN_TEST(request_budget_env_override_wins);
    RUN_TEST(request_budget_override_cannot_exceed_model_window);
    RUN_TEST(request_budget_blocks_oversized_input_including_frame);
    RUN_TEST(default_request_ceiling_yields_to_the_model_window_but_explicit_ceilings_do_not);
    RUN_TEST(spill_is_batched_so_the_prefix_stays_stable);
    RUN_TEST(hot_history_retains_latest_mutation_until_verified);
    RUN_TEST(compression_preserves_late_outcomes_after_large_logs);
    RUN_TEST(simple_run_with_tool);
    RUN_TEST(switched_off_toolset_refuses_a_call_by_name);
    RUN_TEST(switching_one_server_on_splits_a_disabled_family);
    RUN_TEST(tool_selector_routes_once_per_turn_and_keeps_its_window);
    RUN_TEST(confirmation_question_is_final_not_nudged_past);
    RUN_TEST(monitor_idle_cycle_is_accepted_as_an_answer);
    RUN_TEST(monitor_idle_cycle_is_accepted_when_not_required);
    RUN_TEST(require_completing_action_still_rejects_truly_empty_output);
    RUN_TEST(wrapped_mcp_error_is_caught_by_repeat_call_guard);
    RUN_TEST(unannotated_tool_spin_is_detected_not_run_to_max_turns);
    RUN_TEST(plan_text_reply_is_a_final_answer);
    RUN_TEST(plan_text_reply_on_later_turn_is_final);
    RUN_TEST(reset_and_interrupt);
    RUN_TEST(queued_images_are_accepted_and_rejected_like_message_images);
    RUN_TEST(image_loader_accepts_png_magic_and_rejects_text);
    RUN_TEST(images_are_validated_before_the_run_starts);
    RUN_TEST(budget_json_tracks_tokens);
    RUN_TEST(truncated_tool_call_is_retried_not_dispatched_empty);
    RUN_TEST(length_truncation_recovers);
    RUN_TEST(repeated_invalid_mutating_tool_stops_without_dispatch);
    RUN_TEST(unknown_tool_call_suggests_real_tool);
    RUN_TEST(empty_content_with_reasoning_stops_the_run);
    RUN_TEST(tools_disabled_accepts_content_despite_plan_reasoning);
    RUN_TEST(plan_then_empty_stall_stops_the_run);
    RUN_TEST(xml_tool_call_in_content_gets_dispatched);
    RUN_TEST(xml_tool_call_ignored_when_tools_disabled);
    RUN_TEST(json_tool_call_in_content_gets_dispatched);
    RUN_TEST(qwen_tool_call_in_content_gets_dispatched);
    RUN_TEST(invalid_followup_after_success_stops_with_the_write_kept);
    RUN_TEST(final_response_stops_after_tool_call);
    RUN_TEST(final_response_with_pending_tools_stops_immediately);
    RUN_TEST(max_turns_after_success_stops_at_the_limit);
    RUN_TEST(session_search_registers_with_read_metadata);
    RUN_TEST(session_search_defaults_to_current_session);
    RUN_TEST(session_list_recent_reports_message_count);
    RUN_TEST(read_only_advisory_final_answer_succeeds);
    RUN_TEST(custom_project_write_then_turn_limit_stops);
    RUN_TEST(plan_write_does_not_count_as_project_edit);
    RUN_TEST(skill_write_then_turn_limit_stops);
    RUN_TEST(skill_write_does_not_complete_project_task);
    RUN_TEST(external_write_does_not_complete_project_task);
    RUN_TEST(external_write_then_turn_limit_keeps_completed_action);
    RUN_TEST(failed_external_write_does_not_count_as_completion);
    RUN_TEST(requires_verification_is_propagated_to_run_result);
    RUN_TEST(repeated_read_only_triggers_generic_nudge);
    RUN_TEST(hpl_frame_rides_each_request_and_never_stays_in_history);
    RUN_TEST(hpl_frame_advertises_plan_only_when_its_schema_is_sent);
    RUN_TEST(hpl_frame_can_be_disabled);
    RUN_TEST(hpl_frame_is_rebuilt_when_a_session_resumes);
    RUN_TEST(hpl_frame_rebuild_marks_invalid_calls_as_errors);
    RUN_TEST(read_loop_never_writes_without_working_set);
    RUN_TEST(spilled_reread_is_pinned_and_run_reaches_write);
    RUN_TEST(read_tracking_distinguishes_pages_and_normalizes_defaults);
    RUN_TEST(spilled_rerun_of_any_read_only_tool_is_pinned);
    RUN_TEST(tiny_working_set_cap_keeps_history_valid);
    RUN_TEST(interrupted_tool_batch_does_not_brick_the_session);
    RUN_TEST(conversation_spine_keeps_turns_and_replies_but_not_bulk_or_nudges);
    RUN_TEST(suggested_command_without_fake_output_is_accepted);
    RUN_TEST(identical_tool_result_is_stubbed_and_first_stays_intact);
    RUN_TEST(different_bytes_on_repeat_get_full_content);
    RUN_TEST(third_identical_call_after_a_stub_gets_full_content);
    RUN_TEST(repeat_outside_newest_sixty_percent_gets_full_content);
    RUN_TEST(error_and_context_tool_results_are_never_stubbed);
    RUN_TEST(short_results_are_never_stubbed);
    RUN_TEST(repeat_stubs_can_be_disabled_by_env);
    RUN_TEST(repeat_stub_token_accounting);
    RUN_TEST(read_delta_sends_only_the_unseen_lines);
    RUN_TEST(read_delta_fully_seen_page_is_a_stub_with_continuation);
    RUN_TEST(read_delta_no_overlap_sends_full_page);
    RUN_TEST(read_delta_changed_file_sends_full_page);
    RUN_TEST(read_delta_spilled_or_old_coverage_sends_full_page);
    RUN_TEST(read_delta_ignores_byte_offset_calls);
    RUN_TEST(read_delta_never_touches_error_results);
    RUN_TEST(read_delta_can_be_disabled_by_env);
    RUN_TEST(read_delta_same_requested_page_again_is_sent_in_full);
    RUN_TEST(read_delta_cuts_repeated_page_chain_tokens);
    return REPORT();
}
