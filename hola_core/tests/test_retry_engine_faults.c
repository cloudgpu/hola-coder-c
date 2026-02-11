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

TEST(circular_fallback_chain_never_terminates) {

    hola_failover_node_t *a = hola_failover_node_new("p1", "m1", NULL, NULL, NULL);
    hola_failover_node_t *b = hola_failover_node_new("p2", "m2", NULL, NULL, NULL);
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    a->next = b;
    b->next = a;

    hola_retry_state_t rs;
    hola_retry_state_init(&rs,  1,  0, a);

    int iters = 0;
    while (hola_retry_state_advance(&rs, HOLA_ERR_UNKNOWN) && iters < 20) {
        iters++;
    }

    ASSERT_EQ(iters, 20);

    a->next = NULL;
    b->next = NULL;
    hola_failover_chain_free(a);
    hola_failover_chain_free(b);
}

TEST(an_abort_verdict_is_not_retried) {
    hola_retry_state_t rs;
    hola_retry_state_init(&rs,  5,  1, NULL);
    ASSERT_FALSE(hola_retry_state_advance(&rs, HOLA_ERR_BILLING));
    ASSERT_EQ(rs.attempt, 0);
    ASSERT_TRUE(hola_retry_state_advance(&rs, HOLA_ERR_UNKNOWN));
}

int main(void) {
    RUN_TEST(circular_fallback_chain_never_terminates);
    RUN_TEST(an_abort_verdict_is_not_retried);
    return REPORT();
}
