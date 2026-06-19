/*
 * AMD backend unit test, driven by a captured sysfs snapshot from real
 * Strix Halo (gfx1151) hardware — exactly the case where amd-smi returns N/A.
 * AMD_FIXTURE_DIR is the sysfs root of the snapshot (set by CMake).
 */
#include <stdio.h>
#include <string.h>

#include "amd_backend.h"
#include "graph.h"
#include "json.h"

#ifndef AMD_FIXTURE_DIR
#define AMD_FIXTURE_DIR "tests/fixtures/amd-strix-halo/sys"
#endif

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

static const json_value *dev_props(graph *g)
{
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type == NODE_DEVICE) {
            return n->props;
        }
    }
    return NULL;
}

static const char *s(const json_value *p, const char *k)
{
    return json_as_string(json_object_get(p, k));
}
static double d(const json_value *p, const char *k)
{
    return json_as_number(json_object_get(p, k), -987654);
}

int main(void)
{
    graph *g = graph_new();
    int n = amd_enumerate_devices(AMD_FIXTURE_DIR, g);
    CHECK(n == 1);

    const json_value *p = dev_props(g);
    CHECK(p != NULL);
    if (p) {
        /* Identity / static fields — the data amd-smi fails to report. */
        CHECK(s(p, "vendor") && strcmp(s(p, "vendor"), "amd") == 0);
        CHECK(s(p, "model") && strstr(s(p, "model"), "Strix Halo") != NULL);
        CHECK(s(p, "pci_device_id") && strcmp(s(p, "pci_device_id"), "0x1586") == 0);
        CHECK(s(p, "pci_bus_id") && strcmp(s(p, "pci_bus_id"), "0000:f4:00.0") == 0);
        CHECK(s(p, "gfx_target") && strcmp(s(p, "gfx_target"), "gfx1151") == 0);
        CHECK(d(p, "gfx_target_version") == 110501);
        CHECK(s(p, "vbios_version") && strcmp(s(p, "vbios_version"), "113-STRXLGEN-001") == 0);

        /* Memory: dedicated VRAM carve-out + large shared GTT => APU. */
        CHECK(d(p, "vram_total_bytes") == 2147483648.0);
        CHECK(d(p, "gtt_total_bytes") == 103079215104.0);
        CHECK(json_as_bool(json_object_get(p, "is_apu"), 0) == 1);

        /* Dynamic fields present and sane (the amd-smi N/A set). */
        CHECK(d(p, "clock_sm_mhz") == 600.0);
        CHECK(d(p, "temp_c") > 0 && d(p, "temp_c") < 120);
        CHECK(d(p, "power_w") > 0 && d(p, "power_w") < 200);
        CHECK(d(p, "util_gpu_pct") >= 0);
        CHECK(s(p, "source") && strcmp(s(p, "source"), "sysfs") == 0);
    }

    graph_free(g);
    printf("amd backend tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
