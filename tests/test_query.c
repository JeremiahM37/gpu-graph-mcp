/* Unit tests for the Cypher-lite query engine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph.h"
#include "json.h"
#include "query.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

/* Build: amd device(d0, vendor amd, util 80), nvidia device(d1, vendor nvidia,
 * util 5). proc p0 RUNS_ON d0 + ALLOCATES a0 (bytes 1GiB) LOCATED_ON d0.
 * proc p1 RUNS_ON d1. */
static graph *make_graph(void)
{
    graph *g = graph_new();
    uint32_t d0 = graph_upsert_node(g, NODE_DEVICE, "gpu:amd", NULL);
    json_object_set_string(graph_node_props(g, d0), "vendor", "amd");
    json_object_set_string(graph_node_props(g, d0), "model", "Radeon 8060S");
    json_object_set_number(graph_node_props(g, d0), "util_gpu_pct", 80);
    json_object_set_bool(graph_node_props(g, d0), "is_apu", 1);

    uint32_t d1 = graph_upsert_node(g, NODE_DEVICE, "gpu:nv", NULL);
    json_object_set_string(graph_node_props(g, d1), "vendor", "nvidia");
    json_object_set_number(graph_node_props(g, d1), "util_gpu_pct", 5);

    uint32_t p0 = graph_upsert_node(g, NODE_PROCESS, "proc:1", NULL);
    json_object_set_number(graph_node_props(g, p0), "pid", 1);
    json_object_set_string(graph_node_props(g, p0), "name", "ollama");

    uint32_t p1 = graph_upsert_node(g, NODE_PROCESS, "proc:2", NULL);
    json_object_set_number(graph_node_props(g, p1), "pid", 2);
    json_object_set_string(graph_node_props(g, p1), "name", "python");

    uint32_t a0 = graph_upsert_node(g, NODE_ALLOCATION, "alloc:1", NULL);
    json_object_set_number(graph_node_props(g, a0), "bytes", 1073741824.0);

    graph_add_edge(g, EDGE_RUNS_ON, p0, d0);
    graph_add_edge(g, EDGE_ALLOCATES, p0, a0);
    graph_add_edge(g, EDGE_LOCATED_ON, a0, d0);
    graph_add_edge(g, EDGE_RUNS_ON, p1, d1);
    return g;
}

static int rows(json_value *r) { return (int)json_array_count(r); }

int main(void)
{
    graph *g = make_graph();
    const char *err = NULL;
    json_value *r;

    /* All devices. */
    r = query_run(g, "MATCH (d:Device) RETURN d", &err);
    CHECK(r && rows(r) == 2);
    json_free(r);

    /* Filter by vendor string. */
    r = query_run(g, "MATCH (d:Device) WHERE d.vendor = \"amd\" RETURN d", &err);
    CHECK(r && rows(r) == 1);
    if (r && rows(r) == 1) {
        const char *m = json_as_string(json_object_get(json_array_get(r, 0), "model"));
        CHECK(m && strcmp(m, "Radeon 8060S") == 0);
    }
    json_free(r);

    /* Numeric comparison. */
    r = query_run(g, "MATCH (d:Device) WHERE d.util_gpu_pct > 50 RETURN d", &err);
    CHECK(r && rows(r) == 1);
    json_free(r);

    /* One-hop relationship with a WHERE on the far node, single RETURN. */
    r = query_run(g,
                  "MATCH (p:Process)-[:RUNS_ON]->(d:Device) "
                  "WHERE d.vendor = \"amd\" RETURN p",
                  &err);
    CHECK(r && rows(r) == 1);
    if (r && rows(r) == 1) {
        const char *nm = json_as_string(json_object_get(json_array_get(r, 0), "name"));
        CHECK(nm && strcmp(nm, "ollama") == 0);
    }
    json_free(r);

    /* Two-variable RETURN produces row objects. */
    r = query_run(g,
                  "MATCH (p:Process)-[:ALLOCATES]->(a:Allocation) RETURN p, a",
                  &err);
    CHECK(r && rows(r) == 1);
    if (r && rows(r) == 1) {
        const json_value *row = json_array_get(r, 0);
        CHECK(json_object_get(row, "p") != NULL);
        CHECK(json_object_get(row, "a") != NULL);
        CHECK(json_as_number(json_object_get(json_object_get(row, "a"), "bytes"), 0)
              == 1073741824.0);
    }
    json_free(r);

    /* Boolean literal comparison. */
    r = query_run(g, "MATCH (d:Device) WHERE d.is_apu = true RETURN d", &err);
    CHECK(r && rows(r) == 1);
    json_free(r);
    r = query_run(g, "MATCH (d:Device) WHERE d.is_apu = false RETURN d", &err);
    CHECK(r && rows(r) == 0);
    json_free(r);

    /* CONTAINS on a string field. */
    r = query_run(g, "MATCH (p:Process) WHERE p.name CONTAINS \"olla\" RETURN p", &err);
    CHECK(r && rows(r) == 1);
    json_free(r);

    /* Any-edge wildcard. */
    r = query_run(g, "MATCH (a:Process)-[]->(b:Device) RETURN a, b", &err);
    CHECK(r && rows(r) == 2);
    json_free(r);

    /* Parse errors are reported, not crashed. */
    r = query_run(g, "MATCH (d:Nonsense) RETURN d", &err);
    CHECK(r == NULL && err != NULL);
    r = query_run(g, "MATCH (d:Device RETURN d", &err);
    CHECK(r == NULL && err != NULL);
    r = query_run(g, "garbage", &err);
    CHECK(r == NULL && err != NULL);

    graph_free(g);
    printf("query tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
