/*
 * A small Cypher-inspired query language over the knowledge graph. Supports a
 * single optional relationship hop and WHERE filters — enough to answer
 * relational questions ("which processes allocate memory on AMD devices?")
 * without shipping the whole graph to the client.
 *
 * Grammar (subset):
 *   MATCH (a[:Type]) [ -[:EDGE]-> (b[:Type]) ]
 *   [ WHERE a.field OP value [AND ...] ]
 *   RETURN a[, b]
 *
 * OP: = != > < >= <= CONTAINS. Values are quoted strings or numbers. Type and
 * EDGE names match the graph schema (Device/Process/..., RUNS_ON/ALLOCATES/...).
 *
 * Returns: when one variable is returned, a JSON array of matching node objects;
 * when two are returned, a JSON array of {var: node, var: node} row objects.
 */
#ifndef GPU_GRAPH_QUERY_H
#define GPU_GRAPH_QUERY_H

#include "graph.h"
#include "json.h"

/*
 * Run `pattern` against `g`. On success returns a freshly allocated json_value
 * (array) and leaves *err NULL. On error returns NULL and, if err is non-NULL,
 * sets *err to a static human-readable message (do not free).
 */
json_value *query_run(graph *g, const char *pattern, const char **err);

#endif /* GPU_GRAPH_QUERY_H */
