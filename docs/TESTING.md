# Testing & validation

gpu-graph-mcp is validated by an automated suite (`ctest`) plus manual
end-to-end runs across several environments. This document records what was
exercised for v0.1.0.

## Automated suite (`ctest`)

| Test | Covers |
| --- | --- |
| `json` | JSON parse/serialize, UTF-8 + surrogate pairs, clone, round-trip, errors |
| `graph` | Node upsert/dedup, edges, unique edges, JSON projection |
| `nvml_backend` | NVIDIA population via a **mocked NVML table** incl. MIG — no GPU needed |
| `smi` | `nvidia-smi` CSV fallback parsing, incl. `[N/A]` and multi-GPU/process |
| `amd` | AMD field mapping against a **captured Strix Halo sysfs snapshot** |
| `query` | Cypher-lite grammar: filters (string/number/bool), CONTAINS, hops, errors |
| `protocol` | Black-box MCP handshake → tools/list → tools/call over stdio |

Run: `ctest --test-dir build --output-on-failure`.

## Memory safety

- **AddressSanitizer + UBSan** (`-DGPU_GRAPH_ASAN=ON`): clean across the full
  test suite and live server sessions (including malformed input and the AMD
  `/proc` scan).
- **Valgrind** (`--leak-check=full --errors-for-leak-kinds=all`): every unit
  test reports 0 errors; a live AMD server session ends with
  "0 bytes in use at exit, 0 errors". Zero leaks.

Both run in CI on every push (`.github/workflows/ci.yml`).

## Environment matrix (manual, v0.1.0)

| Environment | Result |
| --- | --- |
| Real AMD **Strix Halo gfx1151** (LXC, glibc) | Full device fields populated where `amd-smi` returns N/A; process→device→allocation edges with per-process VRAM from DRM `fdinfo` |
| Official **MCP Inspector** CLI (real SDK client) | Handshake + all 6 tools list and call correctly, incl. relational `query_graph` |
| **debian:12-slim** container, host GPU visible via `/sys` | Detects the GPU with zero setup |
| **No-GPU** container (empty `/sys/class/drm`, no NVML) | Returns `[]` cleanly — graceful degradation |
| **Alpine 3.20 (musl libc)** build from source | Builds with `-Werror`; all tests pass; links only musl libc |
| Dependency footprint (`ldd`) | `libc`, `libm`, `ld` only — no third-party runtime deps |

## NVIDIA note

No NVIDIA hardware was available on the validation host, so the NVIDIA backend
is covered by the mocked-NVML unit test (which exercises all field mapping, MIG
handling, and edge construction) and the `nvidia-smi` CSV fixtures. The `dlopen`
design means the same binary runs unchanged on NVIDIA, AMD, and GPU-less hosts.
