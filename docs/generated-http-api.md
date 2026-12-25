# HTTP/1.1 REST API Reference (`v1.26.0`)

> **Auto-generated** from [`src/http_server.c`](../src/http_server.c) by `scripts/generate_docs.py`. Do not edit manually.

## Exact Routes

| Path | Methods |
|---|---|
| `/api/admin/cache` | `GET, POST` |
| `/api/admin/checkpoint` | `POST` |
| `/api/admin/compact` | `POST` |
| `/api/admin/rebuild` | `POST` |
| `/api/admin/save` | `POST` |
| `/api/admin/update` | `GET` |
| `/api/collections` | `GET, POST` |
| `/api/distance` | `POST` |
| `/api/rerank` | `POST` |
| `/api/search` | `POST` |
| `/api/search/batch` | `POST` |
| `/api/search/communities` | `POST` |
| `/api/search/hybrid` | `POST` |
| `/api/search/hybrid/batch` | `POST` |
| `/api/search/metadata` | `POST` |
| `/api/search/radius` | `POST` |
| `/api/search/radius/batch` | `POST` |
| `/api/search/relationships` | `POST` |
| `/api/search/similar` | `POST` |
| `/api/search/text` | `POST` |
| `/api/search/text/batch` | `POST` |
| `/api/vectors` | `DELETE, GET, PATCH, POST` |
| `/api/vectors/count` | `GET, POST` |
| `/api/vectors/delete` | `DELETE, PATCH, POST` |
| `/api/vectors/exists` | `DELETE, POST` |
| `/api/vectors/export` | `GET, POST` |
| `/api/vectors/get` | `DELETE, POST` |
| `/api/vectors/import` | `POST` |
| `/api/vectors/metadata` | `DELETE, PATCH, POST` |
| `/api/vectors/metadata/delete` | `DELETE, POST` |
| `/api/vectors/metadata/get` | `POST` |
| `/api/vectors/patch` | `PATCH, POST` |
| `/api/vectors/text` | `DELETE, POST` |
| `/api/vectors/text/delete` | `GET, POST` |
| `/api/vectors/text/get` | `POST` |
| `/api/vectors/upsert` | `PATCH, POST` |
| `/health` | `GET, HEAD` |
| `/metrics` | `GET, POST` |
| `/stats` | `GET, POST` |

## Parameterized & Collection Routes

| Pattern | Methods | Description |
|---|---|---|
| `/api/collections/:name/*` | `ANY` | Scoped multi-collection proxy (all `/api/*` and `/stats` routes apply to `:name`; supports LRU unload & lazy reload) |
| `/api/collections/:name` | `GET, DELETE` | Get collection info (without waking unloaded collections) or delete a non-default collection |
| `/api/vectors/:id` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector record CRUD |
| `/api/vectors/:id/exists` | `GET` | Check whether vector ID exists |
| `/api/vectors/:id/similar` | `GET, POST` | Find vectors similar to `:id` |
| `/api/vectors/:id/metadata` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector metadata CRUD |
| `/api/vectors/:id/text` | `GET, HEAD, PUT, DELETE` | Single vector searchable text CRUD |

## Authentication

- Public routes (no Bearer token required): `/health`, `/metrics`, and Studio static assets when `--studio-dir` is enabled.
- All other `/api/*` and `/stats` routes require `Authorization: Bearer <NBASE_API_KEY>` when `--api-key` is configured.
