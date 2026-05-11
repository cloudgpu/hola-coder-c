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

#include "hola/message.h"
#include "test_framework.h"
#include "hola/hola.h"

#include <string.h>

TEST(roles) {
    ASSERT_STREQ(hola_role_str(HOLA_ROLE_SYSTEM), "system");
    ASSERT_STREQ(hola_role_str(HOLA_ROLE_USER), "user");
    ASSERT_STREQ(hola_role_str(HOLA_ROLE_ASSISTANT), "assistant");
    ASSERT_STREQ(hola_role_str(HOLA_ROLE_TOOL), "tool");
    ASSERT_TRUE(hola_role_from_str("user") == HOLA_ROLE_USER);
    ASSERT_TRUE(hola_role_from_str("assistant") == HOLA_ROLE_ASSISTANT);
    ASSERT_TRUE(hola_role_from_str("tool") == HOLA_ROLE_TOOL);
    ASSERT_TRUE(hola_role_from_str("system") == HOLA_ROLE_SYSTEM);
    ASSERT_TRUE(hola_role_from_str("foo") == HOLA_ROLE_USER);
}

TEST(new_free) {
    hola_message_t *m = hola_message_new(HOLA_ROLE_USER, "hello");
    ASSERT_NOT_NULL(m);
    ASSERT_TRUE(m->role == HOLA_ROLE_USER);
    ASSERT_STREQ(m->content, "hello");
    ASSERT_NULL(m->tool_call_id);
    ASSERT_NULL(m->name);
    ASSERT_NULL(m->tool_calls);
    ASSERT_NULL(m->prev);
    ASSERT_NULL(m->next);
    hola_message_free(m);
}

TEST(tool_result) {
    hola_message_t *m = hola_message_tool_result("tc1", "ls", "file1\nfile2");
    ASSERT_NOT_NULL(m);
    ASSERT_TRUE(m->role == HOLA_ROLE_TOOL);
    ASSERT_STREQ(m->tool_call_id, "tc1");
    ASSERT_STREQ(m->name, "ls");
    ASSERT_STREQ(m->content, "file1\nfile2");
    hola_message_free(m);
}

TEST(chain_len_append) {
    hola_message_t *m1 = hola_message_new(HOLA_ROLE_USER, "u1");
    hola_message_t *m2 = hola_message_new(HOLA_ROLE_ASSISTANT, "a1");
    hola_message_t *m3 = hola_message_new(HOLA_ROLE_USER, "u2");

    hola_message_t *tail = hola_message_chain_append(m1, m2);
    ASSERT_NOT_NULL(tail);
    ASSERT_STREQ(tail->content, "a1");
    ASSERT_TRUE(m1->next == m2);
    ASSERT_TRUE(m2->prev == m1);

    tail = hola_message_chain_append(tail, m3);
    ASSERT_STREQ(tail->content, "u2");
    ASSERT_TRUE(hola_message_chain_len(m1) == 3);
    ASSERT_TRUE(hola_message_chain_tail(m1) == m3);

    hola_message_chain_free(m1);
}

TEST(splice) {

    hola_message_t *m1 = hola_message_new(HOLA_ROLE_SYSTEM, "s");
    hola_message_t *m2 = hola_message_new(HOLA_ROLE_USER, "u");
    hola_message_t *m3 = hola_message_new(HOLA_ROLE_ASSISTANT, "a");
    hola_message_t *m4 = hola_message_new(HOLA_ROLE_USER, "u2");
    m1->next = m2; m2->prev = m1;
    m2->next = m3; m3->prev = m2;
    m3->next = m4; m4->prev = m3;

    hola_message_t *det = hola_message_chain_splice(m2, m3);
    ASSERT_NOT_NULL(det);
    ASSERT_TRUE(det == m2);
    ASSERT_TRUE(m1->next == m4);
    ASSERT_TRUE(m4->prev == m1);
    ASSERT_NULL(m2->prev);
    ASSERT_TRUE(m2->next == m3);
    ASSERT_TRUE(m3->prev == m2);
    ASSERT_NULL(m3->next);

    hola_message_t *tail = hola_message_chain_tail(m1);
    hola_message_chain_append(tail, det);

    ASSERT_TRUE(hola_message_chain_len(m1) == 4);
    hola_message_chain_free(m1);
}

TEST(control_flag_survives_dup) {
    hola_message_t *nudge = hola_message_new(HOLA_ROLE_USER, "keep going");
    nudge->control = true;
    hola_message_t *copy = hola_message_dup(nudge);
    ASSERT_NOT_NULL(copy);
    ASSERT_EQ(copy->role, HOLA_ROLE_USER);
    ASSERT_TRUE(copy->control);

    hola_message_t *plain = hola_message_new(HOLA_ROLE_USER, "real request");
    hola_message_t *plain_copy = hola_message_dup(plain);
    ASSERT_NOT_NULL(plain_copy);
    ASSERT_FALSE(plain_copy->control);

    hola_message_free(copy);
    hola_message_free(plain_copy);
    hola_message_free(plain);
    hola_message_free(nudge);
}

TEST(dup) {
    hola_message_t *orig = hola_message_new(HOLA_ROLE_ASSISTANT, "answer");
    orig->reasoning = strdup("thinking");
    orig->finish_reason = strdup("stop");

    hola_message_t *copy = hola_message_dup(orig);
    ASSERT_NOT_NULL(copy);
    ASSERT_STREQ(copy->content, "answer");
    ASSERT_STREQ(copy->reasoning, "thinking");
    ASSERT_STREQ(copy->finish_reason, "stop");
    ASSERT_TRUE(copy != orig);
    ASSERT_NULL(copy->prev);
    ASSERT_NULL(copy->next);

    hola_message_free(orig);
    hola_message_free(copy);
}

TEST(chain_dup) {
    hola_message_t *m1 = hola_message_new(HOLA_ROLE_USER, "q");
    hola_message_t *m2 = hola_message_new(HOLA_ROLE_ASSISTANT, "r");
    m1->next = m2; m2->prev = m1;

    hola_message_t *d = hola_message_chain_dup(m1);
    ASSERT_TRUE(hola_message_chain_len(d) == 2);
    ASSERT_STREQ(d->content, "q");
    ASSERT_STREQ(d->next->content, "r");
    ASSERT_TRUE(d->next->prev == d);

    hola_message_chain_free(m1);
    hola_message_chain_free(d);
}

int main(void) {
    RUN_TEST(roles);
    RUN_TEST(new_free);
    RUN_TEST(tool_result);
    RUN_TEST(chain_len_append);
    RUN_TEST(splice);
    RUN_TEST(dup);
    RUN_TEST(control_flag_survives_dup);
    RUN_TEST(chain_dup);
    return REPORT();
}
