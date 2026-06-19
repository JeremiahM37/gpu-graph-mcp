#include "nvml_backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "log.h"
#include "procinfo.h"

/* A pid + its GPU memory use, extracted from whichever struct version. */
typedef struct {
    unsigned int pid;
    unsigned long long used;
} proc_rec;

/* Collect running processes of one kind (graphics=0 compute, 1 graphics) for a
 * device handle. Allocates *out (caller frees). Returns 0 on success (possibly
 * zero procs), -1 if unsupported/error. */
static int collect_procs(const nvml_api *api, nvmlDevice_t dev, int graphics,
                         proc_rec **out, unsigned int *out_count)
{
    *out = NULL;
    *out_count = 0;

    if (api->procs_version == NVML_PROCS_V3) {
        nvmlReturn_t (*fn)(nvmlDevice_t, unsigned int *, nvmlProcessInfo_t *) =
            graphics ? api->device_get_graphics_procs_v3
                     : api->device_get_compute_procs_v3;
        if (!fn) {
            return -1;
        }
        unsigned int n = 0;
        nvmlReturn_t ret = fn(dev, &n, NULL);
        if (ret == NVML_SUCCESS && n == 0) {
            return 0;
        }
        if (ret != NVML_SUCCESS && ret != NVML_ERROR_INSUFFICIENT_SIZE) {
            return -1;
        }
        nvmlProcessInfo_t *buf = calloc(n ? n : 1, sizeof(*buf));
        if (!buf) {
            return -1;
        }
        ret = fn(dev, &n, buf);
        if (ret != NVML_SUCCESS) {
            free(buf);
            return -1;
        }
        proc_rec *recs = calloc(n ? n : 1, sizeof(*recs));
        if (!recs) {
            free(buf);
            return -1;
        }
        for (unsigned int i = 0; i < n; i++) {
            recs[i].pid = buf[i].pid;
            recs[i].used = buf[i].usedGpuMemory;
        }
        free(buf);
        *out = recs;
        *out_count = n;
        return 0;
    }

    if (api->procs_version == NVML_PROCS_V2) {
        nvmlReturn_t (*fn)(nvmlDevice_t, unsigned int *,
                           nvmlProcessInfo_v2_t *) =
            graphics ? api->device_get_graphics_procs_v2
                     : api->device_get_compute_procs_v2;
        if (!fn) {
            return -1;
        }
        unsigned int n = 0;
        nvmlReturn_t ret = fn(dev, &n, NULL);
        if (ret == NVML_SUCCESS && n == 0) {
            return 0;
        }
        if (ret != NVML_SUCCESS && ret != NVML_ERROR_INSUFFICIENT_SIZE) {
            return -1;
        }
        nvmlProcessInfo_v2_t *buf = calloc(n ? n : 1, sizeof(*buf));
        if (!buf) {
            return -1;
        }
        ret = fn(dev, &n, buf);
        if (ret != NVML_SUCCESS) {
            free(buf);
            return -1;
        }
        proc_rec *recs = calloc(n ? n : 1, sizeof(*recs));
        if (!recs) {
            free(buf);
            return -1;
        }
        for (unsigned int i = 0; i < n; i++) {
            recs[i].pid = buf[i].pid;
            recs[i].used = buf[i].usedGpuMemory;
        }
        free(buf);
        *out = recs;
        *out_count = n;
        return 0;
    }

    return -1;
}

/* The NVML "not available" sentinel for usedGpuMemory. */
#define NVML_USED_MEM_NA ((unsigned long long)-1)

/* Wire one process's nodes/edges onto an already-created device node. */
static void attach_process(graph *g, uint32_t device_id, const char *dev_uuid,
                           const proc_rec *p, const char *kind)
{
    char key[96];
    snprintf(key, sizeof(key), "proc:%u", p->pid);
    int created = 0;
    uint32_t proc_id = graph_upsert_node(g, NODE_PROCESS, key, &created);
    if (proc_id == GRAPH_INVALID_ID) {
        return;
    }
    if (created) {
        procinfo_fill(graph_node_props(g, proc_id), (long)p->pid);
    }
    graph_add_edge_unique(g, EDGE_RUNS_ON, proc_id, device_id);

    snprintf(key, sizeof(key), "alloc:%u:%s:%s", p->pid,
             dev_uuid ? dev_uuid : "?", kind);
    uint32_t alloc_id = graph_upsert_node(g, NODE_ALLOCATION, key, &created);
    if (alloc_id == GRAPH_INVALID_ID) {
        return;
    }
    json_value *ap = graph_node_props(g, alloc_id);
    json_object_set_string(ap, "kind", kind);
    if (p->used != NVML_USED_MEM_NA) {
        json_object_set_number(ap, "bytes", (double)p->used);
    }
    graph_add_edge_unique(g, EDGE_ALLOCATES, proc_id, alloc_id);
    graph_add_edge_unique(g, EDGE_LOCATED_ON, alloc_id, device_id);
}

static void enumerate_procs(const nvml_api *api, nvmlDevice_t dev,
                            graph *g, uint32_t device_id, const char *dev_uuid)
{
    static const struct {
        int graphics;
        const char *kind;
    } kinds[] = {{0, "compute"}, {1, "graphics"}};

    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        proc_rec *recs = NULL;
        unsigned int n = 0;
        if (collect_procs(api, dev, kinds[k].graphics, &recs, &n) != 0) {
            continue;
        }
        for (unsigned int i = 0; i < n; i++) {
            attach_process(g, device_id, dev_uuid, &recs[i], kinds[k].kind);
        }
        free(recs);
    }
}

/* Read scalar/dynamic device fields into a node's props. `uuid_out` (size cap)
 * receives the device UUID if available (empty string otherwise). */
static void fill_device_fields(const nvml_api *api, nvmlDevice_t dev,
                               json_value *props, const char *driver_version,
                               int have_cuda, int cuda_version,
                               char *uuid_out, size_t uuid_cap)
{
    json_object_set_string(props, "vendor", "nvidia");

    char name[NVML_DEVICE_NAME_BUFFER_SIZE];
    if (api->device_get_name &&
        api->device_get_name(dev, name, sizeof(name)) == NVML_SUCCESS) {
        json_object_set_string(props, "model", name);
    }

    uuid_out[0] = '\0';
    char uuid[NVML_DEVICE_UUID_BUFFER_SIZE];
    if (api->device_get_uuid &&
        api->device_get_uuid(dev, uuid, sizeof(uuid)) == NVML_SUCCESS) {
        json_object_set_string(props, "uuid", uuid);
        snprintf(uuid_out, uuid_cap, "%s", uuid);
    }

    nvmlPciInfo_t pci;
    if (api->device_get_pci_info &&
        api->device_get_pci_info(dev, &pci) == NVML_SUCCESS) {
        json_object_set_string(props, "pci_bus_id", pci.busId);
    }

    if (driver_version && *driver_version) {
        json_object_set_string(props, "driver_version", driver_version);
    }
    if (have_cuda) {
        char cuda[16];
        snprintf(cuda, sizeof(cuda), "%d.%d", cuda_version / 1000,
                 (cuda_version % 1000) / 10);
        json_object_set_string(props, "cuda_version", cuda);
    }

    nvmlMemory_t mem;
    if (api->device_get_memory_info &&
        api->device_get_memory_info(dev, &mem) == NVML_SUCCESS) {
        json_object_set_number(props, "mem_total_bytes", (double)mem.total);
        json_object_set_number(props, "mem_used_bytes", (double)mem.used);
        json_object_set_number(props, "mem_free_bytes", (double)mem.free);
    }

    nvmlUtilization_t util;
    if (api->device_get_utilization &&
        api->device_get_utilization(dev, &util) == NVML_SUCCESS) {
        json_object_set_number(props, "util_gpu_pct", util.gpu);
        json_object_set_number(props, "util_mem_pct", util.memory);
    }

    unsigned int v;
    if (api->device_get_temperature &&
        api->device_get_temperature(dev, NVML_TEMPERATURE_GPU, &v) ==
            NVML_SUCCESS) {
        json_object_set_number(props, "temp_c", v);
    }
    if (api->device_get_power_usage &&
        api->device_get_power_usage(dev, &v) == NVML_SUCCESS) {
        json_object_set_number(props, "power_w", (double)v / 1000.0);
    }
    if (api->device_get_power_limit &&
        api->device_get_power_limit(dev, &v) == NVML_SUCCESS) {
        json_object_set_number(props, "power_limit_w", (double)v / 1000.0);
    }
    if (api->device_get_clock_info &&
        api->device_get_clock_info(dev, NVML_CLOCK_SM, &v) == NVML_SUCCESS) {
        json_object_set_number(props, "clock_sm_mhz", v);
    }
    if (api->device_get_clock_info &&
        api->device_get_clock_info(dev, NVML_CLOCK_MEM, &v) == NVML_SUCCESS) {
        json_object_set_number(props, "clock_mem_mhz", v);
    }
}

/* Enumerate MIG instances on a parent device, modeling each as its own Device
 * node linked to the parent. */
static void enumerate_mig(const nvml_api *api, nvmlDevice_t parent,
                          unsigned int parent_index, const char *parent_uuid,
                          graph *g, uint32_t parent_id)
{
    if (!api->device_get_mig_mode || !api->device_get_mig_handle_by_index ||
        !api->device_get_max_mig_count) {
        return;
    }
    unsigned int current = 0, pending = 0;
    if (api->device_get_mig_mode(parent, &current, &pending) != NVML_SUCCESS ||
        current != NVML_DEVICE_MIG_ENABLE) {
        return;
    }
    json_object_set_bool(graph_node_props(g, parent_id), "mig_enabled", 1);

    unsigned int max = 0;
    if (api->device_get_max_mig_count(parent, &max) != NVML_SUCCESS) {
        return;
    }
    for (unsigned int i = 0; i < max; i++) {
        nvmlDevice_t mig;
        if (api->device_get_mig_handle_by_index(parent, i, &mig) !=
            NVML_SUCCESS) {
            continue; /* slot not instantiated */
        }
        char uuid[NVML_DEVICE_UUID_BUFFER_SIZE];
        char key[128];
        if (api->device_get_uuid &&
            api->device_get_uuid(mig, uuid, sizeof(uuid)) == NVML_SUCCESS) {
            snprintf(key, sizeof(key), "gpu:%s", uuid);
        } else {
            snprintf(key, sizeof(key), "gpu:nvidia:%u:mig:%u", parent_index, i);
        }
        int created = 0;
        uint32_t mig_id = graph_upsert_node(g, NODE_DEVICE, key, &created);
        if (mig_id == GRAPH_INVALID_ID) {
            continue;
        }
        json_value *mp = graph_node_props(g, mig_id);
        char mig_uuid[NVML_DEVICE_UUID_BUFFER_SIZE];
        fill_device_fields(api, mig, mp, NULL, 0, 0, mig_uuid,
                           sizeof(mig_uuid));
        json_object_set_bool(mp, "is_mig_instance", 1);
        json_object_set_number(mp, "mig_slot", i);
        if (parent_uuid && *parent_uuid) {
            json_object_set_string(mp, "mig_parent_uuid", parent_uuid);
        }
        unsigned int gi = 0, ci = 0;
        if (api->device_get_gpu_instance_id &&
            api->device_get_gpu_instance_id(mig, &gi) == NVML_SUCCESS) {
            json_object_set_number(mp, "gpu_instance_id", gi);
        }
        if (api->device_get_compute_instance_id &&
            api->device_get_compute_instance_id(mig, &ci) == NVML_SUCCESS) {
            json_object_set_number(mp, "compute_instance_id", ci);
        }

        graph_add_edge_unique(g, EDGE_LINKED_VIA, mig_id, parent_id);
        /* Processes are reported on the MIG instance handle. */
        enumerate_procs(api, mig, g, mig_id, mig_uuid[0] ? mig_uuid : NULL);
    }
}

int nvml_populate_with(const nvml_api *api, graph *g)
{
    if (!api || !g) {
        return -1;
    }

    char driver_version[NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE] = {0};
    if (api->system_get_driver_version) {
        api->system_get_driver_version(driver_version, sizeof(driver_version));
    }
    int cuda_version = 0;
    int have_cuda = api->system_get_cuda_driver_version &&
                    api->system_get_cuda_driver_version(&cuda_version) ==
                        NVML_SUCCESS;

    unsigned int count = 0;
    if (api->device_get_count(&count) != NVML_SUCCESS) {
        return -1;
    }
    log_debug("nvml: %u device(s)", count);

    for (unsigned int i = 0; i < count; i++) {
        nvmlDevice_t dev;
        if (api->device_get_handle_by_index(i, &dev) != NVML_SUCCESS) {
            continue;
        }
        char uuid[NVML_DEVICE_UUID_BUFFER_SIZE] = {0};
        char tmp_uuid[NVML_DEVICE_UUID_BUFFER_SIZE] = {0};
        /* Peek the UUID first to form a stable node key. */
        char key[128];
        if (api->device_get_uuid &&
            api->device_get_uuid(dev, uuid, sizeof(uuid)) == NVML_SUCCESS) {
            snprintf(key, sizeof(key), "gpu:%s", uuid);
        } else {
            snprintf(key, sizeof(key), "gpu:nvidia:%u", i);
        }
        int created = 0;
        uint32_t dev_id = graph_upsert_node(g, NODE_DEVICE, key, &created);
        if (dev_id == GRAPH_INVALID_ID) {
            continue;
        }
        json_value *props = graph_node_props(g, dev_id);
        json_object_set_number(props, "index", i);
        fill_device_fields(api, dev, props, driver_version, have_cuda,
                           cuda_version, tmp_uuid, sizeof(tmp_uuid));

        const char *dev_uuid = uuid[0] ? uuid : NULL;
        enumerate_procs(api, dev, g, dev_id, dev_uuid);
        enumerate_mig(api, dev, i, dev_uuid, g, dev_id);
    }
    return 0;
}

/* ----------------------------------------------------------------------- */
/* Registered backend (real driver)                                         */
/* ----------------------------------------------------------------------- */

static nvml_api g_api;
static int g_load_state = -1; /* -1 unknown, 0 unavailable, 1 available */

static void nvml_atexit(void)
{
    if (g_load_state == 1) {
        if (g_api.shutdown) {
            g_api.shutdown();
        }
        nvml_api_unload(&g_api);
        g_load_state = 0;
    }
}

static int nvml_probe(void)
{
    if (g_load_state != -1) {
        return g_load_state;
    }
    if (nvml_api_load(&g_api) != 0) {
        g_load_state = 0;
        return 0;
    }
    nvmlReturn_t ret = g_api.init();
    if (ret != NVML_SUCCESS) {
        log_debug("nvml: init failed (%d); NVIDIA unavailable", ret);
        nvml_api_unload(&g_api);
        g_load_state = 0;
        return 0;
    }
    atexit(nvml_atexit);
    g_load_state = 1;
    log_info("nvml: initialized");
    return 1;
}

static int nvml_populate(graph *g)
{
    return nvml_populate_with(&g_api, g);
}

const gpu_backend nvidia_nvml_backend = {
    .name = "nvidia-nvml",
    .probe = nvml_probe,
    .populate = nvml_populate,
};
