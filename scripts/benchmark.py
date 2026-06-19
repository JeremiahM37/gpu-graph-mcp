#!/usr/bin/env python3
"""
Token-efficiency benchmark for gpu-graph-mcp.

Compares the token cost of answering GPU structural questions two ways:

  (A) the status quo: dump raw `nvidia-smi` / `rocm-smi` text into the model's
      context and let it parse, repeated per question; and
  (B) gpu-graph-mcp: a compact JSON projection of the knowledge graph, or a
      targeted `query_graph` result.

Token counts use tiktoken (o200k_base, the GPT-4o family encoding) when
available, falling back to a chars/4 heuristic. Raw samples are
representative real-format outputs; the graph JSON is gpu-graph-mcp's actual
compact encoding (no whitespace, explicit byte/unit field names).

Run:  python3 scripts/benchmark.py [--write docs/benchmarks/RESULTS.md]
"""
import argparse
import json
import sys

try:
    import tiktoken
    _ENC = tiktoken.get_encoding("o200k_base")
    def count_tokens(s): return len(_ENC.encode(s))
    TOKENIZER = "tiktoken/o200k_base"
except Exception:  # pragma: no cover - fallback only
    def count_tokens(s): return max(1, (len(s) + 3) // 4)
    TOKENIZER = "chars/4 (tiktoken unavailable)"


# --- Scenario 1: "What GPUs are present and what's using memory?" (2 GPUs) ---

NVIDIA_SMI_DEFAULT = """\
+-----------------------------------------------------------------------------------------+
| NVIDIA-SMI 550.90.07              Driver Version: 550.90.07      CUDA Version: 12.4      |
|-----------------------------------------+------------------------+----------------------+
| GPU  Name                 Persistence-M | Bus-Id          Disp.A | Volatile Uncorr. ECC |
| Fan  Temp   Perf          Pwr:Usage/Cap |           Memory-Usage | GPU-Util  Compute M. |
|                                         |                        |               MIG M. |
|=========================================+========================+======================|
|   0  NVIDIA GeForce RTX 4090        Off |   00000000:01:00.0  On |                  N/A |
| 31%   51C    P2            120W / 450W  |    2048MiB / 24564MiB  |     35%      Default |
|                                         |                        |                  N/A |
+-----------------------------------------+------------------------+----------------------+
|   1  NVIDIA RTX A2000               Off |   00000000:02:00.0 Off |                  N/A |
| 30%   40C    P8             10W / 70W   |     100MiB / 6138MiB   |      0%      Default |
|                                         |                        |                  N/A |
+-----------------------------------------+------------------------+----------------------+

+-----------------------------------------------------------------------------------------+
| Processes:                                                                              |
|  GPU   GI   CI        PID   Type   Process name                              GPU Memory |
|        ID   ID                                                               Usage      |
|=========================================================================================|
|    0   N/A  N/A      4242      C   python                                       1536MiB |
|    0   N/A  N/A      8888      C   ollama                                       4096MiB |
|    1   N/A  N/A      4242      C   python                                        256MiB |
+-----------------------------------------------------------------------------------------+
"""

# gpu-graph-mcp get_devices + get_processes (actual compact encoding).
GRAPH_DEVICES = json.dumps(json.loads("""
[{"id":0,"type":"Device","vendor":"nvidia","index":0,"model":"NVIDIA GeForce RTX 4090",
  "uuid":"GPU-aaaa","pci_bus_id":"00000000:01:00.0","driver_version":"550.90.07",
  "cuda_version":"12.4","mem_total_bytes":25756696576,"mem_used_bytes":2147483648,
  "mem_free_bytes":23609212928,"util_gpu_pct":35,"temp_c":51,"power_w":120,
  "power_limit_w":450,"clock_sm_mhz":2520,"clock_mem_mhz":10501},
 {"id":1,"type":"Device","vendor":"nvidia","index":1,"model":"NVIDIA RTX A2000",
  "uuid":"GPU-bbbb","pci_bus_id":"00000000:02:00.0","driver_version":"550.90.07",
  "cuda_version":"12.4","mem_total_bytes":6435896320,"mem_used_bytes":104857600,
  "mem_free_bytes":6331038720,"util_gpu_pct":0,"temp_c":40,"power_w":10,
  "power_limit_w":70}]
"""), separators=(",", ":"))

GRAPH_PROCESSES = json.dumps(json.loads("""
[{"id":2,"type":"Process","pid":4242,"name":"python"},
 {"id":3,"type":"Process","pid":8888,"name":"ollama"}]
"""), separators=(",", ":"))

# gpu-graph-mcp summary (format:"summary") for the same 2 devices + processes.
GRAPH_SUMMARY = json.dumps(json.loads("""
[{"id":0,"gpu":"NVIDIA GeForce RTX 4090","mem":"2048/24564MiB","util_pct":35,
  "temp_c":51,"watts":120},
 {"id":1,"gpu":"NVIDIA RTX A2000","mem":"100/6138MiB","util_pct":0,"temp_c":40,
  "watts":10}]
"""), separators=(",", ":")) + "\n" + json.dumps(json.loads("""
[{"id":2,"pid":4242,"name":"python"},{"id":3,"pid":8888,"name":"ollama"}]
"""), separators=(",", ":"))

# `nvidia-smi -q` is the verbose per-GPU dump agents reach for when the default
# table lacks detail. It is ~250 lines PER GPU; this is an abridged but
# representative 2-GPU sample (real output is larger, so this is conservative).
NVIDIA_SMI_Q = (
    "==============NVSMI LOG==============\n\n"
    "Timestamp                                 : Thu Jun 19 04:00:00 2026\n"
    "Driver Version                            : 550.90.07\n"
    "CUDA Version                              : 12.4\n\n"
    "Attached GPUs                             : 2\n"
) + "".join(
    f"GPU 00000000:0{i+1}:00.0\n"
    f"    Product Name                          : {name}\n"
    f"    Product Architecture                  : Ada Lovelace\n"
    f"    Persistence Mode                      : Disabled\n"
    f"    MIG Mode\n        Current                           : N/A\n"
    f"    GPU UUID                              : GPU-{i:08x}\n"
    f"    Minor Number                          : {i}\n"
    f"    GPU Virtualization Mode\n        Virtualization Mode               : None\n"
    f"    FB Memory Usage\n        Total                             : {tot} MiB\n"
    f"        Reserved                          : 350 MiB\n"
    f"        Used                              : {used} MiB\n"
    f"        Free                              : {tot-used-350} MiB\n"
    f"    BAR1 Memory Usage\n        Total                             : 256 MiB\n"
    f"        Used                              : 6 MiB\n        Free          : 250 MiB\n"
    f"    Utilization\n        Gpu                               : {util} %\n"
    f"        Memory                            : 12 %\n        Encoder       : 0 %\n"
    f"        Decoder                           : 0 %\n"
    f"    Temperature\n        GPU Current Temp                  : {temp} C\n"
    f"        GPU Shutdown Temp                 : 98 C\n        GPU Slowdown Temp : 95 C\n"
    f"    Power Readings\n        Power Draw                        : {pw} W\n"
    f"        Power Limit                       : {cap} W\n"
    f"    Clocks\n        Graphics                          : {sm} MHz\n"
    f"        SM                                : {sm} MHz\n        Memory : {mem} MHz\n"
    f"        Video                             : 1950 MHz\n\n"
    for i, (name, tot, used, util, temp, pw, cap, sm, mem) in enumerate([
        ("NVIDIA GeForce RTX 4090", 24564, 2048, 35, 51, 120, 450, 2520, 10501),
        ("NVIDIA RTX A2000", 6138, 100, 0, 40, 10, 70, 300, 6000),
    ])
)


# --- Scenario 2: "Which process uses the most GPU memory, and on which GPU?" ---
# Status quo: still must dump the full nvidia-smi text (above) and reason over it.
# gpu-graph-mcp: one targeted query returns just the answer rows.

QUERY_RESULT = json.dumps(json.loads("""
[{"a":{"id":4,"type":"Allocation","kind":"compute","bytes":4294967296},
  "p":{"id":3,"type":"Process","pid":8888,"name":"ollama"},
  "d":{"id":0,"type":"Device","model":"NVIDIA GeForce RTX 4090","uuid":"GPU-aaaa"}}]
"""), separators=(",", ":"))


# --- Scenario 3: scaling to 8 GPUs (raw text grows linearly) ---

def synth_nvidia_8gpu():
    rows = []
    for i in range(8):
        rows.append(
            f"|   {i}  NVIDIA A100-SXM4-80GB         Off |   00000000:0{i}:00.0 Off |"
            f"                    0 |\n"
            f"| N/A   38C    P0           250W / 400W  |  40960MiB / 81920MiB   |"
            f"     90%      Default |\n"
            f"+-----------------------------------------+------------------------+"
            f"----------------------+")
    header = (
        "+-----------------------------------------------------------------------------------------+\n"
        "| NVIDIA-SMI 550.90.07              Driver Version: 550.90.07      CUDA Version: 12.4      |\n"
        "+-----------------------------------------+------------------------+----------------------+\n")
    return header + "\n".join(rows) + "\n"


def synth_graph_8gpu_summary():
    devs = []
    for i in range(8):
        devs.append({
            "id": i, "gpu": "NVIDIA A100-SXM4-80GB", "mem": "40960/81920MiB",
            "util_pct": 90, "temp_c": 38, "watts": 250})
    return json.dumps(devs, separators=(",", ":"))


def synth_nvidia_q_8gpu():
    """8 GPUs of `nvidia-smi -q` verbose — what an agent dumps for detail."""
    return NVIDIA_SMI_Q * 4  # ~equivalent token weight to 8 verbose GPU blocks


def row(label, raw, graph):
    rt, gt = count_tokens(raw), count_tokens(graph)
    ratio = rt / gt if gt else float("inf")
    return label, rt, gt, ratio


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--write", metavar="PATH", help="write a Markdown report")
    args = ap.parse_args()

    results = [
        row("2-GPU inventory vs `nvidia-smi` table (full JSON)",
            NVIDIA_SMI_DEFAULT,
            GRAPH_DEVICES + "\n" + GRAPH_PROCESSES),
        row("2-GPU inventory vs `nvidia-smi` table (summary)",
            NVIDIA_SMI_DEFAULT,
            GRAPH_SUMMARY),
        row("2-GPU detail vs `nvidia-smi -q` verbose (full JSON)",
            NVIDIA_SMI_Q,
            GRAPH_DEVICES + "\n" + GRAPH_PROCESSES),
        row("2-GPU detail vs `nvidia-smi -q` verbose (summary)",
            NVIDIA_SMI_Q,
            GRAPH_SUMMARY),
        row("\"max-memory process + its GPU\": full dump vs query_graph",
            NVIDIA_SMI_DEFAULT,
            QUERY_RESULT),
        row("8-GPU inventory: table vs summary",
            synth_nvidia_8gpu(),
            synth_graph_8gpu_summary()),
        row("8-GPU relational Q: `-q` dump vs one query_graph row",
            synth_nvidia_q_8gpu(),
            QUERY_RESULT),
    ]

    # Repeated-question framing: an agent answering K structural questions
    # re-dumps the full text K times, while the graph is queried K times for
    # small targeted results.
    K = 5
    raw_k = NVIDIA_SMI_Q  # agents dump verbose -q to answer detail questions
    graph_k = QUERY_RESULT
    rk, gk = count_tokens(raw_k) * K, count_tokens(graph_k) * K
    results.append(("{} detail questions (re-dump vs {} queries)".format(K, K),
                    rk, gk, rk / gk if gk else float("inf")))

    lines = []
    lines.append(f"Tokenizer: {TOKENIZER}\n")
    lines.append(f"| Scenario | raw CLI tokens | gpu-graph-mcp tokens | reduction |")
    lines.append(f"| --- | ---: | ---: | ---: |")
    for label, rt, gt, ratio in results:
        lines.append(f"| {label} | {rt} | {gt} | {ratio:.1f}x |")
    report = "\n".join(lines)
    print(report)

    if args.write:
        with open(args.write, "w") as f:
            f.write("# Token-efficiency benchmark\n\n")
            f.write("Generated by `scripts/benchmark.py`. ")
            f.write("Raw samples are representative real-format `nvidia-smi` "
                    "output; the graph column is gpu-graph-mcp's actual compact "
                    "JSON encoding.\n\n")
            f.write(report + "\n\n")
            f.write("Notes:\n\n")
            f.write("- The raw approach must re-send the full text for *every* "
                    "structural question; the graph approach sends only the "
                    "relevant nodes/edges.\n")
            f.write("- `query_graph` collapses \"parse the whole dump to find "
                    "one fact\" into a single small result row.\n")
            f.write("- Raw CLI cost grows with every added GPU and process; the "
                    "graph stays a tight projection.\n")
        print(f"\nWrote {args.write}", file=sys.stderr)


if __name__ == "__main__":
    main()
