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

#ifndef HOLA_KNOWLEDGE_GRAPH_H
#define HOLA_KNOWLEDGE_GRAPH_H

#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HOLA_GRAPH_NODE_FILE    = 0,
    HOLA_GRAPH_NODE_DIR,
    HOLA_GRAPH_NODE_FUNC,
    HOLA_GRAPH_NODE_STRUCT,
    HOLA_GRAPH_NODE_TYPE,
    HOLA_GRAPH_NODE_MACRO,
    HOLA_GRAPH_NODE_VAR,
    HOLA_GRAPH_NODE_SKILL,
    HOLA_GRAPH_NODE_TOOL,
    HOLA_GRAPH_NODE_PLUGIN,
    HOLA_GRAPH_NODE_TEST,
    HOLA_GRAPH_NODE_TASK,
    HOLA_GRAPH_NODE_CONCEPT,
    HOLA_GRAPH_NODE_EXTERN
} hola_graph_node_type_t;

typedef enum {
    HOLA_GRAPH_PRED_DEFINES      = 0,
    HOLA_GRAPH_PRED_DECLARES,
    HOLA_GRAPH_PRED_CALLS,
    HOLA_GRAPH_PRED_USES,
    HOLA_GRAPH_PRED_CONTAINS,
    HOLA_GRAPH_PRED_DEPENDS_ON,
    HOLA_GRAPH_PRED_IMPLEMENTS,
    HOLA_GRAPH_PRED_TESTS,
    HOLA_GRAPH_PRED_RELATES_TO,
    HOLA_GRAPH_PRED_IMPORTS,
    HOLA_GRAPH_PRED_OVERRIDES,
    HOLA_GRAPH_PRED_TRIGGERS,
    HOLA_GRAPH_PRED_DOCUMENTS,
    HOLA_GRAPH_PRED_CONFIGURES,
    HOLA_GRAPH_PRED_MAPS_TO
} hola_graph_predicate_t;

typedef struct hola_graph_attr {
    char *key;
    char *value;
} hola_graph_attr_t;

typedef struct hola_graph_node {
    unsigned id;
    hola_graph_node_type_t type;
    char *name;
    char *file;
    unsigned line;
    char *sig;
    char hash[9];

    hola_graph_attr_t *attrs;
    size_t attr_count;

    double relevance;
} hola_graph_node_t;

typedef struct hola_graph_edge {
    unsigned subject;
    hola_graph_predicate_t predicate;
    unsigned object;
} hola_graph_edge_t;

#define HOLA_GRAPH_DEFAULT_MAX_NODES  512
#define HOLA_GRAPH_DEFAULT_MAX_EDGES  2048
#define HOLA_GRAPH_SCHEMA_VERSION     2

typedef struct hola_knowledge_graph {
    hola_graph_node_t *nodes;
    size_t node_count;
    size_t node_capacity;

    hola_graph_edge_t *edges;
    size_t edge_count;
    size_t edge_capacity;

    unsigned next_id;
    unsigned version;
} hola_knowledge_graph_t;

hola_knowledge_graph_t *hola_graph_new(void);

void hola_graph_free(hola_knowledge_graph_t *graph);

unsigned hola_graph_add_node(hola_knowledge_graph_t *graph,
                             hola_graph_node_type_t type,
                             const char *name);

hola_graph_node_t *hola_graph_find_node(hola_knowledge_graph_t *graph,
                                        hola_graph_node_type_t type,
                                        const char *name);

hola_graph_node_t *hola_graph_get_node(hola_knowledge_graph_t *graph,
                                       unsigned id);

int hola_graph_node_set_attr(hola_graph_node_t *node,
                             const char *key, const char *value);

const char *hola_graph_node_get_attr(const hola_graph_node_t *node,
                                     const char *key);

int hola_graph_add_edge(hola_knowledge_graph_t *graph,
                        unsigned subject,
                        hola_graph_predicate_t predicate,
                        unsigned object);

unsigned hola_graph_restore_node(hola_knowledge_graph_t *graph,
                                 unsigned id,
                                 hola_graph_node_type_t type,
                                 const char *name);
int hola_graph_restore_edge(hola_knowledge_graph_t *graph,
                            unsigned subject,
                            hola_graph_predicate_t predicate,
                            unsigned object);

int hola_graph_build(hola_knowledge_graph_t *graph,
                     const char *project_root);

int hola_graph_prune(hola_knowledge_graph_t *graph,
                     unsigned max_nodes,
                     const char *task_keywords);

char *hola_graph_emit(const hola_knowledge_graph_t *graph);

const char *hola_graph_node_type_name(hola_graph_node_type_t type);

const char *hola_graph_predicate_name(hola_graph_predicate_t pred);

int hola_graph_node_type_from_name(const char *name,
                                   hola_graph_node_type_t *out);

int hola_graph_predicate_from_name(const char *name,
                                   hola_graph_predicate_t *out);

#ifdef __cplusplus
}
#endif

#endif
