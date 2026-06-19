#include "tools.h"

#include <string.h>

#include "log.h"

/*
 * Phase 1 trivial tool: proves the protocol end-to-end. Returns {"hello":
 * "world"} plus an echo of an optional `name` argument so clients can verify
 * argument passing works.
 */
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

static const tool_def g_tools[] = {
    {
        .name = "hello",
        .description =
            "Trivial connectivity check. Returns {\"hello\":\"world\"}; "
            "echoes an optional `name` argument.",
        .input_schema =
            "{\"type\":\"object\","
            "\"properties\":{\"name\":{\"type\":\"string\","
            "\"description\":\"Optional name to echo back\"}},"
            "\"additionalProperties\":false}",
        .handler = tool_hello,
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
