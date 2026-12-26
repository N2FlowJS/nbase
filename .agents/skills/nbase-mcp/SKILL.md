---
name: nbase-mcp
description: Operate and inspect an nbase Vector/BM25/Hybrid database instance using the pure C11 nbase-mcp stdio server (health, stats, BM25 search, get/delete vector, save snapshot) or REST API fallback. Use when an agent needs to query, inspect, or administer nbase.
---

# nbase MCP Control Guide

Use this skill whenever operating an `nbase` instance (`nbased` or `nbase-studio`) via **`nbase-mcp`** (pure C11 stdio JSON-RPC `2024-11-05`).

## 1. Binary & Configuration

Build (if missing):

```bash
cmake -S . -B /tmp/nbase-release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/nbase-release --target nbase_mcp -j
```

MCP client configuration:

```json
{
  "mcpServers": {
    "nbase": {
      "command": "/tmp/nbase-release/nbase-mcp",
      "args": ["--url", "http://127.0.0.1:1307"]
    }
  }
}
```

Environment variables: `NBASE_URL` (default `http://127.0.0.1:1307`), `NBASE_API_KEY` (optional Bearer/`X-API-Key`).

## 2. Available MCP Tools

| Tool | Required Args | Optional Args | Purpose |
| --- | --- | --- | --- |
| `nbase_health` | — | — | Check `nbased` liveness (`GET /health`). Call first to verify connectivity. |
| `nbase_stats` | — | — | Return vector count, dimensions, memory footprint, and cache hit/miss stats (`GET /stats`). |
| `nbase_count` | — | — | Fast total active vector count (`GET /api/vectors/count`). |
| `nbase_list_vectors` | — | `limit`, `offset` | List stored vector IDs with pagination (`GET /api/vectors`). |
| `nbase_remember` | `id`, `text` | `vector`, `category`, `agent_id` | Store or update an agent memory (auto-tags `kind="agent_memory"`; pass `vector` to create a new ID). |
| `nbase_recall` | `query` | `vector`, `k`, `category`, `agent_id` | Smart Agent Memory recall (Hybrid RRF when `vector` provided, else BM25 text search, auto-filtered by `kind="agent_memory"`). |
| `nbase_list_memories` | — | `limit`, `offset`, `category`, `agent_id` | Browse stored agent memories (`POST /api/search/metadata`, auto-filtered by `kind="agent_memory"`). |
| `nbase_search_text` | `query` (string) | `k` (int, default `10`) | Run Okapi BM25 full-text search with metadata & text included. |
| `nbase_search_vector` | `vector` (float[]) | `k` (int, default `10`) | Dense HNSW vector similarity search. |
| `nbase_search_hybrid` | `vector`, `query` | `k` (int, default `10`) | Hybrid dense vector + BM25 RRF search (`alpha=0.5`, `rrf_k=60`) for best recall. |
| `nbase_get_related` | `id` (integer) | `k` (int, default `5`) | Find semantically related neighbor memories for a given ID (`/api/vectors/:id/similar`). |
| `nbase_get_vector` | `id` (integer) | — | Fetch full vector record, text, and metadata by `uint64` ID. |
| `nbase_delete_vector` | `id` (integer) | — | Delete a record by ID. **Destructive** — confirm ID first. |
| `nbase_save` | — | — | Persist an atomic CRC32-verified snapshot to disk (`POST /api/admin/save`). |
| `nbase_compact` | — | — | Compact tombstones and reclaim memory/storage (`POST /api/admin/compact`). |
| `nbase_checkpoint` | — | — | Checkpoint WAL log into durable snapshot (`POST /api/admin/checkpoint`). |
| `nbase_rebuild_hnsw` | — | — | Rebuild the HNSW vector index (`POST /api/admin/rebuild`). |

## 3. Recommended Agent Workflow

1. **Preflight**: Call `nbase_health`, then `nbase_stats` to confirm dimension and record count.
2. **Search first**: Use `nbase_search_text` before inspecting individual IDs with `nbase_get_vector`.
3. **Mutate carefully**: Only call `nbase_delete_vector` for explicitly requested IDs. Call `nbase_save` after bulk mutations or before shutdown.
4. **Trace lookup (`nflow` pairing)**: When paired with `nflowd`, persisted gateway traces live in `nbase` with metadata `kind: "nflow_trace"` and ID namespace `0xF1...`. Query them with `nbase_search_text` (e.g., `query: "nflow trace qwen3"`).

## 4. Safety Rules

- Never expose or log `NBASE_API_KEY`.
- If `nbase_health` fails with `Failed to reach nbased HTTP API`, confirm `nbased` or `nbase-studio` is listening on the configured `--url`.
- For dense vector search, batch upserts, or collection admin beyond these 6 tools, use the REST API documented in `docs/api-reference.md` or `nbase-cli`.
