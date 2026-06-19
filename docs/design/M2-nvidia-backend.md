# M2 — NVIDIA Backend Design

**Status:** Proposal (pre-implementation). Review before coding.
**Scope:** Populate the knowledge graph with `Device`, `Process`, and
`Allocation` nodes (and their edges) from NVIDIA hardware, and expose
`get_devices`, `get_processes`, `get_allocations`. Topology and `query_graph`
are later milestones.

The guiding constraint from the project charter: **the binary must build and run
on machines with no NVIDIA driver at all.** We therefore never link NVML at
build time — we `dlopen` it at runtime and degrade gracefully.

---

## 1. Layering & new modules

M2 introduces a backend abstraction so AMD (M3) drops in identically, plus a
graph module the tools query.

```
src/graph.c        NEW  in-memory typed graph (nodes, edges, serialization)
src/backend.c      NEW  backend registry + refresh orchestration
src/nvml_loader.c  NEW  dlopen + versioned-symbol resolution -> struct nvml_api
src/nvml_backend.c NEW  graph population from an nvml_api (hardware-agnostic)
src/smi_backend.c  NEW  nvidia-smi CSV fallback population
src/tools.c        EDIT register get_devices / get_processes / get_allocations
include/graph.h, include/backend.h, include/nvml_api.h   NEW
```

### Backend interface (`backend.h`)

```c
typedef struct gpu_backend {
    const char *name;                 /* "nvidia-nvml", "nvidia-smi", "amd-sysfs" */
    int  (*probe)(void);              /* 1 if usable on this host, else 0 */
    int  (*populate)(struct graph *g);/* add nodes/edges; 0 ok, -1 hard error */
} gpu_backend;

/* Registry, in priority order. NVML preferred over the smi fallback. */
const gpu_backend *backend_list(size_t *count);

/* Build a fresh snapshot from all probing backends. Never fails on a
 * host with no GPUs — it just yields an empty graph. */
struct graph *backend_snapshot(void);
```

`probe()` for NVML returns 1 only if `dlopen` + `nvmlInit` both succeed. The smi
fallback's `probe()` returns 1 only if NVML is unavailable **and**
`nvidia-smi` is on `PATH` — so we never double-count NVIDIA GPUs.

---

## 2. NVML dynamic loading strategy (`nvml_loader.c`)

### 2.1 Why dlopen, not link

Linking `-lnvidia-ml` would make the binary fail to start (unresolved symbol /
missing `.so`) on any machine without the NVIDIA driver. That violates
requirement #1. `dlopen` keeps a single portable binary; the only build-time
dependency is `-ldl` (already part of libc on glibc/musl; a no-op on macOS).

### 2.2 Library search order

```
libnvidia-ml.so.1     # ABI-stable SONAME, what the driver actually ships — try first
libnvidia-ml.so       # dev symlink, may be absent on runtime-only hosts
```

`dlopen(name, RTLD_NOW | RTLD_LOCAL)`. If both fail → NVML unavailable.

### 2.3 Versioned symbols

NVML ships versioned entry points; the unversioned names are ABI-frozen aliases
to the *oldest* struct layout, so we must resolve the **newest available**
versioned symbol and fall back. Resolution table (resolve newest → oldest):

| Logical call | Try in order |
| --- | --- |
| init | `nvmlInit_v2`, `nvmlInit` |
| handle by index | `nvmlDeviceGetHandleByIndex_v2`, `..._v1`, base |
| pci info | `nvmlDeviceGetPciInfo_v3`, `_v2`, base |
| memory info | `nvmlDeviceGetMemoryInfo_v2`, base (`_v2` adds `reserved`) |
| compute procs | `nvmlDeviceGetComputeRunningProcesses_v3`, `_v2`, base |
| graphics procs | `nvmlDeviceGetGraphicsRunningProcesses_v3`, `_v2`, base |

The struct layouts differ across versions (notably `nvmlProcessInfo_t` grew
fields). We resolve **one** version per call and record which we got; the
populate code branches on that so we never read past the struct the driver
actually wrote. Conservative default: prefer `_v2`/`_v3`, fall back to base.

### 2.4 The `nvml_api` vtable

`nvml_loader.c` fills a plain struct of function pointers + a `version` tag per
call. This is the **seam for testing** (§7): `nvml_backend.c` takes a
`const nvml_api *` and never calls `dlsym` itself.

```c
typedef struct nvml_api {
    void *handle;                 /* dlopen handle, for dlclose */
    nvmlReturn_t (*init)(void);
    nvmlReturn_t (*shutdown)(void);
    nvmlReturn_t (*device_get_count)(unsigned *);
    nvmlReturn_t (*device_get_handle_by_index)(unsigned, nvmlDevice_t *);
    nvmlReturn_t (*device_get_name)(nvmlDevice_t, char *, unsigned);
    nvmlReturn_t (*device_get_uuid)(nvmlDevice_t, char *, unsigned);
    nvmlReturn_t (*device_get_pci_info)(nvmlDevice_t, nvmlPciInfo_t *);
    nvmlReturn_t (*device_get_memory_info)(nvmlDevice_t, nvmlMemory_v2_t *);
    nvmlReturn_t (*device_get_utilization)(nvmlDevice_t, nvmlUtilization_t *);
    nvmlReturn_t (*device_get_temperature)(nvmlDevice_t, int, unsigned *);
    nvmlReturn_t (*device_get_power_usage)(nvmlDevice_t, unsigned *);
    nvmlReturn_t (*device_get_power_limit)(nvmlDevice_t, unsigned *);
    nvmlReturn_t (*device_get_clock_info)(nvmlDevice_t, int, unsigned *);
    nvmlReturn_t (*system_get_driver_version)(char *, unsigned);
    nvmlReturn_t (*system_get_cuda_driver_version)(int *);
    nvmlReturn_t (*device_get_compute_procs)(nvmlDevice_t, unsigned *, nvmlProcessInfo_t *);
    nvmlReturn_t (*device_get_graphics_procs)(nvmlDevice_t, unsigned *, nvmlProcessInfo_t *);
    int procs_struct_version;     /* which nvmlProcessInfo_t layout was resolved */
    /* ... optional calls (NVLink, topology) resolved best-effort, may be NULL */
} nvml_api;
```

We **vendor a minimal subset** of `nvml.h` typedefs/enums we use (handles are
opaque pointers; structs we read are small and ABI-stable for the versions we
target) under `third_party/nvml/nvml_min.h` — MIT-compatible, avoids requiring
the CUDA toolkit to build. Only the types we actually touch.

### 2.5 Error handling & no-driver path

- `nvmlInit` returns `NVML_ERROR_DRIVER_NOT_LOADED` (no driver) or
  `NVML_ERROR_LIBRARY_NOT_FOUND` → `probe()` returns 0, **no error surfaced** to
  the MCP client; NVIDIA simply contributes nothing to the graph.
- Per-call failures during populate (`NVML_ERROR_NOT_SUPPORTED`,
  `NVML_ERROR_NO_PERMISSION`) are non-fatal: the field is recorded as absent
  (key omitted, not `null`/`0`, so agents can't confuse "0 watts" with
  "unreadable"). Logged at `debug`.
- A required-symbol resolution miss → NVML marked unavailable, fall through to
  the smi backend.

---

## 3. nvidia-smi fallback (`smi_backend.c`)

Used only when NVML can't load but the CLI exists (containers that ship
`nvidia-smi` without the dev `.so`, locked-down hosts).

Two `popen` calls with stable, parseable CSV:

```
nvidia-smi --query-gpu=index,uuid,name,pci.bus_id,driver_version,\
memory.total,memory.used,memory.free,utilization.gpu,temperature.gpu,\
power.draw,power.limit,clocks.sm,clocks.mem \
--format=csv,noheader,nounits

nvidia-smi --query-compute-apps=pid,process_name,used_memory,gpu_uuid \
--format=csv,noheader,nounits
```

- Join processes to devices by `gpu_uuid`.
- `[N/A]` / `[Not Supported]` cells → field omitted (same convention as NVML).
- `popen` with a hard timeout (alarm/`SIGALRM` or a `waitpid` deadline) so a
  hung driver can't wedge the server. CSV parsed with the existing primitives;
  no new dependency.
- The graph this produces is **field-identical** to the NVML path so tools don't
  care which backend ran.

---

## 4. Graph model (`graph.c`)

```c
typedef enum { NODE_DEVICE, NODE_PROCESS, NODE_ALLOCATION,
               NODE_WORKLOAD, NODE_DRIVER, NODE_KERNEL } node_type;

typedef enum { EDGE_RUNS_ON, EDGE_ALLOCATES, EDGE_LOCATED_ON,
               EDGE_MANAGED_BY, EDGE_LINKED_VIA } edge_type;

typedef struct {
    uint32_t    id;        /* stable within a snapshot */
    node_type   type;
    char       *key;       /* natural key: "gpu:GPU-<uuid>", "proc:<pid>" */
    json_value *props;     /* typed attribute bag, owned by the node */
} graph_node;

typedef struct { uint32_t id; edge_type type; uint32_t from, to; } graph_edge;

struct graph { /* growable arrays of nodes + edges, + key->id index */ };
```

- **Natural keys** dedupe across backends and across devices: a process touching
  two GPUs is one `Process` node with two `RUNS_ON` edges. `graph_upsert_node`
  returns the existing id if the key is present.
- `props` reuses `json_value` (objects) — no new serialization path, and tool
  responses are just a projection of the graph.
- Node-field conventions (units explicit in key names, absent ⇒ omitted):
  - `Device`: `vendor`, `model`, `uuid`, `pci_bus_id`, `driver_version`,
    `cuda_version`, `mem_total_bytes`, `mem_used_bytes`, `mem_free_bytes`,
    `util_gpu_pct`, `util_mem_pct`, `temp_c`, `power_w`, `power_limit_w`,
    `clock_sm_mhz`, `clock_mem_mhz`, `index`.
  - `Process`: `pid`, `name`, `cmdline` (truncated), `user` (from `/proc`).
  - `Allocation`: `bytes`, `kind` (`compute`/`graphics`).

### Process metadata
NVML gives pid + `usedGpuMemory`. Name/cmdline/user come from `/proc/<pid>/comm`,
`/proc/<pid>/cmdline`, `stat(/proc/<pid>)` → uid → `getpwuid`. All best-effort;
a dead/raced pid just omits those fields. (This same `/proc` reader is reused by
the AMD backend in M3, so it lives in a shared `procinfo.c`.)

### Edges emitted per running process
`Process —RUNS_ON→ Device`, `Process —ALLOCATES→ Allocation`,
`Allocation —LOCATED_ON→ Device`.

---

## 5. Refresh / lifecycle

- **On-demand with a short TTL cache.** A tool call triggers
  `backend_snapshot()` unless a cached snapshot is younger than the refresh
  interval (default 1000 ms, env `GPU_GRAPH_REFRESH_MS`). Avoids hammering NVML
  when an agent fires several queries back-to-back, and sidesteps a background
  thread (keeps the single-threaded, signal-simple model for now).
- `nvmlInit`/`nvmlShutdown` are **not** called per snapshot — `nvmlInit` once on
  first successful probe, `nvmlShutdown` via `atexit`. (Init is expensive;
  device handles are stable for process lifetime.)
- The previous snapshot is freed when replaced; ownership is unambiguous (the
  cache owns the current graph). ASAN/valgrind gates already in CI cover this.

---

## 6. New MCP tools

All return a graph projection as compact JSON text (the M4 token-efficiency work
will add summary encodings; M2 ships the explicit form).

| Tool | Args | Returns |
| --- | --- | --- |
| `get_devices` | — | array of `Device` nodes with summary state |
| `get_device` | `id` or `uuid` | one `Device` + its edges (procs, allocations) |
| `get_processes` | `device_id?` | `Process` nodes, optional device filter |
| `get_allocations` | `device_id?`, `process_id?` | `Allocation` nodes filtered |

Argument schemas are declared exactly as the `hello` tool already does. Unknown
device/process ids → empty array (not an error). The handlers are thin: snapshot
→ filter nodes by type/edge → serialize.

Example `get_devices` response (one NVIDIA + the host's AMD APU, post-M3):

```json
[{"id":0,"type":"Device","vendor":"nvidia","model":"NVIDIA RTX 2070",
  "uuid":"GPU-abc","mem_total_bytes":8589934592,"mem_used_bytes":1234567168,
  "util_gpu_pct":37,"temp_c":54,"power_w":92,"driver_version":"550.90.07"}]
```

---

## 7. Testing strategy

The dlopen seam makes this fully testable **without NVIDIA hardware** (CI runs on
GPU-less runners):

1. **Mocked NVML (unit).** `tests/test_nvml_backend.c` constructs a hand-built
   `nvml_api` whose function pointers are local stubs returning canned device +
   process data, calls `nvml_populate(api, graph)`, and asserts the graph has the
   right nodes/edges/fields. No real library, no `dlsym`. This is the core M2
   test and exercises all field mapping + edge construction.
2. **smi fallback (unit).** `tests/test_smi_parse.c` feeds captured CSV fixtures
   (`tests/fixtures/nvidia-smi-*.csv`, including `[N/A]` and multi-GPU +
   multi-process cases) to the parser and asserts identical graph output.
3. **No-driver path (unit).** `nvml_loader` against a `dlopen` of a nonexistent
   lib → `probe()==0`; assert `backend_snapshot()` yields an empty graph and the
   server still answers `get_devices` with `[]`.
4. **Protocol (black-box).** Extend `protocol_test.sh` to call `get_devices` and
   assert a well-formed (possibly empty) array on the test host.
5. **Optional hardware smoke.** A `ctest` label `hardware` (skipped unless
   `GPU_GRAPH_HW_TESTS=1`) runs against real NVML when present — for local dev on
   NVIDIA boxes, never gating CI.

Leak discipline: every new path runs under the existing ASAN + valgrind CI
gates. Captured fixtures keep the graph-mapping logic regression-tested forever.

---

## 8. Build changes

- `target_link_libraries(gpugraph_core PUBLIC ${CMAKE_DL_LIBS})` (dl on Linux,
  empty on macOS).
- Add `third_party/nvml/nvml_min.h` (vendored type subset) to the include path.
- No new external/find_package deps — still zero runtime deps.
- New test targets wired into `ctest` exactly like `test_json`.

---

## 9. Risks & open questions

| Risk | Mitigation |
| --- | --- |
| `nvmlProcessInfo_t` layout drift across driver versions | Resolve a known `_v2`/`_v3` symbol and use the matching vendored struct; never read past it. Default conservative. |
| MIG / vGPU devices (a physical GPU split into instances) | Phase 1 reports parent devices only; MIG instances noted as a Phase 2 follow-up, flagged in `get_device`. |
| `usedGpuMemory == NVML_VALUE_NOT_AVAILABLE` for some procs | Treat as field-absent, not 0. |
| `nvidia-smi` output format drift between driver branches | Query explicit columns + `nounits`; parse defensively, fixture-test. |
| Permission: process list needs privileges for *other users'* procs | Report what NVML returns; `/proc`-derived fields degrade per-field. Document that running unprivileged limits cross-user process detail. |

### Open questions for the user
1. **MIG**: do you run any MIG-partitioned datacenter GPUs, or is consumer/APU
   the target? (Decides how much MIG handling M2 needs vs. deferring.)
2. **Process cmdline exposure**: full cmdline can leak secrets passed as args.
   Default to truncated/argv[0] only, with an opt-in env for full cmdline?
3. **Vendored nvml_min.h vs. optional system nvml.h**: prefer the vendored
   minimal header (zero setup), or detect a system `nvml.h` when present? I
   propose vendored-by-default.
```
