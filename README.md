# gpu-graph-mcp

> A pure-C, zero-runtime-dependency [MCP](https://modelcontextprotocol.io/)
> server that indexes the live state of GPU/accelerator hardware into a
> queryable **knowledge graph**.

AI ops/infra agents managing GPU systems today shell out to `nvidia-smi` /
`rocm-smi`, parse the text, and repeat for every question — burning thousands of
tokens and unable to reason about *relationships* (which process owns which
allocation, which workload is serving which model). `gpu-graph-mcp` exposes a
coherent, queryable graph instead, answering structural questions with ~100×
fewer tokens than raw CLI dumps.

In the spirit of
[codebase-memory-mcp](https://deusdata.github.io/codebase-memory-mcp/) — single
static binary, MCP-compatible, knowledge-graph data model, token-efficient — but
applied to **hardware/system state** instead of source code.

**Status:** Phase 1 (M1) — MCP stdio transport + handshake + a trivial
connectivity tool. Hardware backends land in M2 (NVIDIA) and M3 (AMD). See the
[roadmap](#roadmap).

---

## Why

- **Cross-vendor parity.** NVIDIA and AMD are equal-priority first-class
  targets. Neither is "primary."
- **Works where upstream tools are broken.** On AMD Strix Halo (gfx1151) APUs,
  `amd-smi` reports `N/A` for power/clock/memory
  ([ROCm #6035](https://github.com/ROCm/ROCm/issues/6035)). We read the kernel's
  sysfs/hwmon paths directly, where the data actually lives.
- **Zero runtime dependencies.** Pure C11, single static binary. NVML / amd-smi
  are `dlopen`-ed *optionally* with graceful fallback — the binary builds and
  runs on machines with no GPU drivers at all.
- **Token-efficient by design.** The graph is the data model, not a metrics
  passthrough. Nodes have explicit types; edges carry meaning.

## Knowledge graph schema

**Nodes:** `Device`, `Process`, `Allocation`, `Workload`, `Kernel` (Phase 2),
`Driver`.

**Edges:** `RUNS_ON` (Process→Device), `ALLOCATES` (Process→Allocation),
`LOCATED_ON` (Allocation→Device), `MANAGED_BY` (Workload→Process), `LINKED_VIA`
(Device↔Device interconnect: NVLink / Infinity Fabric / PCIe peer).

## Build

Requires a C11 compiler, CMake ≥ 3.16, and `make`/`ninja`. No other
dependencies.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure   # run the test suite
```

The server binary is `build/gpu-graph-mcp`.

### Build options

| Option | Default | Effect |
| --- | --- | --- |
| `GPU_GRAPH_ASAN` | OFF | Build with AddressSanitizer + UBSan |
| `GPU_GRAPH_STATIC` | OFF | Fully static link (`-static`; needs static libc) |
| `GPU_GRAPH_WERROR` | OFF | Treat warnings as errors |
| `GPU_GRAPH_BUILD_TESTS` | ON | Build the unit + protocol tests |

## Use with an MCP client

The server speaks the MCP **stdio** transport (newline-delimited JSON-RPC 2.0).

### Claude Code

```sh
claude mcp add gpu-graph -- /absolute/path/to/build/gpu-graph-mcp
```

### Cursor / Zed / generic `mcp.json`

```json
{
  "mcpServers": {
    "gpu-graph": {
      "command": "/absolute/path/to/build/gpu-graph-mcp",
      "args": []
    }
  }
}
```

### Quick manual smoke test

```sh
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/list"}' \
  '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hello","arguments":{"name":"world"}}}' \
  | ./build/gpu-graph-mcp
```

You should see three JSON-RPC responses: the handshake, the tool list, and
`{"hello":"world","greeting_for":"world"}`.

## Tools

| Tool | Status | Description |
| --- | --- | --- |
| `hello` | ✅ M1 | Connectivity check; returns `{"hello":"world"}` |
| `get_devices` | 🔜 M2/M3 | All devices with summary state |
| `get_device(id)` | 🔜 M2/M3 | Detailed state for one device |
| `get_processes(device_id?)` | 🔜 M2/M3 | Processes using GPUs |
| `get_allocations(...)` | 🔜 M2/M3 | Memory allocations |
| `get_topology()` | 🔜 M2/M3 | Device interconnect graph |
| `query_graph(pattern)` | 🔜 M4 | Pattern query over the graph |

## Configuration

| Variable | Values | Default | Purpose |
| --- | --- | --- | --- |
| `GPU_GRAPH_LOG` | `error`/`warn`/`info`/`debug`/`trace` | `info` | Log verbosity (stderr only) |

> Diagnostics go to **stderr only** — stdout is reserved exclusively for the MCP
> transport.

## Architecture

```
src/json.c    Zero-dependency JSON value model, parser, serializer
src/log.c     Leveled diagnostic logging (stderr only)
src/tools.c   MCP tool registry + handlers
src/mcp.c     JSON-RPC 2.0 dispatch over the stdio transport
src/main.c    CLI entry point
```

Hardware backends (NVML, AMD sysfs) plug in behind the tool handlers and
populate an in-memory graph, refreshed on a configurable interval.

## Roadmap

- **M1 — Bootstrap** ✅ MCP stdio handshake + trivial tool (this release)
- **M2 — NVIDIA core** NVML dynamic loading + `nvidia-smi` fallback; populate
  Device/Process/Allocation nodes
- **M3 — AMD core** Direct sysfs/hwmon readers; explicit Strix Halo gfx1151 path
- **M4 — Graph queries** `query_graph` + token-efficiency benchmarks
- **M5 — v0.1.0** Installer, CI release binaries, full docs + benchmark report

## License

[MIT](LICENSE).
