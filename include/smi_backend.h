/*
 * nvidia-smi CSV fallback backend, used only when NVML can't be dlopen-ed but
 * the CLI is present. The parsers are split out from the popen plumbing so
 * captured CSV fixtures can drive them directly in tests.
 *
 * Expected query columns (see smi_backend.c for the exact --query-gpu /
 * --query-compute-apps invocations).
 */
#ifndef GPU_GRAPH_SMI_BACKEND_H
#define GPU_GRAPH_SMI_BACKEND_H

#include "backend.h"
#include "graph.h"

/* Parse `--query-gpu` CSV (noheader,nounits) into Device nodes. 0 on success. */
int smi_parse_devices(const char *csv, graph *g);

/* Parse `--query-compute-apps` CSV into Process/Allocation nodes + edges,
 * joining to devices by gpu_uuid. 0 on success. */
int smi_parse_procs(const char *csv, graph *g);

extern const gpu_backend nvidia_smi_backend;

#endif /* GPU_GRAPH_SMI_BACKEND_H */
