/*
 * Unit test for the NVIDIA backend's graph population, driven by a hand-built
 * nvml_api mock. No real driver, library, or GPU is involved — this exercises
 * all the field mapping, process enumeration, edge wiring, and MIG handling.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph.h"
#include "json.h"
#include "nvml_backend.h"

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

/* --- Fake device handles: we encode an index in the pointer value. --- */
#define DEV(i) ((nvmlDevice_t)(uintptr_t)(0x1000 + (i)))
#define MIG(i) ((nvmlDevice_t)(uintptr_t)(0x2000 + (i)))
#define DEV_INDEX(h) ((unsigned)((uintptr_t)(h) - 0x1000))

static unsigned dev_index_of(nvmlDevice_t h)
{
    return (unsigned)((uintptr_t)h - 0x1000);
}

/* --- Mock implementations --- */

static nvmlReturn_t m_count(unsigned int *c) { *c = 2; return NVML_SUCCESS; }

static nvmlReturn_t m_handle(unsigned int i, nvmlDevice_t *out)
{
    if (i >= 2) return NVML_ERROR_INVALID_ARGUMENT;
    *out = DEV(i);
    return NVML_SUCCESS;
}

static nvmlReturn_t m_name(nvmlDevice_t h, char *buf, unsigned int len)
{
    if (h == MIG(0)) { snprintf(buf, len, "NVIDIA A100 MIG 1g.10gb"); return NVML_SUCCESS; }
    snprintf(buf, len, "NVIDIA Test GPU %u", dev_index_of(h));
    return NVML_SUCCESS;
}

static nvmlReturn_t m_uuid(nvmlDevice_t h, char *buf, unsigned int len)
{
    if (h == MIG(0)) { snprintf(buf, len, "MIG-aaaa"); return NVML_SUCCESS; }
    snprintf(buf, len, "GPU-%04x", (unsigned)(uintptr_t)h);
    return NVML_SUCCESS;
}

static nvmlReturn_t m_pci(nvmlDevice_t h, nvmlPciInfo_t *pci)
{
    snprintf(pci->busId, sizeof(pci->busId), "0000:0%u:00.0", dev_index_of(h));
    return NVML_SUCCESS;
}

static nvmlReturn_t m_mem(nvmlDevice_t h, nvmlMemory_t *m)
{
    (void)h;
    m->total = 8589934592ULL; /* 8 GiB */
    m->used = 1073741824ULL;  /* 1 GiB */
    m->free = m->total - m->used;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_util(nvmlDevice_t h, nvmlUtilization_t *u)
{
    (void)h;
    u->gpu = 42;
    u->memory = 17;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_temp(nvmlDevice_t h, int sensor, unsigned int *v)
{
    (void)h; (void)sensor;
    *v = 54;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_power(nvmlDevice_t h, unsigned int *v)
{
    (void)h;
    *v = 92500; /* 92.5 W in mW */
    return NVML_SUCCESS;
}

static nvmlReturn_t m_power_limit(nvmlDevice_t h, unsigned int *v)
{
    (void)h;
    *v = 250000;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_clock(nvmlDevice_t h, int type, unsigned int *v)
{
    (void)h;
    *v = (type == NVML_CLOCK_MEM) ? 7000 : 1500;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_driver(char *buf, unsigned int len)
{
    snprintf(buf, len, "550.90.07");
    return NVML_SUCCESS;
}

static nvmlReturn_t m_cuda(int *v) { *v = 12040; return NVML_SUCCESS; }

/* Device 0 has one compute proc; device 1 has none. MIG instance has one. */
static nvmlReturn_t m_compute_v3(nvmlDevice_t h, unsigned int *count,
                                 nvmlProcessInfo_t *infos)
{
    unsigned int have = 0;
    nvmlProcessInfo_t local[2];
    if (h == DEV(0)) {
        have = 1;
        local[0].pid = 4242;
        local[0].usedGpuMemory = 536870912ULL; /* 512 MiB */
    } else if (h == MIG(0)) {
        have = 1;
        local[0].pid = 9999;
        local[0].usedGpuMemory = 268435456ULL;
    }
    if (infos == NULL) { *count = have; return have ? NVML_ERROR_INSUFFICIENT_SIZE : NVML_SUCCESS; }
    if (*count < have) { *count = have; return NVML_ERROR_INSUFFICIENT_SIZE; }
    for (unsigned int i = 0; i < have; i++) infos[i] = local[i];
    *count = have;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_graphics_v3(nvmlDevice_t h, unsigned int *count,
                                  nvmlProcessInfo_t *infos)
{
    (void)h; (void)infos;
    *count = 0;
    return NVML_SUCCESS;
}

/* MIG: device 1 is MIG-enabled with a single instance in slot 0. */
static nvmlReturn_t m_mig_mode(nvmlDevice_t h, unsigned int *cur, unsigned int *pend)
{
    *pend = 0;
    *cur = (h == DEV(1)) ? NVML_DEVICE_MIG_ENABLE : 0;
    return NVML_SUCCESS;
}

static nvmlReturn_t m_max_mig(nvmlDevice_t h, unsigned int *v)
{
    (void)h; *v = 7; return NVML_SUCCESS;
}

static nvmlReturn_t m_mig_handle(nvmlDevice_t h, unsigned int i, nvmlDevice_t *out)
{
    if (h == DEV(1) && i == 0) { *out = MIG(0); return NVML_SUCCESS; }
    return NVML_ERROR_NOT_FOUND;
}

static nvmlReturn_t m_gi_id(nvmlDevice_t h, unsigned int *v)
{
    (void)h; *v = 1; return NVML_SUCCESS;
}

static nvmlReturn_t m_ci_id(nvmlDevice_t h, unsigned int *v)
{
    (void)h; *v = 0; return NVML_SUCCESS;
}

static void build_mock(nvml_api *api)
{
    memset(api, 0, sizeof(*api));
    api->device_get_count = m_count;
    api->device_get_handle_by_index = m_handle;
    api->device_get_name = m_name;
    api->device_get_uuid = m_uuid;
    api->device_get_pci_info = m_pci;
    api->device_get_memory_info = m_mem;
    api->device_get_utilization = m_util;
    api->device_get_temperature = m_temp;
    api->device_get_power_usage = m_power;
    api->device_get_power_limit = m_power_limit;
    api->device_get_clock_info = m_clock;
    api->system_get_driver_version = m_driver;
    api->system_get_cuda_driver_version = m_cuda;
    api->procs_version = NVML_PROCS_V3;
    api->device_get_compute_procs_v3 = m_compute_v3;
    api->device_get_graphics_procs_v3 = m_graphics_v3;
    api->device_get_mig_mode = m_mig_mode;
    api->device_get_max_mig_count = m_max_mig;
    api->device_get_mig_handle_by_index = m_mig_handle;
    api->device_get_gpu_instance_id = m_gi_id;
    api->device_get_compute_instance_id = m_ci_id;
}

/* Count nodes of a type. */
static int count_type(graph *g, node_type t)
{
    int n = 0;
    for (size_t i = 0; i < graph_node_count(g); i++) {
        if (graph_node_at(g, i)->type == t) n++;
    }
    return n;
}

static graph_node *find_device_by_uuid(graph *g, const char *uuid)
{
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type != NODE_DEVICE) continue;
        const char *u = json_as_string(json_object_get(n->props, "uuid"));
        if (u && strcmp(u, uuid) == 0) return n;
    }
    return NULL;
}

/* A driver that exports only the required symbols (no UUID/memory/util/procs/
 * MIG). The backend must degrade gracefully: devices appear with just the
 * fields it could read, nothing crashes. */
static void test_degraded(void)
{
    nvml_api api;
    memset(&api, 0, sizeof(api));
    api.device_get_count = m_count;
    api.device_get_handle_by_index = m_handle;
    api.device_get_name = m_name;
    api.procs_version = NVML_PROCS_NONE; /* no process enumeration */

    graph *g = graph_new();
    CHECK(nvml_populate_with(&api, g) == 0);
    CHECK(count_type(g, NODE_DEVICE) == 2);   /* both devices still listed */
    CHECK(count_type(g, NODE_PROCESS) == 0);  /* but no process info */
    CHECK(count_type(g, NODE_ALLOCATION) == 0);

    graph_node *d = graph_node_at(g, 0);
    CHECK(d->type == NODE_DEVICE);
    /* Model came from the required get_name; memory was unreadable so omitted
     * (absent, not zero). */
    CHECK(json_object_get(d->props, "model") != NULL);
    CHECK(json_object_get(d->props, "mem_total_bytes") == NULL);
    CHECK(json_object_get(d->props, "uuid") == NULL);
    graph_free(g);
}

int main(void)
{
    test_degraded();

    nvml_api api;
    build_mock(&api);

    graph *g = graph_new();
    CHECK(g != NULL);
    CHECK(nvml_populate_with(&api, g) == 0);

    /* 2 physical devices + 1 MIG instance = 3 Device nodes. */
    CHECK(count_type(g, NODE_DEVICE) == 3);
    /* compute procs: pid 4242 on dev0, pid 9999 on MIG = 2 processes. */
    CHECK(count_type(g, NODE_PROCESS) == 2);
    CHECK(count_type(g, NODE_ALLOCATION) == 2);

    graph_node *d0 = find_device_by_uuid(g, "GPU-1000");
    CHECK(d0 != NULL);
    if (d0) {
        CHECK(json_as_number(json_object_get(d0->props, "mem_total_bytes"), 0) == 8589934592.0);
        CHECK(json_as_number(json_object_get(d0->props, "util_gpu_pct"), -1) == 42);
        CHECK(json_as_number(json_object_get(d0->props, "temp_c"), -1) == 54);
        CHECK(json_as_number(json_object_get(d0->props, "power_w"), -1) == 92.5);
        CHECK(json_as_number(json_object_get(d0->props, "clock_mem_mhz"), -1) == 7000);
        const char *drv = json_as_string(json_object_get(d0->props, "driver_version"));
        CHECK(drv && strcmp(drv, "550.90.07") == 0);
        const char *cuda = json_as_string(json_object_get(d0->props, "cuda_version"));
        CHECK(cuda && strcmp(cuda, "12.4") == 0);
    }

    /* MIG instance properties. */
    graph_node *mig = find_device_by_uuid(g, "MIG-aaaa");
    CHECK(mig != NULL);
    if (mig) {
        CHECK(json_as_bool(json_object_get(mig->props, "is_mig_instance"), 0) == 1);
        const char *parent = json_as_string(json_object_get(mig->props, "mig_parent_uuid"));
        CHECK(parent && strcmp(parent, "GPU-1001") == 0);
    }

    /* Edge sanity: every allocation has a LOCATED_ON + ALLOCATES, every proc a RUNS_ON. */
    int runs_on = 0, allocates = 0, located_on = 0, linked = 0;
    for (size_t i = 0; i < graph_edge_count(g); i++) {
        switch (graph_edge_at(g, i)->type) {
        case EDGE_RUNS_ON: runs_on++; break;
        case EDGE_ALLOCATES: allocates++; break;
        case EDGE_LOCATED_ON: located_on++; break;
        case EDGE_LINKED_VIA: linked++; break;
        default: break;
        }
    }
    CHECK(runs_on == 2);
    CHECK(allocates == 2);
    CHECK(located_on == 2);
    CHECK(linked == 1); /* MIG instance linked to its parent */

    /* Whole-graph serialization round-trips through the JSON layer. */
    json_value *jg = graph_to_json(g);
    CHECK(jg != NULL);
    char *txt = json_serialize(jg);
    CHECK(txt != NULL && strstr(txt, "\"Device\"") != NULL);
    free(txt);
    json_free(jg);

    graph_free(g);

    printf("nvml backend tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
