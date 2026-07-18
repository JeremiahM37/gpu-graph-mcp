#!/usr/bin/env bash
#
# Black-box MCP protocol test. Drives the real binary over stdio with a
# scripted JSON-RPC conversation and asserts on the responses.
#
# Usage: protocol_test.sh /path/to/gpu-graph-mcp
set -euo pipefail

BIN="${1:?path to gpu-graph-mcp binary required}"

# A full handshake: initialize, the initialized notification (no reply),
# tools/list, and a tools/call that exercises argument passing — followed by
# negative-path messages that must each produce the right JSON-RPC error.
read -r -d '' INPUT <<'EOF' || true
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"protocol-test","version":"0"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","method":"tools/list"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hello","arguments":{"name":"Strix"}}}
{"jsonrpc":"2.0","id":4,"method":"ping"}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"get_devices","arguments":{}}}
{"jsonrpc":"2.0","id":6,"method":"no/such/method"}
{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"no_such_tool"}}
{this is not json
[1,2,3]
{"jsonrpc":"2.0","id":null,"method":"ping"}
EOF

OUT="$(printf '%s\n' "$INPUT" | "$BIN" 2>/dev/null)"

fail() {
    echo "PROTOCOL TEST FAIL: $1" >&2
    echo "--- server output ---" >&2
    echo "$OUT" >&2
    exit 1
}

# Count of response lines (the notification must NOT produce one; every
# negative-path message must: 5 happy replies + 5 errors).
LINES="$(printf '%s\n' "$OUT" | grep -c '"jsonrpc"' || true)"
[ "$LINES" -eq 10 ] || fail "expected 10 responses, got $LINES"

echo "$OUT" | grep -q '"serverInfo"' || fail "initialize missing serverInfo"
echo "$OUT" | grep -q '"name":"gpu-graph-mcp"' || fail "wrong server name"
echo "$OUT" | grep -q '"protocolVersion":"2025-06-18"' || fail "protocol version not echoed"
echo "$OUT" | grep -q '"hello"' || fail "tools/list missing hello tool"
echo "$OUT" | grep -q '"get_devices"' || fail "tools/list missing get_devices tool"
echo "$OUT" | grep -q 'hello.*world' || fail "tools/call did not return hello world"
echo "$OUT" | grep -q 'greeting_for.*Strix' || fail "tools/call did not echo argument"
echo "$OUT" | grep -q '"isError":false' || fail "tool result missing isError:false"
# get_devices must return a JSON array (text content starting with '[').
echo "$OUT" | grep -qF '"text":"[' || fail "get_devices did not return a JSON array"

# --- Negative paths: exact JSON-RPC error codes, correct response ids. ---
# Unknown method -> -32601 method not found, echoing the request id.
echo "$OUT" | grep -q '"id":6,"error":{"code":-32601' \
    || fail "unknown method did not yield -32601 with id 6"
# Unknown tool -> -32602 invalid params, echoing the request id.
echo "$OUT" | grep -q '"id":7,"error":{"code":-32602' \
    || fail "unknown tool did not yield -32602 with id 7"
# Malformed JSON -> -32700 parse error with a null id.
echo "$OUT" | grep -q '"id":null,"error":{"code":-32700' \
    || fail "malformed JSON did not yield -32700 with null id"
# A non-object message and an explicit "id":null are both invalid requests
# answered with a null id (never echoing the bogus id).
N32600="$(printf '%s\n' "$OUT" | grep -c '"id":null,"error":{"code":-32600' || true)"
[ "$N32600" -eq 2 ] || fail "expected 2 invalid-request errors with null id, got $N32600"

echo "PROTOCOL TEST PASS ($LINES responses)"
