# gpu-graph-mcp

> A pure-C, zero-runtime-dependency [MCP](https://modelcontextprotocol.io/)
> server that indexes the live state of GPU/accelerator hardware into a
> queryable **knowledge graph**.

AI ops/infra agents managing GPU systems today shell out to `nvidia-smi` /
`rocm-smi`, parse the text, and repeat for every question — burning tokens and
unable to reason about *relationships* (which process owns which allocation,
which workload is serving which model). `gpu-graph-mcp` exposes a coherent,
queryable graph instead. In [measured benchmarks](docs/benchmarks/RESULTS.md) it
answers structural questions with **~4–9× fewer tokens** than raw CLI text for
typical inventory, rising to **~35×** for targeted relational queries that would
otherwise require dumping verbose `nvidia-smi -q` output.

In the spirit of
[codebase-memory-mcp](https://deusdata.github.io/codebase-memory-mcp/) — single
static binary, MCP-compatible, knowledge-graph data model, token-efficient — but
applied to **hardware/system state** instead of source code.

**Status:** v0.1.0. MCP stdio transport, NVIDIA (NVML + `nvidia-smi` fallback +
MIG) and AMD (sysfs/hwmon, incl. Strix Halo gfx1151) backends, a knowledge-graph
data model, and a Cypher-lite `query_graph`. **Linux** is the primary target;
macOS builds and speaks MCP but has no GPU backend yet. See the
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

## Install

One-liner (downloads a release binary, or builds from source if none matches):

```sh
curl -fsSL https://raw.githubusercontent.com/JeremiahM37/gpu-graph-mcp/main/scripts/install.sh | bash
```

Installs to `~/.local/bin/gpu-graph-mcp`. Override with `PREFIX=...`.

## Build from source

Requires a C11 compiler, CMake ≥ 3.16, and `make`/`ninja`. No other
dependencies.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure   # run the test suite
```

The server binary is `build/gpu-graph-mcp`. It links only against libc/libm and
(on Linux) libdl — no third-party runtime dependencies. NVML is loaded with
`dlopen` at runtime, so the binary runs unchanged on machines with no GPU driver.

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

| Tool | Arguments | Description |
| --- | --- | --- |
| `get_devices` | `format?` | All devices with summary state |
| `get_device` | `id` \| `uuid`, `format?` | One device + its processes & allocations |
| `get_processes` | `device_id?`, `format?` | Processes using GPUs |
| `get_allocations` | `device_id?`, `process_id?`, `format?` | Memory allocations |
| `query_graph` | `pattern` | Cypher-lite pattern query over the graph |
| `hello` | `name?` | Connectivity check; returns `{"hello":"world"}` |

`format: "summary"` returns a compact, token-lean projection (short keys, human
units, omitted zero/absent fields).

`query_graph` grammar:

```
MATCH (a[:Type]) [ -[:EDGE]-> (b[:Type]) ] [ WHERE a.field OP value [AND ...] ] RETURN a[, b]
```

Types: `Device`, `Process`, `Allocation`, `Workload`, `Driver`, `Kernel`.
Edges: `RUNS_ON`, `ALLOCATES`, `LOCATED_ON`, `MANAGED_BY`, `LINKED_VIA`.
`OP`: `=` `!=` `>` `<` `>=` `<=` `CONTAINS`. Values are quoted strings, numbers,
or `true`/`false`.

## Examples

```jsonc
// "Which processes are running on AMD GPUs, and on which device?"
query_graph { "pattern":
  "MATCH (p:Process)-[:RUNS_ON]->(d:Device) WHERE d.vendor = \"amd\" RETURN p, d" }

// "Show me every device that's an APU"
query_graph { "pattern": "MATCH (d:Device) WHERE d.is_apu = true RETURN d" }

// "Devices over 80% utilization"
query_graph { "pattern": "MATCH (d:Device) WHERE d.util_gpu_pct > 80 RETURN d" }

// Compact inventory glance
get_devices { "format": "summary" }
// -> [{"id":0,"gpu":"AMD Radeon 8060S Graphics (Strix Halo)",
//      "mem":"179/2048MiB","util_pct":0,"temp_c":35,"watts":24}]
```

## Token efficiency

Measured with tiktoken (`o200k_base`) — see
[`docs/benchmarks/RESULTS.md`](docs/benchmarks/RESULTS.md) and reproduce with
`python3 scripts/benchmark.py`:

| Scenario | reduction |
| --- | ---: |
| Inventory vs `nvidia-smi` table (summary) | ~3.8× |
| Detail vs `nvidia-smi -q` verbose (summary) | ~5.8× |
| "max-memory process + its GPU" vs full dump | ~5.8× |
| 8-GPU relational query vs `-q` dump | ~35× |

The biggest wins are targeted queries (return one fact, not a screen of text)
and avoiding re-dumping verbose CLI output for every question.

## Configuration

| Variable | Values | Default | Purpose |
| --- | --- | --- | --- |
| `GPU_GRAPH_LOG` | `error`/`warn`/`info`/`debug`/`trace` | `info` | Log verbosity (stderr only) |
| `GPU_GRAPH_REFRESH_MS` | milliseconds | `1000` | Snapshot cache TTL — how long a built graph is served before backends are re-polled (`0` = rebuild on every call) |
| `GPU_GRAPH_FULL_CMDLINE` | `1`/`true` to enable | off | **Privacy**: expose full process command lines in `Process` nodes. Off, only the argv[0] basename is shown — full command lines can contain secrets (tokens, passwords, URLs) that would flow to the MCP client |

> Diagnostics go to **stderr only** — stdout is reserved exclusively for the MCP
> transport.

## Architecture

```
src/json.c          Zero-dependency JSON value model, parser, serializer
src/graph.c         Typed knowledge graph (nodes/edges, upsert, projection)
src/backend.c       Backend registry + TTL snapshot cache
src/nvml_loader.c   dlopen + versioned-symbol resolution -> nvml_api table
src/nvml_backend.c  NVIDIA graph population (Device/Process/Allocation + MIG)
src/smi_backend.c   nvidia-smi CSV fallback
src/amd_backend.c   AMD sysfs/hwmon/KFD reader (Strix Halo gfx1151)
src/procinfo.c      Shared /proc reader (name, user, cmdline)
src/query.c         Cypher-lite query engine
src/tools.c         MCP tool registry + handlers (incl. summary encoding)
src/mcp.c           JSON-RPC 2.0 dispatch over the stdio transport
src/log.c           Leveled diagnostic logging (stderr only)
src/main.c          CLI entry point
```

Backends implement `probe()` + `populate()` and run into one in-memory graph,
cached for a configurable interval (`GPU_GRAPH_REFRESH_MS`, default 1s).

## Roadmap

- **M1 — Bootstrap** ✅ MCP stdio handshake + trivial tool
- **M2 — NVIDIA core** ✅ NVML dlopen + `nvidia-smi` fallback + MIG
- **M3 — AMD core** ✅ Direct sysfs/hwmon readers; Strix Halo gfx1151 path
- **M4 — Graph queries** ✅ `query_graph` + summary encoding + benchmarks
- **M5 — v0.1.0** ✅ Installer, CI release binaries, docs + benchmark report
- **Next** — device topology (`get_topology`, NVLink/Infinity Fabric), workload
  detection (vLLM/SGLang/Ollama), Intel + Apple Silicon, SQLite history

## License

[MIT](LICENSE).
