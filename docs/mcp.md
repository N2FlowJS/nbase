# MCP Server (`nbase-mcp`)

`nbase-mcp` is a standalone, zero-dependency pure-C11 stdio JSON-RPC `2024-11-05` MCP server that lets AI agents (Cursor, Claude Code, Antigravity, etc.) store, search, fuse, and administer persistent memory on **`nbased`**.

## Build & Install

`nbase-mcp` is included in Linux (`TGZ`/`DEB`/`RPM`) and Windows (`ZIP`/NSIS) release installers, or you can build it directly:

```bash
cmake -S . -B /tmp/nbase-release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/nbase-release --target nbase_mcp -j
install -m 0755 /tmp/nbase-release/nbase-mcp "$HOME/.local/bin/nbase-mcp"
```

Verify the binary:

```bash
nbase-mcp --version
```

## Installer Integration (Windows & Linux)

### Windows (`setup.exe` / ZIP + `install.ps1`)

Both the NSIS installer (`nbase-<ver>-Windows-x86_64-setup.exe`) and the portable ZIP (`packaging/windows/install.ps1`):

1. Install `nbase-mcp.exe` to `%LOCALAPPDATA%\nbase\bin\nbase-mcp.exe` and add that folder to your User `PATH`.
2. Generate a ready-to-use **`%LOCALAPPDATA%\nbase\mcp.json`** config snippet (if one does not already exist).
3. Register `nbased.exe` auto-start (`HKCU\...\Run`) on `http://127.0.0.1:1307`.

Verify in a **new PowerShell window**:

```powershell
nbase-mcp --version
Get-Content "$env:LOCALAPPDATA\nbase\mcp.json"
```

### Linux (`TGZ` / `DEB` / `RPM`)

All Linux packages install `nbase-mcp` into `/usr/local/bin/nbase-mcp` (or `<prefix>/bin/nbase-mcp` for tarballs). Verify with:

```bash
which nbase-mcp && nbase-mcp --version
```

## Client Configuration

Add `nbase` to your MCP client config (Cursor, Claude Code, or Antigravity):

```json
{
  "mcpServers": {
    "nbase": {
      "command": "nbase-mcp",
      "args": ["--url", "http://127.0.0.1:1307"]
    }
  }
}
```

Windows absolute path example (if your client does not inherit User `PATH`):

```json
{
  "mcpServers": {
    "nbase": {
      "command": "C:\\Users\\<USER>\\AppData\\Local\\nbase\\bin\\nbase-mcp.exe",
      "args": ["--url", "http://127.0.0.1:1307"]
    }
  }
}
```

### Environment Variables & Flags

| Setting | Default | Description |
| --- | --- | --- |
| `NBASE_URL` / `--url` | `http://127.0.0.1:1307` | Target `nbased` HTTP/1.1 endpoint |
| `NBASE_API_KEY` / `--api-key` | *(empty)* | Optional Bearer API key for authenticated servers |
| `-v` / `--version` | — | Print `nbase-mcp <version>` derived from `NBASE_VERSION_*` |

## Available Tools (32)

### Health & Telemetry

| Tool | Required Args | Purpose |
| --- | --- | --- |
| `nbase_health` | — | Probe `GET /health` to verify `nbased` liveness. |
| `nbase_stats` | — | Retrieve vector count, HNSW stats, memory usage, and LRU cache telemetry. |
| `nbase_count` | — | Return total stored vector count (`GET /api/vectors/count`). |
| `nbase_list_collections` | — | List all vector and `dim: 0` table collections (`GET /api/collections`). |
| `nbase_create_collection` | `name`, `dim` *(optional: `metric`, `ef_construction`)* | Create a vector (`dim 1..65536`) or `dim: 0` table collection (`POST /api/collections`). |
| `nbase_collection_stats` | `name` | Get stats for any vector collection or `dim: 0` table (`GET /api/collections/<name>/stats`). |
| `nbase_delete_collection` | `name` | Delete a non-default named collection (`DELETE /api/collections/<name>`). |
| `nbase_list_vectors` | — | List stored vector IDs with pagination (`limit`, `offset`). |

### Memory Read / Write

| Tool | Required Args | Optional Args | Purpose |
| --- | --- | --- | --- |
| `nbase_remember` | `id`, `text` | `vector`, `category`, `agent_id`, `importance`, `ttl_sec` | Upsert a memory (`kind="agent_memory"`). Pass `vector` to create a new ID. |
| `nbase_patch_memory` | `id`, `text` | — | Update text on an existing agent memory record by ID (`POST /api/vectors/text`). |
| `nbase_recall` | `query` | `vector`, `k`, `alpha`, `rrf_k`, `category`, `agent_id` | Smart Agent Memory recall (Hybrid RRF with `vector`, or BM25 text-only, auto-filtered to `kind="agent_memory"`). |
| `nbase_list_memories` | — | `limit`, `offset`, `category`, `agent_id` | Browse stored agent memories (`POST /api/search/metadata`, auto-filtered to `kind="agent_memory"`). |
| `nbase_get_vector` | `id` | — | Fetch a single stored vector, text, and metadata by ID. |
| `nbase_delete_vector` | `id` | — | Delete a vector by ID (`POST /api/vectors/delete`). |
| `nbase_forget` | `id` | — | Alias for `nbase_delete_vector` to remove an agent memory by ID. |

### `dim: 0` Relational & Key-Value Table Collections

| Tool | Required Args | Optional Args | Purpose |
| --- | --- | --- | --- |
| `nbase_create_table` | `name` | — | Create a `dim: 0` (`kind="table"`) collection (`POST /api/collections`). |
| `nbase_upsert_row` | `table`, `pk` | `fields`, `ttl_sec`, `if_absent`, `if_match`, `atomic_inc`, `replace_all` | Upsert a primary-key row with atomic increments and CAS/TTL options (`POST /api/collections/<table>/rows/upsert`). |
| `nbase_get_row` | `table`, `pk` | — | Fetch a row by primary key (`GET /api/collections/<table>/rows/<pk>`). |
| `nbase_delete_row` | `table`, `pk` | — | Delete a row by primary key (`DELETE /api/collections/<table>/rows/<pk>`). |
| `nbase_query_rows` | `table` | `filter`, `sort_by`, `sort_desc`, `limit`, `offset` | Query/sort paginated table rows (`POST /api/collections/<table>/rows/query`). |
| `nbase_table_stats` | `table` | — | Get row, slot, tombstone, and memory statistics (`GET /api/collections/<table>/stats`). |
| `nbase_sweep_rows` | `table` | — | Sweep expired TTL rows and persist tombstones (`POST /api/collections/<table>/admin/sweep`). |
| `nbase_table_checkpoint` | `table` | — | Checkpoint `table.nbwt` WAL into `table.nbt` snapshot (`POST /api/collections/<table>/admin/checkpoint`). |
| `nbase_table_compact` | `table` | — | Compact tombstones and reclaim slots (`POST /api/collections/<table>/admin/compact`). |

### Retrieval & Graph

| Tool | Required Args | Optional Args | Purpose |
| --- | --- | --- | --- |
| `nbase_search_text` | `query` | `k` | BM25 full-text search across stored UTF-8 texts. |
| `nbase_search_vector` | `vector` | `k`, `filter` | Dense HNSW k-NN vector search with optional metadata filter. |
| `nbase_search_hybrid` | `query`, `vector` | `k`, `alpha` | Reciprocal Rank Fusion (RRF) combining BM25 and dense HNSW search. |
| `nbase_get_related` | `id` | `k` | Find semantically similar / related memories by vector ID. |

### Durability & Index Administration

| Tool | Required Args | Purpose |
| --- | --- | --- |
| `nbase_save` | — | Persist snapshot to disk (`POST /api/admin/save`). |
| `nbase_checkpoint` | — | Checkpoint WAL into durable snapshot (`POST /api/admin/checkpoint`). |
| `nbase_compact` | — | Compact tombstones and reclaim storage (`POST /api/admin/compact`). |
| `nbase_rebuild_hnsw` | — | Rebuild the HNSW index graph (`POST /api/admin/rebuild`). |

## Pairing with `nflow-mcp`

Run `nbase-mcp` alongside **`nflow-mcp`** (the pure-C11 AI Gateway MCP server) for end-to-end agent memory + LLM trace observability:

- `nbase-mcp` manages long-term knowledge, hybrid search, and WAL/HNSW health.
- `nflow-mcp` manages LLM providers, circuit breakers, eval gates, and BM25 trace search backed by `nbase`.

## Smoke Test

Run the cross-platform JSON-RPC `2024-11-05` protocol test via CTest:

```bash
ctest --test-dir /tmp/nbase-release -R nbase_mcp_smoke --output-on-failure
```
