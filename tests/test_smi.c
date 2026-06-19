/* Unit tests for the nvidia-smi CSV fallback parser, driven by fixtures. */
#include <stdio.h>
#include <string.h>

#include "graph.h"
#include "json.h"
#include "smi_backend.h"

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

/* Two GPUs; the second reports [N/A] for power/clocks (e.g. a passive card). */
static const char *kGpuCsv =
    "0, GPU-aaaa, NVIDIA GeForce RTX 4090, 00000000:01:00.0, 550.90.07, "
    "24564, 2048, 22516, 35, 51, 120.50, 450.00, 2520, 10501\n"
    "1, GPU-bbbb, NVIDIA RTX A2000, 00000000:02:00.0, 550.90.07, "
    "6138, 100, 6038, 0, 40, [N/A], [N/A], [Not Supported], [Not Supported]\n";

static const char *kAppCsv =
    "4242, python, 1536, GPU-aaaa\n"
    "4242, python, 256, GPU-bbbb\n"
    "8888, ollama, 4096, GPU-aaaa\n";

static int count_type(graph *g, node_type t)
{
    int n = 0;
    for (size_t i = 0; i < graph_node_count(g); i++) {
        if (graph_node_at(g, i)->type == t) n++;
    }
    return n;
}

static graph_node *device_by_uuid(graph *g, const char *uuid)
{
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type != NODE_DEVICE) continue;
        const char *u = json_as_string(json_object_get(n->props, "uuid"));
        if (u && strcmp(u, uuid) == 0) return n;
    }
    return NULL;
}

int main(void)
{
    graph *g = graph_new();
    CHECK(smi_parse_devices(kGpuCsv, g) == 0);
    CHECK(count_type(g, NODE_DEVICE) == 2);

    graph_node *d0 = device_by_uuid(g, "GPU-aaaa");
    CHECK(d0 != NULL);
    if (d0) {
        const char *model = json_as_string(json_object_get(d0->props, "model"));
        CHECK(model && strcmp(model, "NVIDIA GeForce RTX 4090") == 0);
        /* 24564 MiB -> bytes */
        CHECK(json_as_number(json_object_get(d0->props, "mem_total_bytes"), 0)
              == 24564.0 * 1024 * 1024);
        CHECK(json_as_number(json_object_get(d0->props, "power_w"), -1) == 120.5);
        CHECK(json_as_number(json_object_get(d0->props, "clock_sm_mhz"), -1) == 2520);
    }

    /* The N/A device omits power/clock fields entirely (not zero). */
    graph_node *d1 = device_by_uuid(g, "GPU-bbbb");
    CHECK(d1 != NULL);
    if (d1) {
        CHECK(json_object_get(d1->props, "power_w") == NULL);
        CHECK(json_object_get(d1->props, "clock_sm_mhz") == NULL);
        /* But util 0 IS present (a real reading). */
        CHECK(json_as_number(json_object_get(d1->props, "util_gpu_pct"), -1) == 0);
    }

    /* Processes: pid 4242 spans both GPUs (one Process node, two allocations). */
    CHECK(smi_parse_procs(kAppCsv, g) == 0);
    CHECK(count_type(g, NODE_PROCESS) == 2);   /* 4242 and 8888 */
    CHECK(count_type(g, NODE_ALLOCATION) == 3); /* 4242x2 + 8888x1 */

    /* pid 4242 should have a RUNS_ON edge to both devices. */
    int runs_on = 0;
    for (size_t i = 0; i < graph_edge_count(g); i++) {
        if (graph_edge_at(g, i)->type == EDGE_RUNS_ON) runs_on++;
    }
    CHECK(runs_on == 3); /* 4242->d0, 4242->d1, 8888->d0 */

    graph_free(g);

    /* Edge: empty/whitespace CSV yields no nodes and no crash. */
    graph *e = graph_new();
    CHECK(smi_parse_devices("", e) == 0);
    CHECK(smi_parse_devices("\n  \n", e) == 0);
    CHECK(count_type(e, NODE_DEVICE) == 0);
    graph_free(e);

    /* Edge: a malformed (too-short) GPU line is skipped, not crashed. */
    graph *s = graph_new();
    CHECK(smi_parse_devices("0, GPU-x, only, three\n", s) == 0);
    CHECK(count_type(s, NODE_DEVICE) == 0);
    graph_free(s);

    /* Edge: a compute-app referencing a UUID we never saw still wires up a
     * device node for it (so the process isn't silently dropped). */
    graph *u = graph_new();
    CHECK(smi_parse_procs("1234, app, 128, GPU-unknown\n", u) == 0);
    CHECK(count_type(u, NODE_PROCESS) == 1);
    CHECK(count_type(u, NODE_DEVICE) == 1);
    graph_free(u);

    printf("smi tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
