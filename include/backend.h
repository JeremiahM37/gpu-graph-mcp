/*
 * Backend abstraction: each hardware source (NVML, nvidia-smi, AMD sysfs)
 * implements `probe` (is it usable here?) and `populate` (add nodes/edges to a
 * graph). The snapshot layer runs every probing backend into one graph, with a
 * short TTL cache so bursts of tool calls don't re-scan hardware repeatedly.
 *
 * Single-threaded model: backend_snapshot() returns a borrowed pointer owned by
 * the module, valid until the next backend_snapshot()/backend_shutdown() call.
 */
#ifndef GPU_GRAPH_BACKEND_H
#define GPU_GRAPH_BACKEND_H

#include <stddef.h>

#include "graph.h"

typedef struct gpu_backend {
    const char *name;
    int (*probe)(void);          /* 1 if usable on this host, else 0 */
    int (*populate)(graph *g);   /* add nodes/edges; 0 ok, -1 hard error */
} gpu_backend;

/* The registry (array of backend pointers) in priority order. */
const gpu_backend *const *backend_list(size_t *count);

/*
 * Return a graph reflecting current hardware state. Rebuilt from the backends
 * if the cache is older than the refresh interval (env GPU_GRAPH_REFRESH_MS,
 * default 1000; 0 forces a rebuild every call). Returns NULL only on OOM.
 * On a host with no GPUs this is a valid empty graph.
 */
graph *backend_snapshot(void);

/* Drop the cached snapshot so the next call rebuilds. */
void backend_invalidate(void);

/* Free cached state. Backends with their own teardown run their atexit hooks. */
void backend_shutdown(void);

#endif /* GPU_GRAPH_BACKEND_H */
