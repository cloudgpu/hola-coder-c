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

#include "test_framework.h"
#include "hola/decision.h"

#include <stdlib.h>
#include <string.h>

static char g_request[2048];
static const char *g_reply;

static int fake_decider(const char *request_json, char **result_json, void *userdata) {
    (void)userdata;
    snprintf(g_request, sizeof(g_request), "%s", request_json);
    if (!g_reply) return -1;
    *result_json = strdup(g_reply);
    return 0;
}

static const char *const kCriteria[] = { "yes", "it is", "no", "it is not", NULL, NULL };

TEST(no_decider_returns_null) {
    hola_decision_set_provider(NULL, NULL);
    cJSON *state = cJSON_CreateString("s");
    ASSERT_TRUE(hola_decision_question(state, "q", "choice", "?", kCriteria) == NULL);
    cJSON_Delete(state);
}

TEST(request_carries_state_question_and_criteria) {
    g_reply = "[{\"answers\":{\"q\":{\"choice\":\"yes\"}}}]";
    hola_decision_set_provider(fake_decider, NULL);
    cJSON *state = cJSON_CreateString("a \"quoted\" line\n");
    cJSON *ans = hola_decision_question(state, "q", "choice", "Is it?", kCriteria);
    cJSON_Delete(state);
    hola_decision_set_provider(NULL, NULL);
    ASSERT_NOT_NULL(ans);
    cJSON_Delete(ans);

    cJSON *req = cJSON_Parse(g_request);
    ASSERT_NOT_NULL(req);
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(req, "state");
    ASSERT_TRUE(cJSON_IsString(st));
    ASSERT_STREQ(st->valuestring, "a \"quoted\" line\n");
    const cJSON *q = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(req, "questions"), "q");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(q, "type")->valuestring, "choice");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(q, "instructions")->valuestring, "Is it?");
    const cJSON *crit = cJSON_GetObjectItemCaseSensitive(q, "criteria");
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(crit, "no")->valuestring, "it is not");
    cJSON_Delete(req);
}

TEST(answer_is_returned_for_object_and_array_replies) {
    cJSON *state = cJSON_CreateString("s");
    hola_decision_set_provider(fake_decider, NULL);

    g_reply = "{\"answers\":{\"q\":{\"choice\":\"no\",\"probabilities\":{\"no\":0.9}}}}";
    cJSON *ans = hola_decision_question(state, "q", "choice", "?", kCriteria);
    ASSERT_NOT_NULL(ans);
    ASSERT_STREQ(cJSON_GetObjectItemCaseSensitive(ans, "choice")->valuestring, "no");
    cJSON_Delete(ans);

    g_reply = "[{\"answers\":{\"q\":{\"noul\":0.25}}}]";
    ans = hola_decision_question(state, "q", "noul", "?", kCriteria);
    ASSERT_NOT_NULL(ans);
    ASSERT_TRUE(cJSON_GetObjectItemCaseSensitive(ans, "noul")->valuedouble == 0.25);
    cJSON_Delete(ans);

    hola_decision_set_provider(NULL, NULL);
    cJSON_Delete(state);
}

TEST(declined_or_malformed_reply_returns_null) {
    cJSON *state = cJSON_CreateString("s");
    hola_decision_set_provider(fake_decider, NULL);

    g_reply = NULL;
    ASSERT_TRUE(hola_decision_question(state, "q", "choice", "?", kCriteria) == NULL);
    g_reply = "not json";
    ASSERT_TRUE(hola_decision_question(state, "q", "choice", "?", kCriteria) == NULL);
    g_reply = "[{\"answers\":{\"other\":{}}}]";
    ASSERT_TRUE(hola_decision_question(state, "q", "choice", "?", kCriteria) == NULL);

    hola_decision_set_provider(NULL, NULL);
    cJSON_Delete(state);
}

int main(void) {
    RUN_TEST(no_decider_returns_null);
    RUN_TEST(request_carries_state_question_and_criteria);
    RUN_TEST(answer_is_returned_for_object_and_array_replies);
    RUN_TEST(declined_or_malformed_reply_returns_null);
    return REPORT();
}
