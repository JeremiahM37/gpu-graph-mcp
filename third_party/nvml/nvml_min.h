/*
 * Minimal vendored subset of NVIDIA's NVML headers — only the types, enums,
 * and struct layouts gpu-graph-mcp actually reads. This lets the project build
 * with zero external dependencies (no CUDA toolkit required); NVML itself is
 * dlopen-ed at runtime.
 *
 * The struct layouts here MUST be ABI-identical to the driver's, because NVML
 * writes into these via the resolved function version. See the process-info
 * version notes below.
 *
 * Derived from the public NVML API (docs.nvidia.com/deploy/nvml-api). NVML is
 * distributed under NVIDIA's license; these are interface declarations only.
 */
#ifndef GPU_GRAPH_NVML_MIN_H
#define GPU_GRAPH_NVML_MIN_H

typedef struct nvmlDevice_st *nvmlDevice_t;

typedef int nvmlReturn_t;
#define NVML_SUCCESS 0
#define NVML_ERROR_UNINITIALIZED 1
#define NVML_ERROR_INVALID_ARGUMENT 2
#define NVML_ERROR_NOT_SUPPORTED 3
#define NVML_ERROR_NO_PERMISSION 4
#define NVML_ERROR_NOT_FOUND 6
#define NVML_ERROR_INSUFFICIENT_SIZE 7
#define NVML_ERROR_DRIVER_NOT_LOADED 9
#define NVML_ERROR_LIBRARY_NOT_FOUND 12
#define NVML_ERROR_FUNCTION_NOT_FOUND 13
#define NVML_ERROR_UNKNOWN 999

#define NVML_TEMPERATURE_GPU 0

#define NVML_CLOCK_GRAPHICS 0
#define NVML_CLOCK_SM 1
#define NVML_CLOCK_MEM 2

#define NVML_DEVICE_NAME_BUFFER_SIZE 64
#define NVML_DEVICE_UUID_BUFFER_SIZE 80
#define NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE 80
#define NVML_DEVICE_PCI_BUS_ID_BUFFER_SIZE 32
#define NVML_DEVICE_PCI_BUS_ID_BUFFER_V2_SIZE 16

/* nvmlDeviceGetMigMode current mode value. */
#define NVML_DEVICE_MIG_ENABLE 1

typedef struct {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
} nvmlMemory_t;

typedef struct {
    unsigned int gpu;    /* % of time over the past sample period */
    unsigned int memory; /* % of time memory was read/written     */
} nvmlUtilization_t;

typedef struct {
    char busIdLegacy[NVML_DEVICE_PCI_BUS_ID_BUFFER_V2_SIZE];
    unsigned int domain;
    unsigned int bus;
    unsigned int device;
    unsigned int pciDeviceId;
    unsigned int pciSubSystemId;
    char busId[NVML_DEVICE_PCI_BUS_ID_BUFFER_SIZE];
} nvmlPciInfo_t;

/*
 * Process-info layout history (the field set grew over time). The resolved
 * function version dictates which struct the driver writes, so we keep both and
 * the loader records which one to use. Sizes (x86_64): v3 = 32 bytes,
 * v2 = 24 bytes — must match the driver exactly for correct array striding.
 */

/* Used by nvmlDeviceGet{Compute,Graphics}RunningProcesses_v3. */
typedef struct {
    unsigned int pid;
    unsigned long long usedGpuMemory;
    unsigned int gpuInstanceId;
    unsigned int computeInstanceId;
    unsigned long long usedGpuCcProtectedMemory;
} nvmlProcessInfo_t;

/* Frozen layout used by the _v2 entry points. */
typedef struct {
    unsigned int pid;
    unsigned long long usedGpuMemory;
    unsigned int gpuInstanceId;
    unsigned int computeInstanceId;
} nvmlProcessInfo_v2_t;

#endif /* GPU_GRAPH_NVML_MIN_H */
