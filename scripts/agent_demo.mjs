/*
 * A minimal "user agent" that talks to gpu-graph-mcp the way Claude/Cursor do:
 * official MCP SDK client over stdio. It investigates "what's on my GPU and
 * what's using it?" using only the server's tools, then prints findings.
 *
 *   node agent_demo.mjs /path/to/gpu-graph-mcp
 */
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { StdioClientTransport } from "@modelcontextprotocol/sdk/client/stdio.js";

const bin = process.argv[2] || "gpu-graph-mcp";

const transport = new StdioClientTransport({ command: bin, args: [] });
const client = new Client({ name: "gpu-ops-agent", version: "1.0.0" }, { capabilities: {} });

const callJson = async (name, args = {}) => {
  const res = await client.callTool({ name, arguments: args });
  if (res.isError) throw new Error(`tool ${name} errored: ${res.content?.[0]?.text}`);
  return JSON.parse(res.content[0].text);
};

await client.connect(transport);
const info = client.getServerVersion();
console.log(`connected to ${info?.name} ${info?.version}`);

const { tools } = await client.listTools();
console.log(`tools available: ${tools.map((t) => t.name).join(", ")}\n`);

// 1. Inventory at a glance.
const devices = await callJson("get_devices", { format: "summary" });
console.log(`Found ${devices.length} GPU(s):`);
for (const d of devices) {
  console.log(`  [#${d.id}] ${d.gpu}  mem ${d.mem ?? "?"}  util ${d.util_pct ?? "?"}%  ${d.temp_c ?? "?"}C  ${d.watts ?? "?"}W`);
}
if (devices.length === 0) { console.log("(no GPUs)"); await client.close(); process.exit(0); }

// 2. Who is using GPUs right now?
const procs = await callJson("get_processes");
console.log(`\n${procs.length} process(es) using GPUs:`);
for (const p of procs) console.log(`  pid ${p.pid} (${p.name}) user=${p.user ?? "?"}`);

// 3. Relational question: which processes run on which device + their memory.
const rows = await callJson("query_graph", {
  pattern: "MATCH (p:Process)-[:RUNS_ON]->(d:Device) RETURN p, d",
});
console.log(`\nProcess -> device mapping (${rows.length} edge(s)):`);
for (const r of rows) console.log(`  ${r.p.name}#${r.p.pid} -> ${r.d.model}`);

// 4. Drill into the first device for the full picture incl. allocations.
const detail = await callJson("get_device", { id: devices[0].id });
console.log(`\nDevice #${devices[0].id} detail:`);
console.log(`  model=${detail.device.model} gfx=${detail.device.gfx_target ?? "n/a"} apu=${detail.device.is_apu ?? false}`);
console.log(`  vram ${(detail.device.vram_used_bytes/1048576|0)}/${(detail.device.vram_total_bytes/1048576|0)}MiB` +
  (detail.device.gtt_total_bytes ? `  gtt ${(detail.device.gtt_used_bytes/1048576|0)}/${(detail.device.gtt_total_bytes/1073741824|0)}GiB` : ""));
console.log(`  allocations: ${detail.allocations.map((a) => `${a.kind} ${a.bytes ?? "?"}B`).join(", ") || "none"}`);

// 5. A targeted question an operator would actually ask.
const apus = await callJson("query_graph", { pattern: 'MATCH (d:Device) WHERE d.is_apu = true RETURN d' });
console.log(`\nAPUs on this host: ${apus.map((d) => d.model).join(", ") || "none"}`);

console.log("\n✓ agent investigation complete");
await client.close();
