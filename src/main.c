/*
 * gpu-graph-mcp — entry point.
 *
 * A pure-C, zero-runtime-dependency MCP server that indexes the live state of
 * GPU/accelerator hardware into a queryable knowledge graph. Phase 1 wires up
 * the MCP stdio transport and a trivial connectivity tool.
 */
#include <stdio.h>
#include <string.h>

#include "backend.h"
#include "log.h"
#include "mcp.h"

static void print_usage(const char *argv0)
{
    fprintf(stderr,
            "Usage: %s [options]\n"
            "\n"
            "A knowledge-graph MCP server for GPU/accelerator state.\n"
            "Speaks the MCP stdio transport (JSON-RPC 2.0 on stdin/stdout).\n"
            "\n"
            "Options:\n"
            "  -v, --verbose   Enable debug logging (stderr).\n"
            "      --version   Print version and exit.\n"
            "  -h, --help      Show this help and exit.\n"
            "\n"
            "Environment:\n"
            "  GPU_GRAPH_LOG           error|warn|info|debug|trace (default: info)\n"
            "  GPU_GRAPH_REFRESH_MS    Snapshot cache TTL in ms (default: 1000;\n"
            "                          0 rebuilds on every call).\n"
            "  GPU_GRAPH_FULL_CMDLINE  Set to 1 to expose full process command\n"
            "                          lines (default: argv[0] basename only —\n"
            "                          full cmdlines can contain secrets).\n",
            argv0);
}

int main(int argc, char **argv)
{
    log_init_from_env();

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
        if (strcmp(argv[i], "--version") == 0) {
            printf("%s %s\n", MCP_SERVER_NAME, MCP_SERVER_VERSION);
            return 0;
        }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            log_set_level(LOG_DEBUG);
            continue;
        }
        fprintf(stderr, "unknown option: %s\n", argv[i]);
        print_usage(argv[0]);
        return 2;
    }

    int rc = mcp_run();
    backend_shutdown();
    return rc;
}
