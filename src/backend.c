#include "backend.h"

#include <stdlib.h>
#include <time.h>

#include "log.h"

/* Backends defined in their own translation units, listed in priority order.
 * The nvidia-smi fallback's own probe() returns 0 when NVML is available, so
 * NVIDIA hardware is never double-counted. */
extern const gpu_backend nvidia_nvml_backend;
extern const gpu_backend nvidia_smi_backend;
extern const gpu_backend amd_sysfs_backend;

static const gpu_backend *const g_backends[] = {
    &nvidia_nvml_backend,
    &nvidia_smi_backend,
    &amd_sysfs_backend,
};

const gpu_backend *const *backend_list(size_t *count)
{
    if (count) {
        *count = sizeof(g_backends) / sizeof(g_backends[0]);
    }
    return g_backends;
}

static const gpu_backend *backend_at(size_t i)
{
    size_t n = sizeof(g_backends) / sizeof(g_backends[0]);
    return i < n ? g_backends[i] : NULL;
}

static size_t backend_count(void)
{
    return sizeof(g_backends) / sizeof(g_backends[0]);
}

/* ----------------------------------------------------------------------- */
/* TTL snapshot cache                                                       */
/* ----------------------------------------------------------------------- */

static graph *g_cache;
static long g_cache_ms;       /* monotonic ms at which g_cache was built */
static int g_have_cache;

static long now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static long refresh_interval_ms(void)
{
    const char *env = getenv("GPU_GRAPH_REFRESH_MS");
    if (env && *env) {
        char *endp = NULL;
        long v = strtol(env, &endp, 10);
        if (endp != env && v >= 0) {
            return v;
        }
    }
    return 1000;
}

void backend_invalidate(void)
{
    g_have_cache = 0;
}

static graph *build_snapshot(void)
{
    graph *g = graph_new();
    if (!g) {
        return NULL;
    }
    for (size_t i = 0; i < backend_count(); i++) {
        const gpu_backend *b = backend_at(i);
        if (!b || !b->probe || !b->populate) {
            continue;
        }
        if (!b->probe()) {
            log_debug("backend '%s' not usable on this host", b->name);
            continue;
        }
        log_debug("backend '%s' populating graph", b->name);
        if (b->populate(g) != 0) {
            log_warn("backend '%s' reported a populate error", b->name);
        }
    }
    log_debug("snapshot: %zu nodes, %zu edges", graph_node_count(g),
              graph_edge_count(g));
    return g;
}

graph *backend_snapshot(void)
{
    long interval = refresh_interval_ms();
    long now = now_ms();
    if (g_have_cache && interval > 0 && (now - g_cache_ms) < interval) {
        return g_cache;
    }
    graph *fresh = build_snapshot();
    if (!fresh) {
        /* Keep any stale cache rather than returning NULL outright. */
        return g_have_cache ? g_cache : NULL;
    }
    graph_free(g_cache);
    g_cache = fresh;
    g_cache_ms = now;
    g_have_cache = 1;
    return g_cache;
}

void backend_shutdown(void)
{
    graph_free(g_cache);
    g_cache = NULL;
    g_have_cache = 0;
}
