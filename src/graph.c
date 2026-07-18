/*
 * In-memory typed knowledge graph — the data model every backend populates
 * and every tool queries.
 *
 * Node identity & upsert: a node is identified by its (type, natural key)
 * pair, e.g. (NODE_DEVICE, "gpu:GPU-<uuid>") or (NODE_PROCESS, "proc:<pid>").
 * graph_upsert_node() returns the existing node for a known pair and only
 * then creates one, which is how independent backends (NVML, nvidia-smi,
 * AMD sysfs) converge on a single node per real-world entity: the first
 * backend creates it, later ones merge properties into the same props
 * object. Numeric node ids are assigned in insertion order and are stable
 * for the lifetime of one graph instance only — a graph is a per-snapshot
 * value (build, query, free), so ids must never be persisted across
 * snapshots. Edges are (type, from-id, to-id) triples;
 * graph_add_edge_unique() dedupes identical triples so re-runs don't stack
 * parallel edges.
 *
 * Projection: graph_node_to_json() flattens a node's props object into the
 * serialized node itself ({"id":..,"type":"Device",<props...>}) rather than
 * nesting it under a "props" key — tools and query results present nodes as
 * flat records. graph_to_json() projects the whole graph as
 * {"nodes":[...],"edges":[{"type","from","to"},...]} with edges referencing
 * the numeric node ids of that same snapshot.
 */
#include "graph.h"

#include <stdlib.h>
#include <string.h>

struct graph {
    graph_node *nodes;
    size_t node_count;
    size_t node_cap;
    graph_edge *edges;
    size_t edge_count;
    size_t edge_cap;
};

const char *node_type_name(node_type t)
{
    switch (t) {
    case NODE_DEVICE:     return "Device";
    case NODE_PROCESS:    return "Process";
    case NODE_ALLOCATION: return "Allocation";
    case NODE_WORKLOAD:   return "Workload";
    case NODE_DRIVER:     return "Driver";
    case NODE_KERNEL:     return "Kernel";
    default:              return "Unknown";
    }
}

const char *edge_type_name(edge_type t)
{
    switch (t) {
    case EDGE_RUNS_ON:    return "RUNS_ON";
    case EDGE_ALLOCATES:  return "ALLOCATES";
    case EDGE_LOCATED_ON: return "LOCATED_ON";
    case EDGE_MANAGED_BY: return "MANAGED_BY";
    case EDGE_LINKED_VIA: return "LINKED_VIA";
    default:              return "UNKNOWN";
    }
}

graph *graph_new(void)
{
    return calloc(1, sizeof(graph));
}

void graph_free(graph *g)
{
    if (!g) {
        return;
    }
    for (size_t i = 0; i < g->node_count; i++) {
        free(g->nodes[i].key);
        json_free(g->nodes[i].props);
    }
    free(g->nodes);
    free(g->edges);
    free(g);
}

static int ensure_node_cap(graph *g)
{
    if (g->node_count < g->node_cap) {
        return 0;
    }
    size_t cap = g->node_cap ? g->node_cap * 2 : 8;
    graph_node *nodes = realloc(g->nodes, cap * sizeof(*nodes));
    if (!nodes) {
        return -1;
    }
    g->nodes = nodes;
    g->node_cap = cap;
    return 0;
}

static int ensure_edge_cap(graph *g)
{
    if (g->edge_count < g->edge_cap) {
        return 0;
    }
    size_t cap = g->edge_cap ? g->edge_cap * 2 : 8;
    graph_edge *edges = realloc(g->edges, cap * sizeof(*edges));
    if (!edges) {
        return -1;
    }
    g->edges = edges;
    g->edge_cap = cap;
    return 0;
}

graph_node *graph_find_node(graph *g, node_type type, const char *key)
{
    if (!g || !key) {
        return NULL;
    }
    for (size_t i = 0; i < g->node_count; i++) {
        if (g->nodes[i].type == type && strcmp(g->nodes[i].key, key) == 0) {
            return &g->nodes[i];
        }
    }
    return NULL;
}

uint32_t graph_upsert_node(graph *g, node_type type, const char *key,
                           int *created)
{
    if (!g || !key) {
        return GRAPH_INVALID_ID;
    }
    graph_node *existing = graph_find_node(g, type, key);
    if (existing) {
        if (created) {
            *created = 0;
        }
        return existing->id;
    }
    if (ensure_node_cap(g) != 0) {
        return GRAPH_INVALID_ID;
    }
    char *kdup = malloc(strlen(key) + 1);
    json_value *props = json_new_object();
    if (!kdup || !props) {
        free(kdup);
        json_free(props);
        return GRAPH_INVALID_ID;
    }
    strcpy(kdup, key);

    graph_node *n = &g->nodes[g->node_count];
    n->id = (uint32_t)g->node_count;
    n->type = type;
    n->key = kdup;
    n->props = props;
    g->node_count++;
    if (created) {
        *created = 1;
    }
    return n->id;
}

graph_node *graph_get_node(graph *g, uint32_t id)
{
    if (!g || id >= g->node_count) {
        return NULL;
    }
    return &g->nodes[id];
}

json_value *graph_node_props(graph *g, uint32_t id)
{
    graph_node *n = graph_get_node(g, id);
    return n ? n->props : NULL;
}

uint32_t graph_add_edge(graph *g, edge_type type, uint32_t from, uint32_t to)
{
    if (!g || from >= g->node_count || to >= g->node_count) {
        return GRAPH_INVALID_ID;
    }
    if (ensure_edge_cap(g) != 0) {
        return GRAPH_INVALID_ID;
    }
    graph_edge *e = &g->edges[g->edge_count];
    e->id = (uint32_t)g->edge_count;
    e->type = type;
    e->from = from;
    e->to = to;
    g->edge_count++;
    return e->id;
}

uint32_t graph_add_edge_unique(graph *g, edge_type type, uint32_t from,
                               uint32_t to)
{
    if (!g) {
        return GRAPH_INVALID_ID;
    }
    for (size_t i = 0; i < g->edge_count; i++) {
        if (g->edges[i].type == type && g->edges[i].from == from &&
            g->edges[i].to == to) {
            return g->edges[i].id;
        }
    }
    return graph_add_edge(g, type, from, to);
}

size_t graph_node_count(const graph *g) { return g ? g->node_count : 0; }

graph_node *graph_node_at(graph *g, size_t i)
{
    if (!g || i >= g->node_count) {
        return NULL;
    }
    return &g->nodes[i];
}

size_t graph_edge_count(const graph *g) { return g ? g->edge_count : 0; }

graph_edge *graph_edge_at(graph *g, size_t i)
{
    if (!g || i >= g->edge_count) {
        return NULL;
    }
    return &g->edges[i];
}

json_value *graph_node_to_json(const graph_node *n)
{
    if (!n) {
        return NULL;
    }
    json_value *obj = json_new_object();
    if (!obj) {
        return NULL;
    }
    json_object_set_number(obj, "id", n->id);
    json_object_set_string(obj, "type", node_type_name(n->type));
    /* Flatten the props object into the node object. */
    if (json_is(n->props, JSON_OBJECT)) {
        for (size_t k = 0; k < n->props->as.object.count; k++) {
            json_value *copy = json_clone(n->props->as.object.values[k]);
            if (!copy ||
                json_object_set(obj, n->props->as.object.keys[k], copy) != 0) {
                json_free(copy);
                json_free(obj);
                return NULL;
            }
        }
    }
    return obj;
}

json_value *graph_to_json(const graph *g)
{
    if (!g) {
        return NULL;
    }
    json_value *root = json_new_object();
    json_value *nodes = json_new_array();
    json_value *edges = json_new_array();
    if (!root || !nodes || !edges) {
        json_free(root);
        json_free(nodes);
        json_free(edges);
        return NULL;
    }

    for (size_t i = 0; i < g->node_count; i++) {
        json_value *obj = graph_node_to_json(&g->nodes[i]);
        if (!obj || json_array_append(nodes, obj) != 0) {
            json_free(obj);
            goto fail;
        }
    }

    for (size_t i = 0; i < g->edge_count; i++) {
        const graph_edge *e = &g->edges[i];
        json_value *obj = json_new_object();
        if (!obj) {
            goto fail;
        }
        json_object_set_number(obj, "id", e->id);
        json_object_set_string(obj, "type", edge_type_name(e->type));
        json_object_set_number(obj, "from", e->from);
        json_object_set_number(obj, "to", e->to);
        if (json_array_append(edges, obj) != 0) {
            json_free(obj);
            goto fail;
        }
    }

    if (json_object_set(root, "nodes", nodes) != 0) {
        goto fail;
    }
    nodes = NULL;
    if (json_object_set(root, "edges", edges) != 0) {
        goto fail;
    }
    edges = NULL;
    return root;

fail:
    json_free(nodes);
    json_free(edges);
    json_free(root);
    return NULL;
}
