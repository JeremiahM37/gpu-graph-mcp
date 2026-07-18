#include "mcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "log.h"
#include "tools.h"

/* JSON-RPC 2.0 standard error codes. */
#define RPC_PARSE_ERROR     (-32700)
#define RPC_INVALID_REQUEST (-32600)
#define RPC_METHOD_NOT_FOUND (-32601)
#define RPC_INVALID_PARAMS  (-32602)
#define RPC_INTERNAL_ERROR  (-32603)

/* ----------------------------------------------------------------------- */
/* Transport: one JSON value per line on stdout, flushed immediately.       */
/* ----------------------------------------------------------------------- */

static void send_message(json_value *msg)
{
    char *text = json_serialize(msg);
    if (!text) {
        log_error("failed to serialize outgoing message");
        return;
    }
    fputs(text, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    log_trace("--> %s", text);
    free(text);
}

/* Build the common {"jsonrpc":"2.0","id":<id>} envelope. id may be NULL. */
static json_value *new_response(const json_value *id)
{
    json_value *msg = json_new_object();
    if (!msg) {
        return NULL;
    }
    if (json_object_set_string(msg, "jsonrpc", "2.0") != 0) {
        json_free(msg);
        return NULL;
    }
    json_value *id_copy = id ? json_clone(id) : json_new_null();
    if (!id_copy || json_object_set(msg, "id", id_copy) != 0) {
        json_free(id_copy);
        json_free(msg);
        return NULL;
    }
    return msg;
}

/* Send a success response. Takes ownership of `result`. */
static void send_result(const json_value *id, json_value *result)
{
    json_value *msg = new_response(id);
    if (!msg || !result || json_object_set(msg, "result", result) != 0) {
        json_free(result);
        json_free(msg);
        log_error("failed to build result response");
        return;
    }
    send_message(msg);
    json_free(msg);
}

static void send_error(const json_value *id, int code, const char *message)
{
    json_value *msg = new_response(id);
    json_value *err = json_new_object();
    if (!msg || !err) {
        json_free(msg);
        json_free(err);
        return;
    }
    json_object_set_number(err, "code", code);
    json_object_set_string(err, "message", message);
    if (json_object_set(msg, "error", err) != 0) {
        json_free(err);
        json_free(msg);
        return;
    }
    send_message(msg);
    json_free(msg);
}

/* ----------------------------------------------------------------------- */
/* Method handlers                                                          */
/* ----------------------------------------------------------------------- */

/* MCP protocol revisions we actually implement (wire-compatible set). */
static int known_protocol(const char *v)
{
    static const char *const known[] = {"2024-11-05", "2025-03-26",
                                         "2025-06-18", NULL};
    for (int i = 0; known[i]; i++) {
        if (strcmp(v, known[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static void handle_initialize(const json_value *id, const json_value *params)
{
    const char *requested =
        json_as_string(json_object_get(params, "protocolVersion"));
    /* Echo the client's version only if we support it; otherwise advertise our
     * latest and let the client decide (per the MCP spec). */
    const char *proto = (requested && known_protocol(requested))
                            ? requested
                            : MCP_PROTOCOL_VERSION;

    json_value *result = json_new_object();
    if (!result) {
        send_error(id, RPC_INTERNAL_ERROR, "out of memory");
        return;
    }
    json_object_set_string(result, "protocolVersion", proto);

    json_value *caps = json_new_object();
    json_value *tools_cap = json_new_object();
    json_object_set_bool(tools_cap, "listChanged", 0);
    json_object_set(caps, "tools", tools_cap);
    json_object_set(result, "capabilities", caps);

    json_value *info = json_new_object();
    json_object_set_string(info, "name", MCP_SERVER_NAME);
    json_object_set_string(info, "version", MCP_SERVER_VERSION);
    json_object_set(result, "serverInfo", info);

    json_object_set_string(
        result, "instructions",
        "Query the live GPU/accelerator knowledge graph instead of parsing raw "
        "nvidia-smi/rocm-smi text. Start with get_devices (add "
        "format=\"summary\" for a compact view), then get_device/get_processes/"
        "get_allocations to drill in, or query_graph for relational questions "
        "(e.g. MATCH (p:Process)-[:RUNS_ON]->(d:Device) WHERE d.vendor=\"amd\" "
        "RETURN p, d). Node ids are stable within one response.");

    log_info("initialize: client protocolVersion=%s", proto);
    send_result(id, result);
}

static void handle_tools_list(const json_value *id)
{
    json_value *result = json_new_object();
    json_value *arr = json_new_array();
    if (!result || !arr) {
        json_free(result);
        json_free(arr);
        send_error(id, RPC_INTERNAL_ERROR, "out of memory");
        return;
    }

    size_t count;
    const tool_def *tools = tools_all(&count);
    for (size_t i = 0; i < count; i++) {
        json_value *entry = json_new_object();
        json_object_set_string(entry, "name", tools[i].name);
        json_object_set_string(entry, "description", tools[i].description);

        json_value *schema =
            json_parse(tools[i].input_schema, strlen(tools[i].input_schema));
        if (!schema) {
            /* A malformed embedded schema is a build-time bug; fail loudly. */
            log_error("tool '%s' has an invalid input_schema", tools[i].name);
            schema = json_new_object();
        }
        json_object_set(entry, "inputSchema", schema);
        json_array_append(arr, entry);
    }
    json_object_set(result, "tools", arr);
    send_result(id, result);
}

static void handle_tools_call(const json_value *id, const json_value *params)
{
    const char *name = json_as_string(json_object_get(params, "name"));
    if (!name) {
        send_error(id, RPC_INVALID_PARAMS, "missing tool name");
        return;
    }
    const tool_def *tool = tools_find(name);
    if (!tool) {
        send_error(id, RPC_INVALID_PARAMS, "unknown tool");
        return;
    }

    const json_value *arguments = json_object_get(params, "arguments");
    int is_error = 0;
    json_value *payload = tool->handler(arguments, &is_error);
    if (!payload) {
        send_error(id, RPC_INTERNAL_ERROR, "tool execution failed");
        return;
    }

    char *payload_text = json_serialize(payload);
    json_free(payload);
    if (!payload_text) {
        send_error(id, RPC_INTERNAL_ERROR, "failed to serialize tool result");
        return;
    }

    /* Wrap in an MCP tool result: a single text content block. */
    json_value *result = json_new_object();
    json_value *content = json_new_array();
    json_value *block = json_new_object();
    json_object_set_string(block, "type", "text");
    json_object_set_string(block, "text", payload_text);
    free(payload_text);
    json_array_append(content, block);
    json_object_set(result, "content", content);
    json_object_set_bool(result, "isError", is_error);

    send_result(id, result);
}

/* ----------------------------------------------------------------------- */
/* Dispatch                                                                 */
/* ----------------------------------------------------------------------- */

static void dispatch(const json_value *req)
{
    if (!json_is(req, JSON_OBJECT)) {
        send_error(NULL, RPC_INVALID_REQUEST, "request must be a JSON object");
        return;
    }

    const json_value *id = json_object_get(req, "id");
    const char *method = json_as_string(json_object_get(req, "method"));
    const json_value *params = json_object_get(req, "params");
    int is_notification = (id == NULL);

    /* An "id" member that is present but not a string or number (e.g. an
     * explicit null, which MCP forbids and JSON-RPC 2.0 discourages) makes the
     * message neither a valid request nor a notification. Reply with an
     * invalid-request error whose id is null, as the spec prescribes when the
     * request id is unusable — never echo the bogus id as if it were valid. */
    if (id && !json_is(id, JSON_STRING) && !json_is(id, JSON_NUMBER)) {
        send_error(NULL, RPC_INVALID_REQUEST,
                   "request id must be a string or number");
        return;
    }

    if (!method) {
        if (!is_notification) {
            send_error(id, RPC_INVALID_REQUEST, "missing method");
        }
        return;
    }

    log_debug("<-- method=%s%s", method, is_notification ? " (notification)" : "");

    /* A request without an id is a JSON-RPC notification: the server MUST NOT
     * reply. None of our notifications (notifications/initialized, .../cancelled)
     * require action, so ignore them uniformly. */
    if (is_notification) {
        return;
    }

    if (strcmp(method, "initialize") == 0) {
        handle_initialize(id, params);
    } else if (strcmp(method, "tools/list") == 0) {
        handle_tools_list(id);
    } else if (strcmp(method, "tools/call") == 0) {
        handle_tools_call(id, params);
    } else if (strcmp(method, "ping") == 0) {
        send_result(id, json_new_object());
    } else {
        send_error(id, RPC_METHOD_NOT_FOUND, "method not found");
    }
}

/* ----------------------------------------------------------------------- */
/* Main loop                                                                */
/* ----------------------------------------------------------------------- */

int mcp_run(void)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    log_info("%s %s ready on stdio (protocol %s)", MCP_SERVER_NAME,
             MCP_SERVER_VERSION, MCP_PROTOCOL_VERSION);

    while ((n = getline(&line, &cap, stdin)) != -1) {
        /* Trim trailing CR/LF and skip blank lines. */
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[--n] = '\0';
        }
        if (n == 0) {
            continue;
        }
        log_trace("recv %zd bytes", (size_t)n);

        json_value *req = json_parse(line, (size_t)n);
        if (!req) {
            log_warn("failed to parse incoming message");
            send_error(NULL, RPC_PARSE_ERROR, "parse error");
            continue;
        }
        dispatch(req);
        json_free(req);
    }

    free(line);
    log_info("stdin closed, shutting down");
    return 0;
}
