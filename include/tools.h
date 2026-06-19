/*
 * MCP tool registry. Each tool advertises a name, human description, and a
 * JSON Schema (as a raw JSON string) for its arguments, plus a handler.
 *
 * A handler receives the parsed `arguments` object (may be NULL) and returns a
 * freshly allocated json_value representing its result payload. The framework
 * serializes that payload and wraps it in an MCP text content block. If the
 * handler sets *is_error to non-zero, the result is reported as a tool error.
 * Returning NULL signals an internal failure.
 */
#ifndef GPU_GRAPH_TOOLS_H
#define GPU_GRAPH_TOOLS_H

#include <stddef.h>

#include "json.h"

typedef json_value *(*tool_handler)(const json_value *arguments, int *is_error);

typedef struct {
    const char *name;
    const char *description;
    const char *input_schema; /* raw JSON Schema string */
    tool_handler handler;
} tool_def;

/* Returns the static tool table; *count receives the number of entries. */
const tool_def *tools_all(size_t *count);

/* Find a tool by name, or NULL if not registered. */
const tool_def *tools_find(const char *name);

#endif /* GPU_GRAPH_TOOLS_H */
