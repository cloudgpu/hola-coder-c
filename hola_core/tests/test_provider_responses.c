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

#include "hola/provider.h"
#include "hola/message.h"
#include "cJSON.h"
#include "test_framework.h"

static cJSON *find_by_call_id(cJSON *input, const char *type, const char *call_id) {
    cJSON *item;
    cJSON_ArrayForEach(item, input) {
        cJSON *t = cJSON_GetObjectItemCaseSensitive(item, "type");
        cJSON *c = cJSON_GetObjectItemCaseSensitive(item, "call_id");
        if (cJSON_IsString(t) && !strcmp(t->valuestring, type) &&
            cJSON_IsString(c) && !strcmp(c->valuestring, call_id)) {
            return item;
        }
    }
    return NULL;
}

TEST(matched_pair_round_trips) {
    hola_message_t *sys = hola_message_new(HOLA_ROLE_SYSTEM, "you are helpful");
    hola_message_t *user = hola_message_new(HOLA_ROLE_USER, "list files");
    hola_message_t *asst = hola_message_new(HOLA_ROLE_ASSISTANT, NULL);
    asst->tool_calls = hola_tool_call_new("call_A", "list_dir", NULL);
    hola_message_t *result = hola_message_tool_result("call_A", "a.c\nb.c\n", "list_dir");

    sys->next = user; user->prev = sys;
    user->next = asst; asst->prev = user;
    asst->next = result; result->prev = asst;

    char *instructions = NULL;
    cJSON *input = hola_provider_build_responses_input(sys, &instructions);

    ASSERT_NOT_NULL(find_by_call_id(input, "function_call", "call_A"));
    ASSERT_NOT_NULL(find_by_call_id(input, "function_call_output", "call_A"));

    cJSON_Delete(input);
    free(instructions);
    hola_message_chain_free(sys);
}

TEST(orphaned_tool_result_is_dropped) {
    hola_message_t *sys = hola_message_new(HOLA_ROLE_SYSTEM, "you are helpful");
    hola_message_t *user = hola_message_new(HOLA_ROLE_USER, "list files");
    hola_message_t *summary = hola_message_new(HOLA_ROLE_ASSISTANT,
                                               "summary: explored the project");
    hola_message_t *orphan = hola_message_tool_result("call_orphan", "a.c\nb.c\n", "list_dir");

    sys->next = user; user->prev = sys;
    user->next = summary; summary->prev = user;
    summary->next = orphan; orphan->prev = summary;

    char *instructions = NULL;
    cJSON *input = hola_provider_build_responses_input(sys, &instructions);

    ASSERT_NULL(find_by_call_id(input, "function_call_output", "call_orphan"));
    ASSERT_NULL(find_by_call_id(input, "function_call", "call_orphan"));

    cJSON_Delete(input);
    free(instructions);
    hola_message_chain_free(sys);
}

TEST(unanswered_tool_call_is_dropped) {
    hola_message_t *sys = hola_message_new(HOLA_ROLE_SYSTEM, "you are helpful");
    hola_message_t *asst = hola_message_new(HOLA_ROLE_ASSISTANT, NULL);
    asst->tool_calls = hola_tool_call_new("call_pending", "run_command", NULL);
    sys->next = asst; asst->prev = sys;

    char *instructions = NULL;
    cJSON *input = hola_provider_build_responses_input(sys, &instructions);

    ASSERT_NULL(find_by_call_id(input, "function_call", "call_pending"));

    cJSON_Delete(input);
    free(instructions);
    hola_message_chain_free(sys);
}

int main(void) {
    RUN_TEST(matched_pair_round_trips);
    RUN_TEST(orphaned_tool_result_is_dropped);
    RUN_TEST(unanswered_tool_call_is_dropped);
    return REPORT();
}
