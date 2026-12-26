# nbase SDKs

The `sdk/` directory contains HTTP clients for the `nbased` REST API. All four clients cover the same endpoint surface; the language-specific READMEs document every method and option.

- [Node.js SDK](nodejs/README.md): `@n2flowjs/nbase`, Node.js 18+, no runtime dependencies.
- [Python SDK](python/README.md): `nbase`, Python 3.8+, standard library only.
- [Rust SDK](rust/README.md): `nbase`, Rust 1.88+, blocking client backed by `ureq` and `serde_json`.
- [.NET SDK](dotnet/README.md): `NBase`, .NET 8+, async client using `HttpClient` and `System.Text.Json`.

## Shared Capabilities

- Vector CRUD and batch helpers, including partial updates with `patch` / `patch_many`.
- Metadata and searchable-text get, set, delete, and batch variants.
- Vector, metadata, similar-by-ID, radius, BM25 text, and hybrid search, including single and batch variants, relationships, and communities.
- Distance and reranking helpers.
- Administration: `save`, `checkpoint`, `compact`, `rebuild`, and query-cache configuration.
- NDJSON export and import.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch`, `maxDistance`, `skipCache`, and `includeMetadata`/`includeVectors`/`includeText`. All clients validate inputs before sending a request and reject HTTP redirects so API keys are not forwarded to another host.

Vector IDs span the full unsigned 64-bit range: the Node.js client accepts decimal strings or `bigint`, the Python client accepts integers or decimal strings, Rust uses `u64`, and .NET uses `ulong`. See [Node.js, Python, Rust & .NET SDKs](../docs/sdks.md) for shared behavior, validation rules, and partial-write handling, and the [server API documentation](../docs/server.md) for endpoint behavior and filter formats.

## Multi-Collection Support (v1.26+)

All four official SDKs support managing isolated collections (each with its own vector dimension and metric) and scoping requests automatically:

| SDK | Management | Scoped Client |
| --- | --- | --- |
| Node.js (`sdk/nodejs`) | `listCollections()`, `createCollection({ name, dim, metric, cacheSize })`, `getCollection(name)`, `deleteCollection(name)` | `client.collection(name)` |
| Python (`sdk/python`) | `list_collections()`, `create_collection(name, dim, metric, cache_size)`, `get_collection(name)`, `delete_collection(name)` | `client.collection(name)` |
| Rust (`sdk/rust`) | `list_collections()`, `create_collection(name, dim, metric, cache_size)`, `get_collection(name)`, `delete_collection(name)` | `client.with_collection(name)` / `client.collection(name)` |
| .NET (`sdk/dotnet`) | `ListCollectionsAsync()`, `CreateCollectionAsync(name, dim, metric, cacheSize)`, `GetCollectionAsync(name)`, `DeleteCollectionAsync(name)` | `client.WithCollection(name)` |

Scoped clients rewrite `/api/*` and `/stats` to `/api/collections/<name>/*` while leaving `/health`, `/metrics`, `/api/collections*`, and `/api/admin/update*` unscoped.

## Agent Memory & MCP Helpers

All four official SDKs expose first-class helpers matching the `nbase-mcp` stdio server semantics (`kind = "agent_memory"` metadata convention, Hybrid RRF or BM25 recall, paginated listing, deletion, and ready-to-paste `mcpServers` config generation):

| SDK | Store / Update | Recall (Hybrid / BM25) | List | Delete | MCP Config |
| --- | --- | --- | --- | --- | --- |
| Node.js (`sdk/nodejs`) | `remember(id, text, { vector, category, agentId, metadata })` | `recall(query, { vector, k, category, agentId })` | `listMemories({ limit, offset, category, agentId })` | `forget(id)` | `mcpConfig({ command, serverName })` |
| Python (`sdk/python`) | `remember(id, text, vector=None, category="", agent_id="", metadata=None)` | `recall(query, vector=None, k=5, category="", agent_id="")` | `list_memories(limit=20, offset=0, category="", agent_id="")` | `forget(id)` | `mcp_config(command="nbase-mcp", server_name="nbase")` |
| Rust (`sdk/rust`) | `remember(id, text, vector, category, agent_id)` | `recall(query, vector, k, category, agent_id)` | `list_memories(limit, offset, category, agent_id)` | `forget(id)` | `mcp_config(command, server_name)` |
| .NET (`sdk/dotnet`) | `RememberAsync(id, text, vector, category, agentId)` | `RecallAsync(query, vector, k, category, agentId)` | `ListMemoriesAsync(limit, offset, category, agentId)` | `ForgetAsync(id)` | `GetMcpConfig(command, serverName)` |
