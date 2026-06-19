# Changelog

All notable changes to gpu-graph-mcp are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/), and the project aims to follow
[Semantic Versioning](https://semver.org/).

## [0.1.0] - 2026-06-19

First public release. A pure-C11, zero-runtime-dependency MCP server that
indexes live GPU/accelerator state into a queryable knowledge graph.

### Added
- **MCP stdio transport** — JSON-RPC 2.0 with `initialize` / `tools/list` /
  `tools/call` / `ping`, verified against the official MCP SDK client.
- **Zero-dependency JSON** value model, parser (UTF-8 + surrogate pairs), and
  shortest-round-trip serializer.
- **Knowledge graph** data model: typed `Device` / `Process` / `Allocation`
  nodes and `RUNS_ON` / `ALLOCATES` / `LOCATED_ON` / `MANAGED_BY` / `LINKED_VIA`
  edges, with natural-key dedup across backends.
- **NVIDIA backend** — NVML loaded via `dlopen` (never linked) with
  versioned-symbol resolution; `nvidia-smi` CSV fallback; MIG instance support;
  graceful no-driver path.
- **AMD backend** — direct sysfs/hwmon/KFD reads that work on Strix Halo
  (gfx1151) APUs where `amd-smi` returns N/A (ROCm #6035); per-process VRAM from
  DRM `fdinfo`; APU detection.
- **Tools** — `hello`, `get_devices`, `get_device`, `get_processes`,
  `get_allocations`, and `query_graph` (a Cypher-lite pattern language).
- **Compact `summary` encoding** for token-lean responses.
- **Benchmark** harness (`scripts/benchmark.py`) with measured token reductions.
- One-line installer, CI (build + test + ASan on Linux/macOS, Valgrind leak
  gate), and a cross-platform release workflow.

### Known limitations
- Linux is the primary target. macOS builds and speaks MCP but has no GPU
  backend yet (Apple Silicon is Phase 3). Windows is not yet supported (the
  backends rely on `/proc`, sysfs, and `dlopen`).
- Intel GPUs, NVLink/Infinity-Fabric topology, kernel-level introspection, and
  workload detection (vLLM/Ollama/etc.) are planned for later phases.

[0.1.0]: https://github.com/JeremiahM37/gpu-graph-mcp/releases/tag/v0.1.0
