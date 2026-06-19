/* Unit tests for the typed graph module. */
#include <stdio.h>
#include <string.h>

#include "graph.h"
#include "json.h"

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

static void test_upsert_dedup(void)
{
    graph *g = graph_new();
    int created = 0;
    uint32_t a = graph_upsert_node(g, NODE_DEVICE, "gpu:X", &created);
    CHECK(created == 1);
    uint32_t b = graph_upsert_node(g, NODE_DEVICE, "gpu:X", &created);
    CHECK(created == 0);
    CHECK(a == b);
    /* Same key, different type => distinct node. */
    uint32_t c = graph_upsert_node(g, NODE_PROCESS, "gpu:X", &created);
    CHECK(created == 1 && c != a);
    CHECK(graph_node_count(g) == 2);
    graph_free(g);
}

static void test_edges(void)
{
    graph *g = graph_new();
    uint32_t p = graph_upsert_node(g, NODE_PROCESS, "proc:1", NULL);
    uint32_t d = graph_upsert_node(g, NODE_DEVICE, "gpu:0", NULL);
    CHECK(graph_add_edge(g, EDGE_RUNS_ON, p, d) != GRAPH_INVALID_ID);
    /* Unique add is idempotent. */
    graph_add_edge_unique(g, EDGE_RUNS_ON, p, d);
    graph_add_edge_unique(g, EDGE_RUNS_ON, p, d);
    CHECK(graph_edge_count(g) == 1);
    /* Edge to a nonexistent node fails. */
    CHECK(graph_add_edge(g, EDGE_RUNS_ON, p, 999) == GRAPH_INVALID_ID);
    graph_free(g);
}

static void test_props_and_serialize(void)
{
    graph *g = graph_new();
    uint32_t d = graph_upsert_node(g, NODE_DEVICE, "gpu:0", NULL);
    json_object_set_string(graph_node_props(g, d), "vendor", "amd");
    json_object_set_number(graph_node_props(g, d), "mem_total_bytes", 2147483648.0);
    uint32_t p = graph_upsert_node(g, NODE_PROCESS, "proc:1", NULL);
    json_object_set_number(graph_node_props(g, p), "pid", 1);
    graph_add_edge(g, EDGE_RUNS_ON, p, d);

    json_value *jg = graph_to_json(g);
    CHECK(jg != NULL);
    const json_value *nodes = json_object_get(jg, "nodes");
    const json_value *edges = json_object_get(jg, "edges");
    CHECK(json_array_count(nodes) == 2);
    CHECK(json_array_count(edges) == 1);

    const json_value *n0 = json_array_get(nodes, 0);
    CHECK(strcmp(json_as_string(json_object_get(n0, "type")), "Device") == 0);
    CHECK(strcmp(json_as_string(json_object_get(n0, "vendor")), "amd") == 0);

    const json_value *e0 = json_array_get(edges, 0);
    CHECK(strcmp(json_as_string(json_object_get(e0, "type")), "RUNS_ON") == 0);
    CHECK(json_as_number(json_object_get(e0, "from"), -1) == 1);
    CHECK(json_as_number(json_object_get(e0, "to"), -1) == 0);

    json_free(jg);
    graph_free(g);
}

int main(void)
{
    test_upsert_dedup();
    test_edges();
    test_props_and_serialize();
    printf("graph tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
