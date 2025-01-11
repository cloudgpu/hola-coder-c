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

#ifndef HOLA_RETRY_ENGINE_H
#define HOLA_RETRY_ENGINE_H

#include "error_classifier.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

unsigned hola_backoff_delay_ms(unsigned attempt,
                                  unsigned base_ms,
                                  unsigned max_ms);

typedef struct hola_failover_node {
    char *provider_name;
    char *model;
    char *base_url;
    char *api_key;
    char *api_mode;
    struct hola_failover_node *next;
} hola_failover_node_t;

hola_failover_node_t *hola_failover_node_new(const char *provider,
                                                  const char *model,
                                                  const char *base_url,
                                                  const char *api_key,
                                                  const char *api_mode);
void hola_failover_node_free(hola_failover_node_t *node);
void hola_failover_chain_free(hola_failover_node_t *head);

typedef struct hola_retry_state {
    unsigned max_retries;
    unsigned attempt;
    unsigned max_compressions;
    unsigned compression_attempt;
    hola_failover_node_t *failover_chain;
    hola_failover_node_t *current_failover;
} hola_retry_state_t;

void hola_retry_state_init(hola_retry_state_t *rs,
                              unsigned max_retries,
                              unsigned max_compressions,
                              hola_failover_node_t *failover_chain);

bool hola_retry_state_advance(hola_retry_state_t *rs,
                                 hola_error_category_t err);

#ifdef __cplusplus
}
#endif

#endif
