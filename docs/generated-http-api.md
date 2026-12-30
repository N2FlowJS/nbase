# HTTP/1.1 REST API Reference (`v1.35.54`)

> **Auto-generated** from [`src/http_server.c`](../src/http_server.c) by `tools/generate_docs.c` (pure C11). Do not edit manually.

## Exact Routes (40)

| Path |
|---|
| `/api/admin/cache` |
| `/api/admin/checkpoint` |
| `/api/admin/compact` |
| `/api/admin/mcp/install` |
| `/api/admin/rebuild` |
| `/api/admin/save` |
| `/api/admin/update` |
| `/api/collections` |
| `/api/distance` |
| `/api/rerank` |
| `/api/search` |
| `/api/search/batch` |
| `/api/search/communities` |
| `/api/search/hybrid` |
| `/api/search/hybrid/batch` |
| `/api/search/metadata` |
| `/api/search/radius` |
| `/api/search/radius/batch` |
| `/api/search/relationships` |
| `/api/search/similar` |
| `/api/search/text` |
| `/api/search/text/batch` |
| `/api/vectors` |
| `/api/vectors/count` |
| `/api/vectors/delete` |
| `/api/vectors/exists` |
| `/api/vectors/export` |
| `/api/vectors/get` |
| `/api/vectors/import` |
| `/api/vectors/metadata` |
| `/api/vectors/metadata/delete` |
| `/api/vectors/metadata/get` |
| `/api/vectors/patch` |
| `/api/vectors/text` |
| `/api/vectors/text/delete` |
| `/api/vectors/text/get` |
| `/api/vectors/upsert` |
| `/health` |
| `/metrics` |
| `/stats` |

## Parameterized & Collection Routes

| Pattern | Methods | Description |
|---|---|---|
| `/api/collections/:name/*` | `ANY` | Scoped multi-collection proxy (all `/api/*` and `/stats` routes apply to `:name`; supports LRU unload & lazy reload) |
| `/api/collections/:name` | `GET, DELETE` | Get collection info (without waking unloaded collections) or delete a non-default collection |
| `/api/collections/:name/rows/upsert` | `POST` | Upsert a `dim: 0` table row (`pk`, columns, `ttl_sec`, `if_absent` / `if_match`, `atomic_inc`) |
| `/api/collections/:name/rows/query` | `POST` | Query `dim: 0` table rows with structured metadata filter, sorting, and pagination |
| `/api/collections/:name/rows/delete` | `POST` | Delete a `dim: 0` table row by JSON primary key (`{"pk": "..."}`) |
| `/api/collections/:name/rows` | `GET, POST` | List/sort paginated `dim: 0` table rows or upsert a row |
| `/api/collections/:name/rows/:pk` | `GET, DELETE` | Get or delete a `dim: 0` table row by primary key |
| `/api/collections/:name/stats` | `GET` | Get `dim: 0` table row, slot, tombstone, and memory statistics |
| `/api/collections/:name/health` | `GET` | Check `dim: 0` table collection readiness |
| `/api/collections/:name/admin/save` | `POST` | Checkpoint `table.nbwt` WAL into `table.nbt` snapshot |
| `/api/collections/:name/admin/checkpoint` | `POST` | Snapshot `table.nbt` and truncate `table.nbwt` WAL |
| `/api/collections/:name/admin/compact` | `POST` | Rewrite `table.nbt` reclaiming deleted/expired tombstones |
| `/api/collections/:name/admin/sweep` | `POST` | Sweep expired TTL rows and persist WAL tombstones |
| `/api/vectors/:id` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector record CRUD |
| `/api/vectors/:id/exists` | `GET` | Check whether vector ID exists |
| `/api/vectors/:id/similar` | `GET, POST` | Find vectors similar to `:id` |
| `/api/vectors/:id/metadata` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector metadata CRUD |
| `/api/vectors/:id/text` | `GET, HEAD, PUT, DELETE` | Single vector searchable text CRUD |

## Authentication

- Public routes (no Bearer token required): `/health`, `/metrics`, and Studio static assets when `--studio-dir` is enabled.
- All other `/api/*` and `/stats` routes require `Authorization: Bearer <NBASE_API_KEY>` when `--api-key` is configured.
