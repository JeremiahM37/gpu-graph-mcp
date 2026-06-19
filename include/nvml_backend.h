/*
 * NVIDIA backend. The hardware-agnostic populate function takes an nvml_api
 * table so tests can drive it with a hand-built mock — no real driver or GPU
 * required.
 */
#ifndef GPU_GRAPH_NVML_BACKEND_H
#define GPU_GRAPH_NVML_BACKEND_H

#include "backend.h"
#include "graph.h"
#include "nvml_api.h"

/* Populate `g` with Device/Process/Allocation nodes (and MIG instances) read
 * through `api`. Returns 0 on success, -1 on a hard error. Per-call NVML
 * failures are non-fatal (the field is omitted). */
int nvml_populate_with(const nvml_api *api, graph *g);

/* The registered backend (probe + populate against the real driver). */
extern const gpu_backend nvidia_nvml_backend;

#endif /* GPU_GRAPH_NVML_BACKEND_H */
