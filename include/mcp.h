/*
 * MCP server over the stdio transport: newline-delimited JSON-RPC 2.0
 * messages on stdin/stdout. Handles initialize / tools/list / tools/call /
 * ping and dispatches to the tool registry.
 */
#ifndef GPU_GRAPH_MCP_H
#define GPU_GRAPH_MCP_H

#define MCP_SERVER_NAME "gpu-graph-mcp"
#define MCP_SERVER_VERSION "0.1.0"

/* Latest MCP protocol revision we implement. We echo back the client's
 * requested version when it is a string we recognize, else advertise this. */
#define MCP_PROTOCOL_VERSION "2025-06-18"

/* Read and dispatch messages until stdin reaches EOF. Returns an exit code. */
int mcp_run(void);

#endif /* GPU_GRAPH_MCP_H */
