#include "nvml_api.h"

#include <dlfcn.h>
#include <stddef.h>
#include <string.h>

#include "log.h"

/* Candidate SONAMEs, most-specific first. The ".so.1" form is what the driver
 * actually ships; the bare ".so" is a dev symlink that may be absent. */
static const char *const kLibNames[] = {
    "libnvidia-ml.so.1",
    "libnvidia-ml.so",
    NULL,
};

/* Resolve the first symbol in `names` that exists; NULL if none.
 * The void*->fn-pointer round-trip goes through an object pointer to keep
 * strict-ISO compilers quiet. */
static void *resolve_first(void *h, const char *const *names)
{
    for (; *names; names++) {
        void *sym = dlsym(h, *names);
        if (sym) {
            return sym;
        }
    }
    return NULL;
}

#define RESOLVE(field, ...)                                                  \
    do {                                                                    \
        static const char *const names[] = {__VA_ARGS__, NULL};             \
        void *sym = resolve_first(h, names);                                \
        memcpy(&api->field, &sym, sizeof(sym));                             \
    } while (0)

int nvml_api_load(nvml_api *api)
{
    memset(api, 0, sizeof(*api));

    void *h = NULL;
    for (const char *const *name = kLibNames; *name; name++) {
        h = dlopen(*name, RTLD_NOW | RTLD_LOCAL);
        if (h) {
            log_debug("nvml: loaded %s", *name);
            break;
        }
    }
    if (!h) {
        log_debug("nvml: no NVIDIA management library found");
        return -1;
    }
    api->handle = h;

    /* Required symbols. */
    RESOLVE(init, "nvmlInit_v2", "nvmlInit");
    RESOLVE(shutdown, "nvmlShutdown");
    RESOLVE(device_get_count, "nvmlDeviceGetCount_v2", "nvmlDeviceGetCount");
    RESOLVE(device_get_handle_by_index, "nvmlDeviceGetHandleByIndex_v2",
            "nvmlDeviceGetHandleByIndex");
    RESOLVE(device_get_name, "nvmlDeviceGetName");

    if (!api->init || !api->shutdown || !api->device_get_count ||
        !api->device_get_handle_by_index || !api->device_get_name) {
        log_warn("nvml: required symbols missing; treating NVML as unavailable");
        dlclose(h);
        memset(api, 0, sizeof(*api));
        return -1;
    }

    /* Optional scalar queries. */
    RESOLVE(error_string, "nvmlErrorString");
    RESOLVE(device_get_uuid, "nvmlDeviceGetUUID");
    RESOLVE(device_get_pci_info, "nvmlDeviceGetPciInfo_v3",
            "nvmlDeviceGetPciInfo_v2", "nvmlDeviceGetPciInfo");
    RESOLVE(device_get_memory_info, "nvmlDeviceGetMemoryInfo");
    RESOLVE(device_get_utilization, "nvmlDeviceGetUtilizationRates");
    RESOLVE(device_get_temperature, "nvmlDeviceGetTemperature");
    RESOLVE(device_get_power_usage, "nvmlDeviceGetPowerUsage");
    RESOLVE(device_get_power_limit, "nvmlDeviceGetEnforcedPowerLimit");
    RESOLVE(device_get_clock_info, "nvmlDeviceGetClockInfo");
    RESOLVE(system_get_driver_version, "nvmlSystemGetDriverVersion");
    RESOLVE(system_get_cuda_driver_version, "nvmlSystemGetCudaDriverVersion_v2",
            "nvmlSystemGetCudaDriverVersion");

    /* Process enumeration: prefer v3 (current struct), fall back to v2. */
    RESOLVE(device_get_compute_procs_v3,
            "nvmlDeviceGetComputeRunningProcesses_v3");
    RESOLVE(device_get_graphics_procs_v3,
            "nvmlDeviceGetGraphicsRunningProcesses_v3");
    RESOLVE(device_get_compute_procs_v2,
            "nvmlDeviceGetComputeRunningProcesses_v2");
    RESOLVE(device_get_graphics_procs_v2,
            "nvmlDeviceGetGraphicsRunningProcesses_v2");

    if (api->device_get_compute_procs_v3) {
        api->procs_version = NVML_PROCS_V3;
    } else if (api->device_get_compute_procs_v2) {
        api->procs_version = NVML_PROCS_V2;
    } else {
        api->procs_version = NVML_PROCS_NONE;
        log_debug("nvml: no supported process-enumeration symbol");
    }

    /* MIG (optional). */
    RESOLVE(device_get_mig_mode, "nvmlDeviceGetMigMode");
    RESOLVE(device_get_max_mig_count, "nvmlDeviceGetMaxMigDeviceCount");
    RESOLVE(device_get_mig_handle_by_index,
            "nvmlDeviceGetMigDeviceHandleByIndex");
    RESOLVE(device_get_gpu_instance_id, "nvmlDeviceGetGpuInstanceId");
    RESOLVE(device_get_compute_instance_id, "nvmlDeviceGetComputeInstanceId");

    return 0;
}

void nvml_api_unload(nvml_api *api)
{
    if (api && api->handle) {
        dlclose(api->handle);
    }
    if (api) {
        memset(api, 0, sizeof(*api));
    }
}
