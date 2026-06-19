#include "tools.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "graph.h"
#include "log.h"
#include "query.h"

/* ----------------------------------------------------------------------- */
/* hello — Phase 1 connectivity check                                       */
/* ----------------------------------------------------------------------- */

static json_value *tool_hello(const json_value *arguments, int *is_error)
{
    *is_error = 0;
    json_value *result = json_new_object();
    if (!result) {
        return NULL;
    }
    if (json_object_set_string(result, "hello", "world") != 0) {
        json_free(result);
        return NULL;
    }
    const char *name = json_as_string(json_object_get(arguments, "name"));
    if (name) {
        json_object_set_string(result, "greeting_for", name);
    }
    log_debug("hello tool invoked (name=%s)", name ? name : "(none)");
    return result;
}

/* ----------------------------------------------------------------------- */
/* Graph query helpers                                                      */
/* ----------------------------------------------------------------------- */

/* Read a node id argument that may be a JSON number or a numeric string
 * (LLM clients sometimes stringify integers). GRAPH_INVALID_ID if absent. */
static uint32_t arg_node_id(const json_value *args, const char *key)
{
    const json_value *v = json_object_get(args, key);
    if (json_is(v, JSON_NUMBER)) {
        double d = json_as_number(v, -1);
        return d >= 0 ? (uint32_t)d : GRAPH_INVALID_ID;
    }
    const char *s = json_as_string(v);
    if (s && *s) {
        char *end = NULL;
        long n = strtol(s, &end, 10);
        if (*end == '\0' && n >= 0) {
            return (uint32_t)n;
        }
    }
    return GRAPH_INVALID_ID;
}

/* Resolve a device node id from arguments: `id` (node id) or `uuid` (string).
 * Returns GRAPH_INVALID_ID if not found / not specified. */
static uint32_t resolve_device(graph *g, const json_value *args)
{
    uint32_t id = arg_node_id(args, "id");
    if (id != GRAPH_INVALID_ID) {
        graph_node *n = graph_get_node(g, id);
        if (n && n->type == NODE_DEVICE) {
            return id;
        }
    }
    const char *uuid = json_as_string(json_object_get(args, "uuid"));
    if (uuid) {
        for (size_t i = 0; i < graph_node_count(g); i++) {
            graph_node *n = graph_node_at(g, i);
            if (n->type != NODE_DEVICE) {
                continue;
            }
            const char *u = json_as_string(json_object_get(n->props, "uuid"));
            if (u && strcmp(u, uuid) == 0) {
                return n->id;
            }
        }
    }
    return GRAPH_INVALID_ID;
}

/* Append nodes of `type` to `arr`. If `via` is a valid edge type and
 * `anchor` is a valid node id, only include nodes connected to `anchor` by an
 * edge of that type in the requested direction. */
typedef enum { DIR_FROM, DIR_TO } edge_dir;

static int node_connected(graph *g, uint32_t node_id, edge_type et,
                          uint32_t anchor, edge_dir dir)
{
    for (size_t i = 0; i < graph_edge_count(g); i++) {
        graph_edge *e = graph_edge_at(g, i);
        if (e->type != et) {
            continue;
        }
        if (dir == DIR_FROM && e->from == node_id && e->to == anchor) {
            return 1;
        }
        if (dir == DIR_TO && e->to == node_id && e->from == anchor) {
            return 1;
        }
    }
    return 0;
}

/* True when arguments request the compact "summary" encoding. */
static int want_summary(const json_value *args)
{
    const char *fmt = json_as_string(json_object_get(args, "format"));
    return fmt && strcmp(fmt, "summary") == 0;
}

static double prop_num(const json_value *p, const char *k)
{
    return json_as_number(json_object_get(p, k), -1);
}

/* Compact, token-lean rendering of a node: short keys, human units, and
 * absent/zero fields omitted. Lossy by design — for inventory glances. */
static json_value *summarize_node(graph_node *n)
{
    json_value *o = json_new_object();
    if (!o) {
        return NULL;
    }
    json_object_set_number(o, "id", n->id);
    const json_value *p = n->props;
    switch (n->type) {
    case NODE_DEVICE: {
        const char *model = json_as_string(json_object_get(p, "model"));
        const char *vendor = json_as_string(json_object_get(p, "vendor"));
        json_object_set_string(o, "gpu", model ? model : (vendor ? vendor : "GPU"));
        double tot = prop_num(p, "mem_total_bytes");
        double used = prop_num(p, "mem_used_bytes");
        if (tot >= 0 && used >= 0) {
            char mem[48];
            snprintf(mem, sizeof(mem), "%.0f/%.0fMiB", used / 1048576.0,
                     tot / 1048576.0);
            json_object_set_string(o, "mem", mem);
        }
        double util = prop_num(p, "util_gpu_pct");
        if (util >= 0) {
            json_object_set_number(o, "util_pct", util);
        }
        double temp = prop_num(p, "temp_c");
        if (temp >= 0) {
            json_object_set_number(o, "temp_c", temp);
        }
        double watts = prop_num(p, "power_w");
        if (watts >= 0) {
            json_object_set_number(o, "watts", watts);
        }
        break;
    }
    case NODE_PROCESS: {
        double pid = prop_num(p, "pid");
        if (pid >= 0) {
            json_object_set_number(o, "pid", pid);
        }
        const char *name = json_as_string(json_object_get(p, "name"));
        if (name) {
            json_object_set_string(o, "name", name);
        }
        break;
    }
    case NODE_ALLOCATION: {
        double bytes = prop_num(p, "bytes");
        if (bytes >= 0) {
            char mb[32];
            snprintf(mb, sizeof(mb), "%.0fMiB", bytes / 1048576.0);
            json_object_set_string(o, "mem", mb);
        }
        const char *kind = json_as_string(json_object_get(p, "kind"));
        if (kind) {
            json_object_set_string(o, "kind", kind);
        }
        break;
    }
    default:
        break;
    }
    return o;
}

static json_value *render_node(graph_node *n, int summary)
{
    return summary ? summarize_node(n) : graph_node_to_json(n);
}

static json_value *collect_nodes(graph *g, node_type type, int summary)
{
    json_value *arr = json_new_array();
    if (!arr) {
        return NULL;
    }
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type != type) {
            continue;
        }
        json_value *obj = render_node(n, summary);
        if (!obj || json_array_append(arr, obj) != 0) {
            json_free(obj);
            json_free(arr);
            return NULL;
        }
    }
    return arr;
}

/* ----------------------------------------------------------------------- */
/* get_devices                                                              */
/* ----------------------------------------------------------------------- */

static json_value *tool_get_devices(const json_value *args, int *is_error)
{
    *is_error = 0;
    graph *g = backend_snapshot();
    if (!g) {
        return json_new_array();
    }
    return collect_nodes(g, NODE_DEVICE, want_summary(args));
}

/* ----------------------------------------------------------------------- */
/* get_device — one device with its processes + allocations                 */
/* ----------------------------------------------------------------------- */

static json_value *tool_get_device(const json_value *args, int *is_error)
{
    *is_error = 0;
    graph *g = backend_snapshot();
    json_value *result = json_new_object();
    if (!g || !result) {
        return result;
    }
    int summary = want_summary(args);
    uint32_t dev = resolve_device(g, args);
    if (dev == GRAPH_INVALID_ID) {
        json_object_set(result, "device", json_new_null());
        return result;
    }
    json_object_set(result, "device",
                    render_node(graph_get_node(g, dev), summary));

    json_value *procs = json_new_array();
    json_value *allocs = json_new_array();
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type == NODE_PROCESS &&
            node_connected(g, n->id, EDGE_RUNS_ON, dev, DIR_FROM)) {
            json_array_append(procs, render_node(n, summary));
        } else if (n->type == NODE_ALLOCATION &&
                   node_connected(g, n->id, EDGE_LOCATED_ON, dev, DIR_FROM)) {
            json_array_append(allocs, render_node(n, summary));
        }
    }
    json_object_set(result, "processes", procs);
    json_object_set(result, "allocations", allocs);
    return result;
}

/* ----------------------------------------------------------------------- */
/* get_processes — optionally filtered by device_id                         */
/* ----------------------------------------------------------------------- */

static json_value *tool_get_processes(const json_value *args, int *is_error)
{
    *is_error = 0;
    graph *g = backend_snapshot();
    if (!g) {
        return json_new_array();
    }
    uint32_t dev = arg_node_id(args, "device_id");
    int filter = dev != GRAPH_INVALID_ID;
    int summary = want_summary(args);

    json_value *arr = json_new_array();
    if (!arr) {
        return NULL;
    }
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type != NODE_PROCESS) {
            continue;
        }
        if (filter && !node_connected(g, n->id, EDGE_RUNS_ON, dev, DIR_FROM)) {
            continue;
        }
        json_array_append(arr, render_node(n, summary));
    }
    return arr;
}

/* ----------------------------------------------------------------------- */
/* get_allocations — optionally filtered by device_id and/or process_id     */
/* ----------------------------------------------------------------------- */

static json_value *tool_get_allocations(const json_value *args, int *is_error)
{
    *is_error = 0;
    graph *g = backend_snapshot();
    if (!g) {
        return json_new_array();
    }
    uint32_t dev = arg_node_id(args, "device_id");
    uint32_t proc = arg_node_id(args, "process_id");
    int dfilter = dev != GRAPH_INVALID_ID;
    int pfilter = proc != GRAPH_INVALID_ID;
    int summary = want_summary(args);

    json_value *arr = json_new_array();
    if (!arr) {
        return NULL;
    }
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type != NODE_ALLOCATION) {
            continue;
        }
        if (dfilter &&
            !node_connected(g, n->id, EDGE_LOCATED_ON, dev, DIR_FROM)) {
            continue;
        }
        if (pfilter &&
            !node_connected(g, n->id, EDGE_ALLOCATES, proc, DIR_TO)) {
            continue;
        }
        json_array_append(arr, render_node(n, summary));
    }
    return arr;
}

/* ----------------------------------------------------------------------- */
/* query_graph — Cypher-lite pattern query                                  */
/* ----------------------------------------------------------------------- */

static json_value *tool_query_graph(const json_value *args, int *is_error)
{
    *is_error = 0;
    const char *pattern = json_as_string(json_object_get(args, "pattern"));
    if (!pattern) {
        *is_error = 1;
        json_value *e = json_new_object();
        json_object_set_string(e, "error", "missing required 'pattern' argument");
        return e;
    }
    graph *g = backend_snapshot();
    const char *err = NULL;
    json_value *rows = query_run(g, pattern, &err);
    if (!rows) {
        *is_error = 1;
        json_value *e = json_new_object();
        json_object_set_string(e, "error", err ? err : "query failed");
        return e;
    }
    return rows;
}

/* ----------------------------------------------------------------------- */
/* Registry                                                                 */
/* ----------------------------------------------------------------------- */

/* Reusable JSON Schema fragment for the optional compact-output switch. */
#define FORMAT_PROP \
    "\"format\":{\"type\":\"string\",\"enum\":[\"full\",\"summary\"]," \
    "\"description\":\"'summary' returns a compact, token-lean projection\"}"

static const tool_def g_tools[] = {
    {
        .name = "hello",
        .description = "Trivial connectivity check. Returns {\"hello\":\"world\"}; "
                       "echoes an optional `name` argument.",
        .input_schema =
            "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\","
            "\"description\":\"Optional name to echo back\"}},"
            "\"additionalProperties\":false}",
        .handler = tool_hello,
    },
    {
        .name = "get_devices",
        .description =
            "List all GPU/accelerator devices with summary state (vendor, "
            "model, memory, utilization, temperature, power). Returns an array "
            "of Device nodes.",
        .input_schema = "{\"type\":\"object\",\"properties\":{" FORMAT_PROP
                        "},\"additionalProperties\":false}",
        .handler = tool_get_devices,
    },
    {
        .name = "get_device",
        .description =
            "Detailed state for one device plus the processes and allocations "
            "on it. Identify the device by `id` (node id) or `uuid`.",
        .input_schema =
            "{\"type\":\"object\",\"properties\":{"
            "\"id\":{\"type\":\"integer\",\"description\":\"Device node id\"},"
            "\"uuid\":{\"type\":\"string\",\"description\":\"Device UUID\"},"
            FORMAT_PROP "},\"additionalProperties\":false}",
        .handler = tool_get_device,
    },
    {
        .name = "get_processes",
        .description =
            "Processes using GPUs. Optionally filter to one device with "
            "`device_id`. Returns an array of Process nodes.",
        .input_schema =
            "{\"type\":\"object\",\"properties\":{"
            "\"device_id\":{\"type\":\"integer\","
            "\"description\":\"Only processes running on this device node id\"},"
            FORMAT_PROP "},\"additionalProperties\":false}",
        .handler = tool_get_processes,
    },
    {
        .name = "get_allocations",
        .description =
            "GPU memory allocations. Optionally filter by `device_id` and/or "
            "`process_id`. Returns an array of Allocation nodes.",
        .input_schema =
            "{\"type\":\"object\",\"properties\":{"
            "\"device_id\":{\"type\":\"integer\",\"description\":\"Device node id\"},"
            "\"process_id\":{\"type\":\"integer\",\"description\":\"Process node id\"},"
            FORMAT_PROP "},\"additionalProperties\":false}",
        .handler = tool_get_allocations,
    },
    {
        .name = "query_graph",
        .description =
            "Run a Cypher-lite pattern query over the GPU knowledge graph. "
            "Grammar: MATCH (a[:Type]) [-[:EDGE]->(b[:Type])] [WHERE a.field OP "
            "value [AND ...]] RETURN a[, b]. Types: Device, Process, "
            "Allocation, Workload, Driver, Kernel. Edges: RUNS_ON, ALLOCATES, "
            "LOCATED_ON, MANAGED_BY, LINKED_VIA. OP: = != > < >= <= CONTAINS. "
            "Example: MATCH (p:Process)-[:RUNS_ON]->(d:Device) WHERE d.vendor = "
            "\"amd\" RETURN p, d",
        .input_schema =
            "{\"type\":\"object\",\"properties\":{"
            "\"pattern\":{\"type\":\"string\","
            "\"description\":\"The query pattern (see tool description)\"}},"
            "\"required\":[\"pattern\"],\"additionalProperties\":false}",
        .handler = tool_query_graph,
    },
};

const tool_def *tools_all(size_t *count)
{
    if (count) {
        *count = sizeof(g_tools) / sizeof(g_tools[0]);
    }
    return g_tools;
}

const tool_def *tools_find(const char *name)
{
    if (!name) {
        return NULL;
    }
    size_t count;
    const tool_def *tools = tools_all(&count);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(tools[i].name, name) == 0) {
            return &tools[i];
        }
    }
    return NULL;
}
