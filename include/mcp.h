/*
 * MCP server over the stdio transport: newline-delimited JSON-RPC 2.0
 * messages on stdin/stdout. Handles initialize / tools/list / tools/call /
 * ping and dispatches to the tool registry.
 */
#ifndef GPU_GRAPH_MCP_H
#define GPU_GRAPH_MCP_H

#define MCP_SERVER_NAME "gpu-graph-mcp"

/* Injected by CMake from the project() VERSION (the single source of truth).
 * The fallback only exists for ad-hoc non-CMake compiles. */
#ifndef MCP_SERVER_VERSION
#define MCP_SERVER_VERSION "0.0.0-dev"
#endif

/* Latest MCP protocol revision we implement. We echo back the client's
 * requested version when it is a string we recognize, else advertise this. */
#define MCP_PROTOCOL_VERSION "2025-06-18"

/* Read and dispatch messages until stdin reaches EOF. Returns an exit code. */
int mcp_run(void);

#endif /* GPU_GRAPH_MCP_H */
