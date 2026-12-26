# Agent Memory on `nbase`

`nbase` provides built-in persistent **Agent Memory** combining vector embeddings (HNSW), full-text keyword search (Okapi BM25), graph relationships (`find_similar`), and structured metadata (`kind`, `category`, `agent_id`) — all accessible through both **HTTP/1.1 REST** (`nbased`) and **MCP stdio** (`nbase-mcp`).

## Data Model

Every memory stored via `nbase_remember` follows a simple convention:

| Field | Type | Description |
| --- | --- | --- |
| `id` | `uint64` | Stable unique memory ID (e.g. monotonic counter or hash). |
| `text` | `string` | UTF-8 memory content indexed by Okapi BM25. |
| `vector` | `float[]` *(optional)* | Dense embedding vector (e.g. 1024d `qwen3-embedding:0.6b`). |
| `metadata.kind` | `string` | Always set to `"agent_memory"` by `nbase_remember`. |
| `metadata.category` | `string` | Optional topic tag (`"preference"`, `"fact"`, `"decision"`, `"task"`). |
| `metadata.agent_id` | `string` | Optional owner agent identifier (`"coder"`, `"planner"`, etc.). |

## 4-Step Agent Memory Workflow (via `nbase-mcp`)

1. **Remember** (`nbase_remember`) — persist a fact, user preference, or decision:
   - With embedding vector (`POST /api/vectors/upsert`):
     ```json
     {
       "id": 1001,
       "text": "User prefers pure C11 with zero runtime dependencies.",
       "vector": [0.012, -0.045, "..."],
       "category": "preference",
       "agent_id": "assistant"
     }
     ```
   - Text-only without embedding (`POST /api/vectors/text`):
     ```json
     {
       "id": 1002,
       "text": "nflowd runs on port 8787 and pairs with nbased on port 1307."
     }
     ```
2. **Recall** (`nbase_recall`) — **recommended single tool** for retrieving memories:
   - `nbase_recall(query, vector, k, category, agent_id)` — runs **Hybrid RRF** (`alpha=0.5`, `rrf_k=60`) automatically filtered to `metadata.kind="agent_memory"` (plus optional `category` / `agent_id`).
   - `nbase_recall(query, k, category, agent_id)` (no `vector`) — runs **BM25 text search** with the same metadata filters.
   - Or use low-level `nbase_search_hybrid` / `nbase_search_text` / `nbase_search_vector` directly across all records.
3. **Associate** (`nbase_get_related(id, k)`) — traverse semantically related memories/neighbors via `POST /api/vectors/:id/similar`.
4. **Persist & Maintain**:
   - `nbase_count` / `nbase_list_vectors(limit, offset)` / `nbase_list_memories(limit, offset, category, agent_id)` — inspect stored memory inventory.
   - `nbase_checkpoint` — flush WAL into a durable snapshot.
   - `nbase_compact` — reclaim deleted tombstones.
   - `nbase_rebuild_hnsw` — rebuild HNSW graph after heavy churn.

## REST API Quick Test (`curl`)

```bash
# 1. Start nbased
nbased --host 127.0.0.1 --port 1307 --data-dir ./agent-mem --dim 3 --metric cosine

# 2. Store a memory (upsert vector + text + metadata)
curl -s -X POST http://127.0.0.1:1307/api/vectors/upsert \
  -H 'Content-Type: application/json' \
  -d '{"id":1001,"vector":[1.0,0.0,0.0],"text":"User prefers pure C11 zero-dep tools","metadata":{"kind":"agent_memory","category":"preference","agent_id":"coder"}}'

# 3. Hybrid search (BM25 + HNSW RRF)
curl -s -X POST http://127.0.0.1:1307/api/search/hybrid \
  -H 'Content-Type: application/json' \
  -d '{"query":[0.9,0.1,0.0],"text":"pure C11","k":5,"alpha":0.5,"rrf_k":60,"include_meta":true,"include_text":true}'

# 4. Find related memories by ID
curl -s -X POST http://127.0.0.1:1307/api/vectors/1001/similar \
  -H 'Content-Type: application/json' \
  -d '{"k":5,"include_meta":true,"include_text":true}'
```

## Coding Agent Integration

Connect **`nbase-mcp`** (Agent Memory, 15 tools) and **`nflow-mcp`** (AI Gateway & Traces, 14 tools) to any MCP-compatible coding agent:

### Codex (`~/.codex/config.toml`)

```toml
[mcp_servers.nbase]
command = "nbase-mcp"
args = ["--url", "http://127.0.0.1:1307"]

[mcp_servers.nflow]
command = "nflow-mcp"
args = ["--url", "http://127.0.0.1:8787"]
```

### OpenCode (`~/.config/opencode/opencode.jsonc`)

```jsonc
{
  "$schema": "https://opencode.ai/config.json",
  "mcp": {
    "nbase": {
      "type": "local",
      "command": ["nbase-mcp", "--url", "http://127.0.0.1:1307"],
      "enabled": true
    },
    "nflow": {
      "type": "local",
      "command": ["nflow-mcp", "--url", "http://127.0.0.1:8787"],
      "enabled": true
    }
  }
}
```

### Antigravity / Cursor / Claude Code

- **Antigravity:** `~/.gemini/antigravity/mcp_config.json`
- **Cursor:** `~/.cursor/mcp.json`
- **Claude Code:** `~/.claude.json`

```json
{
  "mcpServers": {
    "nbase": {
      "command": "nbase-mcp",
      "args": ["--url", "http://127.0.0.1:1307"]
    },
    "nflow": {
      "command": "nflow-mcp",
      "args": ["--url", "http://127.0.0.1:8787"]
    }
  }
}
```

*(On Windows, use `nbase-mcp.exe` / `nflow-mcp.exe` or the full path from the auto-generated `%LOCALAPPDATA%\nbase\mcp.json` and `%LOCALAPPDATA%\nflow\mcp.json`.)*

## Pairing with `nflow`

When **`nflowd`** is started with `--nbase-url http://127.0.0.1:1307`:
- **`nbase`** stores both long-term **Agent Memory** (`nbase-mcp`) and **`nflow`** semantic cache + redacted LLM traces (searchable via `nflow_search_traces`).
- Agents can use both MCP servers side by side (`nbase-mcp` + `nflow-mcp`) with zero extra databases.

See also: [MCP Server (`nbase-mcp`)](mcp.md).
