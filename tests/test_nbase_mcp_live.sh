#!/usr/bin/env bash
set -euo pipefail

NBASED_BIN="${1:?nbased binary path required}"
MCP_BIN="${2:?nbase-mcp binary path required}"

PORT=13089
DATA_DIR="$(mktemp -d /tmp/nbase-mcp-live.XXXXXX)"
cleanup() {
  if [[ -n "${PID:-}" ]]; then
    kill "$PID" 2>/dev/null || true
    wait "$PID" 2>/dev/null || true
  fi
  rm -rf "$DATA_DIR"
}
trap cleanup EXIT

"$NBASED_BIN" --host 127.0.0.1 --port "$PORT" --data-dir "$DATA_DIR" --dim 3 --metric cosine >/dev/null 2>&1 &
PID=$!

# Wait for /health (up to 5s)
READY=0
for _ in $(seq 1 50); do
  if printf '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"nbase_health","arguments":{}}}\n' \
    | "$MCP_BIN" --url "http://127.0.0.1:$PORT" | grep -q '"isError":false'; then
    READY=1
    break
  fi
  sleep 0.1
done
if [[ "$READY" -ne 1 ]]; then
  echo "nbased did not become ready on port $PORT" >&2
  exit 1
fi

OUT="$(printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"nbase_remember","arguments":{"id":1001,"text":"User prefers pure C11 zero runtime dependencies","vector":[1.0,0.0,0.0],"category":"preference","agent_id":"ci"}}}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"nbase_remember","arguments":{"id":1002,"text":"nflowd runs on port 8787 and pairs with nbased","vector":[0.9,0.1,0.0],"category":"arch","agent_id":"ci"}}}' \
  '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"nbase_search_text","arguments":{"query":"pure C11","k":2}}}' \
  '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"nbase_search_vector","arguments":{"vector":[0.95,0.05,0.0],"k":2}}}' \
  '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"nbase_search_hybrid","arguments":{"vector":[0.95,0.05,0.0],"query":"pure C11","k":2}}}' \
  '{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"nbase_get_related","arguments":{"id":1001,"k":2}}}' \
  '{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"nbase_list_vectors","arguments":{"limit":10,"offset":0}}}' \
  '{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"nbase_count","arguments":{}}}' \
  '{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"nbase_get_vector","arguments":{"id":1001}}}' \
  '{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"nbase_checkpoint","arguments":{}}}' \
  '{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"nbase_compact","arguments":{}}}' \
  '{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"nbase_rebuild_hnsw","arguments":{}}}' \
  '{"jsonrpc":"2.0","id":13,"method":"tools/call","params":{"name":"nbase_delete_vector","arguments":{"id":1002}}}' \
  '{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"nbase_recall","arguments":{"query":"pure C11","k":3,"category":"preference"}}}' \
  '{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"nbase_recall","arguments":{"query":"pure C11","vector":[0.95,0.05,0.0],"k":3,"agent_id":"ci"}}}' \
  '{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"nbase_list_memories","arguments":{"limit":10,"offset":0,"agent_id":"ci"}}}' \
  '{"jsonrpc":"2.0","id":17,"method":"tools/call","params":{"name":"nbase_list_collections","arguments":{}}}' \
  '{"jsonrpc":"2.0","id":18,"method":"tools/call","params":{"name":"nbase_patch_memory","arguments":{"id":1001,"text":"User prefers pure C11 zero-dep engine (updated)"}}}' \
  '{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"nbase_remember","arguments":{"id":1003,"text":"Quote \"C11\" \\\\ escaped_engine","vector":[0.0,0.0,1.0],"category":"esc\"cat","agent_id":"ci"}}}' \
  '{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"nbase_search_text","arguments":{"query":"escaped_engine","k":1}}}' \
  '{"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"nbase_forget","arguments":{"id":1003}}}' \
  '{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"nbase_forget","arguments":{"id":1001}}}' \
  '{"jsonrpc":"2.0","id":23,"method":"tools/call","params":{"name":"nbase_create_table","arguments":{"name":"mcp_kv"}}}' \
  '{"jsonrpc":"2.0","id":24,"method":"tools/call","params":{"name":"nbase_upsert_row","arguments":{"fields":{"role":"admin","score":10,"table":"nested","pk":"nested_pk"},"table":"mcp_kv","pk":"user:alice/role","ttl_sec":120}}}' \
  '{"jsonrpc":"2.0","id":25,"method":"tools/call","params":{"name":"nbase_upsert_row","arguments":{"table":"mcp_kv","pk":"user:alice/role","atomic_inc":{"score":5},"if_match":{"key":"role","value":"admin"}}}}' \
  '{"jsonrpc":"2.0","id":26,"method":"tools/call","params":{"name":"nbase_get_row","arguments":{"table":"mcp_kv","pk":"user:alice/role"}}}' \
  '{"jsonrpc":"2.0","id":27,"method":"tools/call","params":{"name":"nbase_query_rows","arguments":{"table":"mcp_kv","filter":{"role":"admin"},"sort_by":"score","sort_desc":true,"limit":10}}}' \
  '{"jsonrpc":"2.0","id":28,"method":"tools/call","params":{"name":"nbase_table_stats","arguments":{"table":"mcp_kv"}}}' \
  '{"jsonrpc":"2.0","id":29,"method":"tools/call","params":{"name":"nbase_sweep_rows","arguments":{"table":"mcp_kv"}}}' \
  '{"jsonrpc":"2.0","id":30,"method":"tools/call","params":{"name":"nbase_delete_row","arguments":{"table":"mcp_kv","pk":"user:alice/role"}}}' \
  '{"jsonrpc":"2.0","id":31,"method":"tools/call","params":{"name":"nbase_table_checkpoint","arguments":{"table":"mcp_kv"}}}' \
  '{"jsonrpc":"2.0","id":32,"method":"tools/call","params":{"name":"nbase_table_compact","arguments":{"table":"mcp_kv"}}}' \
  '{"jsonrpc":"2.0","id":33,"method":"tools/call","params":{"name":"nbase_create_collection","arguments":{"name":"mcp_vec","dim":4,"metric":"euclidean","ef_construction":64}}}' \
  '{"jsonrpc":"2.0","id":34,"method":"tools/call","params":{"name":"nbase_collection_stats","arguments":{"name":"mcp_vec"}}}' \
  '{"jsonrpc":"2.0","id":35,"method":"tools/call","params":{"name":"nbase_delete_collection","arguments":{"name":"mcp_vec"}}}' \
  '{"jsonrpc":"2.0","id":36,"method":"tools/call","params":{"name":"nbase_delete_collection","arguments":{"name":"mcp_kv"}}}' \
  | "$MCP_BIN" --url "http://127.0.0.1:$PORT/")"

ERR_COUNT="$(printf '%s\n' "$OUT" | grep -c '"isError":true' || true)"
OK_COUNT="$(printf '%s\n' "$OUT" | grep -c '"isError":false' || true)"
if [[ "$ERR_COUNT" -ne 0 || "$OK_COUNT" -ne 36 ]]; then
  echo "Expected 36 successful MCP calls, got ok=$OK_COUNT err=$ERR_COUNT" >&2
  echo "$OUT" >&2
  exit 1
fi
if ! printf '%s\n' "$OUT" | grep -q '"id":26,.*15'; then
  echo "Expected atomic_inc row score=15 in nbase_get_row output: $OUT" >&2
  exit 1
fi

kill "$PID" 2>/dev/null || true
wait "$PID" 2>/dev/null || true
PID=""

# Verify --api-key enforcement on protected nbased
PORT_AUTH=13090
"$NBASED_BIN" --host 127.0.0.1 --port "$PORT_AUTH" --data-dir "$DATA_DIR" --dim 3 --metric cosine --api-key "nbase-mcp-secret" >/dev/null 2>&1 &
PID=$!
AUTH_READY=0
for _ in $(seq 1 50); do
  if printf '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"nbase_stats","arguments":{}}}\n' \
    | "$MCP_BIN" --url "http://127.0.0.1:$PORT_AUTH/" --api-key "nbase-mcp-secret" | grep -q '"isError":false'; then
    AUTH_READY=1
    break
  fi
  sleep 0.1
done
if [[ "$AUTH_READY" -ne 1 ]]; then
  echo "Authenticated nbased did not become ready on port $PORT_AUTH" >&2
  exit 1
fi

UNAUTH_OUT="$(printf '{"jsonrpc":"2.0","id":99,"method":"tools/call","params":{"name":"nbase_stats","arguments":{}}}\n' \
  | "$MCP_BIN" --url "http://127.0.0.1:$PORT_AUTH/")"
if [[ "$UNAUTH_OUT" != *'"isError":true'* ]]; then
  echo "Expected missing --api-key call to fail on protected nbased: $UNAUTH_OUT" >&2
  exit 1
fi
echo "nbase-mcp live integration test passed (38/38 calls)"
