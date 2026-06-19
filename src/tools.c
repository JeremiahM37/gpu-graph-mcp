#include "tools.h"

#include <string.h>

#include "backend.h"
#include "graph.h"
#include "log.h"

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

/* Resolve a device node id from arguments: `id` (node id) or `uuid` (string).
 * Returns GRAPH_INVALID_ID if not found / not specified. */
static uint32_t resolve_device(graph *g, const json_value *args)
{
    const json_value *idv = json_object_get(args, "id");
    if (json_is(idv, JSON_NUMBER)) {
        uint32_t id = (uint32_t)json_as_number(idv, -1);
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

static json_value *collect_nodes(graph *g, node_type type)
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
        json_value *obj = graph_node_to_json(n);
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
    (void)args;
    *is_error = 0;
    graph *g = backend_snapshot();
    if (!g) {
        return json_new_array();
    }
    return collect_nodes(g, NODE_DEVICE);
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
    uint32_t dev = resolve_device(g, args);
    if (dev == GRAPH_INVALID_ID) {
        json_object_set(result, "device", json_new_null());
        return result;
    }
    json_object_set(result, "device", graph_node_to_json(graph_get_node(g, dev)));

    json_value *procs = json_new_array();
    json_value *allocs = json_new_array();
    for (size_t i = 0; i < graph_node_count(g); i++) {
        graph_node *n = graph_node_at(g, i);
        if (n->type == NODE_PROCESS &&
            node_connected(g, n->id, EDGE_RUNS_ON, dev, DIR_FROM)) {
            json_array_append(procs, graph_node_to_json(n));
        } else if (n->type == NODE_ALLOCATION &&
                   node_connected(g, n->id, EDGE_LOCATED_ON, dev, DIR_FROM)) {
            json_array_append(allocs, graph_node_to_json(n));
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
    const json_value *dv = json_object_get(args, "device_id");
    int filter = json_is(dv, JSON_NUMBER);
    uint32_t dev = filter ? (uint32_t)json_as_number(dv, -1) : GRAPH_INVALID_ID;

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
        json_array_append(arr, graph_node_to_json(n));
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
    const json_value *dv = json_object_get(args, "device_id");
    const json_value *pv = json_object_get(args, "process_id");
    int dfilter = json_is(dv, JSON_NUMBER);
    int pfilter = json_is(pv, JSON_NUMBER);
    uint32_t dev = dfilter ? (uint32_t)json_as_number(dv, -1) : GRAPH_INVALID_ID;
    uint32_t proc = pfilter ? (uint32_t)json_as_number(pv, -1) : GRAPH_INVALID_ID;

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
        json_array_append(arr, graph_node_to_json(n));
    }
    return arr;
}

/* ----------------------------------------------------------------------- */
/* Registry                                                                 */
/* ----------------------------------------------------------------------- */

#define SCHEMA_EMPTY "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}"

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
        .input_schema = SCHEMA_EMPTY,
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
            "\"uuid\":{\"type\":\"string\",\"description\":\"Device UUID\"}},"
            "\"additionalProperties\":false}",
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
            "\"description\":\"Only processes running on this device node id\"}},"
            "\"additionalProperties\":false}",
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
            "\"process_id\":{\"type\":\"integer\",\"description\":\"Process node id\"}},"
            "\"additionalProperties\":false}",
        .handler = tool_get_allocations,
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
