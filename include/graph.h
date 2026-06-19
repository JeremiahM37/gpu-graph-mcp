/*
 * In-memory typed knowledge graph for GPU/accelerator state.
 *
 * Nodes carry a type, a natural string key (for dedup across backends), and a
 * JSON object of typed properties. Edges connect node ids and carry meaning.
 * A graph is a per-snapshot value: build it, query it, free it.
 *
 * Node ids are stable indices within a single graph instance.
 */
#ifndef GPU_GRAPH_GRAPH_H
#define GPU_GRAPH_GRAPH_H

#include <stddef.h>
#include <stdint.h>

#include "json.h"

typedef enum {
    NODE_DEVICE,
    NODE_PROCESS,
    NODE_ALLOCATION,
    NODE_WORKLOAD,
    NODE_DRIVER,
    NODE_KERNEL
} node_type;

typedef enum {
    EDGE_RUNS_ON,    /* Process    -> Device     */
    EDGE_ALLOCATES,  /* Process    -> Allocation */
    EDGE_LOCATED_ON, /* Allocation -> Device     */
    EDGE_MANAGED_BY, /* Workload   -> Process    */
    EDGE_LINKED_VIA  /* Device    <-> Device     */
} edge_type;

#define GRAPH_INVALID_ID UINT32_MAX

typedef struct {
    uint32_t id;
    node_type type;
    char *key;         /* natural key, owned */
    json_value *props; /* JSON object, owned (never NULL after create) */
} graph_node;

typedef struct {
    uint32_t id;
    edge_type type;
    uint32_t from;
    uint32_t to;
} graph_edge;

typedef struct graph graph;

graph *graph_new(void);
void graph_free(graph *g);

/*
 * Look up a node by (type, key); if absent, create it with an empty props
 * object. Returns the node id, or GRAPH_INVALID_ID on allocation failure.
 * If `created` is non-NULL it receives 1 for a fresh node, 0 for an existing.
 * Callers populate properties via graph_node_props().
 */
uint32_t graph_upsert_node(graph *g, node_type type, const char *key,
                           int *created);

graph_node *graph_get_node(graph *g, uint32_t id);
graph_node *graph_find_node(graph *g, node_type type, const char *key);

/* Convenience: the props object of a node id (NULL if id invalid). */
json_value *graph_node_props(graph *g, uint32_t id);

/* Add an edge. graph_add_edge_unique() is a no-op if an identical
 * (type, from, to) edge already exists. Return the edge id or GRAPH_INVALID_ID. */
uint32_t graph_add_edge(graph *g, edge_type type, uint32_t from, uint32_t to);
uint32_t graph_add_edge_unique(graph *g, edge_type type, uint32_t from,
                               uint32_t to);

size_t graph_node_count(const graph *g);
graph_node *graph_node_at(graph *g, size_t i);
size_t graph_edge_count(const graph *g);
graph_edge *graph_edge_at(graph *g, size_t i);

const char *node_type_name(node_type t);
const char *edge_type_name(edge_type t);

/*
 * Serialize one node to a JSON object {"id":..,"type":"Device",<props>}.
 * Returns a heap json_value (caller frees) or NULL on OOM.
 */
json_value *graph_node_to_json(const graph_node *n);

/*
 * Serialize the whole graph to a JSON object:
 *   {"nodes":[{"id":..,"type":"Device",<props>}...],
 *    "edges":[{"type":"RUNS_ON","from":..,"to":..}...]}
 * Returns a heap json_value (caller frees) or NULL on OOM.
 */
json_value *graph_to_json(const graph *g);

#endif /* GPU_GRAPH_GRAPH_H */
