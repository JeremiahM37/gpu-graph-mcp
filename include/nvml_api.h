/*
 * NVML function-pointer table ("vtable"). nvml_api_load() dlopen-s the driver
 * library and resolves the newest available versioned symbol for each call.
 * Backend code (and tests, with a hand-built table) operate against this table
 * and never touch dlsym themselves.
 *
 * Optional pointers may be NULL when the driver doesn't export them; callers
 * must null-check before use. The two required-symbol groups (init/shutdown,
 * device enumeration) are guaranteed non-NULL when nvml_api_load() returns 0.
 */
#ifndef GPU_GRAPH_NVML_API_H
#define GPU_GRAPH_NVML_API_H

#include "nvml_min.h"

typedef enum {
    NVML_PROCS_NONE = 0,
    NVML_PROCS_V2,
    NVML_PROCS_V3
} nvml_procs_version;

typedef struct nvml_api {
    void *handle; /* dlopen handle (NULL for a test-injected table) */

    /* Required. */
    nvmlReturn_t (*init)(void);
    nvmlReturn_t (*shutdown)(void);
    nvmlReturn_t (*device_get_count)(unsigned int *);
    nvmlReturn_t (*device_get_handle_by_index)(unsigned int, nvmlDevice_t *);
    nvmlReturn_t (*device_get_name)(nvmlDevice_t, char *, unsigned int);

    /* Optional scalar/device queries. */
    const char *(*error_string)(nvmlReturn_t);
    nvmlReturn_t (*device_get_uuid)(nvmlDevice_t, char *, unsigned int);
    nvmlReturn_t (*device_get_pci_info)(nvmlDevice_t, nvmlPciInfo_t *);
    nvmlReturn_t (*device_get_memory_info)(nvmlDevice_t, nvmlMemory_t *);
    nvmlReturn_t (*device_get_utilization)(nvmlDevice_t, nvmlUtilization_t *);
    nvmlReturn_t (*device_get_temperature)(nvmlDevice_t, int, unsigned int *);
    nvmlReturn_t (*device_get_power_usage)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*device_get_power_limit)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*device_get_clock_info)(nvmlDevice_t, int, unsigned int *);
    nvmlReturn_t (*system_get_driver_version)(char *, unsigned int);
    nvmlReturn_t (*system_get_cuda_driver_version)(int *);

    /* Process enumeration. The active version tag selects which pointer +
     * struct the backend uses; exactly one of each (compute/graphics) pair is
     * set when the tag is non-NONE. */
    nvml_procs_version procs_version;
    nvmlReturn_t (*device_get_compute_procs_v3)(nvmlDevice_t, unsigned int *,
                                                nvmlProcessInfo_t *);
    nvmlReturn_t (*device_get_compute_procs_v2)(nvmlDevice_t, unsigned int *,
                                                nvmlProcessInfo_v2_t *);
    nvmlReturn_t (*device_get_graphics_procs_v3)(nvmlDevice_t, unsigned int *,
                                                 nvmlProcessInfo_t *);
    nvmlReturn_t (*device_get_graphics_procs_v2)(nvmlDevice_t, unsigned int *,
                                                 nvmlProcessInfo_v2_t *);

    /* MIG (optional; all NULL on consumer GPUs / older drivers). */
    nvmlReturn_t (*device_get_mig_mode)(nvmlDevice_t, unsigned int *,
                                        unsigned int *);
    nvmlReturn_t (*device_get_max_mig_count)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*device_get_mig_handle_by_index)(nvmlDevice_t, unsigned int,
                                                   nvmlDevice_t *);
    nvmlReturn_t (*device_get_gpu_instance_id)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*device_get_compute_instance_id)(nvmlDevice_t, unsigned int *);
} nvml_api;

/* dlopen NVML and resolve symbols. 0 on success (table filled), -1 if the
 * library cannot be loaded or a required symbol is missing. */
int nvml_api_load(nvml_api *api);

/* dlclose and zero the table. Safe on a zeroed/test table (no-op). */
void nvml_api_unload(nvml_api *api);

#endif /* GPU_GRAPH_NVML_API_H */
