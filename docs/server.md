# HTTP/1.1 Server (`nbased`) & CLI (`nbase-cli`)

## Standalone HTTP/1.1 Server (`nbased`)

`nbased` wraps `nbase_db_t` + WAL persistence behind a POSIX multi-threaded HTTP/1.1 Keep-Alive server (`src/http_server.c`) using `poll` + bounded worker pool (`NBASE_HTTP_QUEUE_CAP = 256`, `NBASE_HTTP_MAX_KEEPALIVE_REQS = 100`).

### CLI Flags & Environment Variables

| CLI Flag | Env Variable | Legacy Fallback | Default |
|---|---|---|---|
| `--host <ip>` | `NBASE_HOST` | `HOST` | `127.0.0.1` (`0.0.0.0` in Docker) |
| `--port <port>` | `NBASE_PORT` | `PORT` | `3000` (`1307` in Docker) |
| `--data-dir <dir>` | `NBASE_DATA_DIR` | `NBASE_DB_PATH` | *(in-memory)* |
| `--dim <dim>` | `NBASE_DIM` | `NBASE_VECTOR_SIZE` | `128` |
| `--metric <name>` | `NBASE_METRIC` | — | `euclidean` |
| `--workers <n>` | `NBASE_WORKERS` | — | `4` (`1..32`) |
| `--cache-size <n>` | `NBASE_CACHE_SIZE` | — | `0` (LRU disabled) |
| `--max-body-bytes <n>` | `NBASE_MAX_BODY_BYTES` | — | `8 MiB` (`1..64 MiB` in Docker) |
| `--max-response-bytes <n>` | `NBASE_MAX_RESPONSE_BYTES` | — | `64 MiB` |
| `--api-key <key>` | `NBASE_API_KEY` | `NBASE_API_KEYS` | *(auth off)* |
| `--rate-limit <rps>` | `NBASE_RATE_LIMIT` | — | `0` (off) |
| `--cors-origin <orig>` | `NBASE_CORS_ORIGIN` | `NBASE_CORS_ORIGINS` | *(disabled)* |

Authentication uses constant-time `Authorization: Bearer <key>` comparison on all routes except `GET /health` and `GET /metrics`. `SIGTERM` / `SIGINT` drains active keep-alive connections cleanly and runs `nbase_wal_checkpoint(db)` when `--data-dir` is enabled.

During `nbase_wal_checkpoint(db)` (triggered at shutdown, via `POST /api/admin/checkpoint`, or `POST /api/admin/save`), snapshot files are atomically persisted per file (`vectors.nbv` -> `hnsw.nbi` -> `meta.nbm` -> `bm25.nbbm`), and `wal.nbw` is reset only once all snapshot files succeed. If a storage I/O error interrupts checkpointing mid-way, `wal.nbw` is preserved untouched, and idempotent WAL replay recovers consistent state on the next `nbased` startup or `nbase-cli` open.

Set `NBASE_CORS_ORIGIN` to the browser app's exact origin (`scheme://host[:port]`) when Studio connects to a different origin, or `*` for a public API that does not use browser credentials. The server handles preflight `OPTIONS` requests, allows `Content-Type` and `Authorization`, and caches preflight permission for 600 seconds. Only one origin value is supported; control characters, whitespace, commas, and values over 512 bytes are rejected.

If the persisted HNSW index is corrupt or its node counts do not match the vector store, opening the database rebuilds the index from active vectors, preserves the old index as `hnsw.nbi.corrupt.<pid>.<n>`, and atomically writes the rebuilt index. Corrupt vector, metadata, or WAL files still prevent startup so their contents are not silently replaced. An HNSW index with an unsupported file version is rejected rather than overwritten.

HTTP request bodies are limited to 8 MiB by default. Set `NBASE_MAX_BODY_BYTES` or `--max-body-bytes` for larger bulk requests; Docker's Nginx proxy accepts up to 64 MiB, and the backend limit must not exceed that proxy ceiling.

Vector IDs span the full unsigned 64-bit range. The API accepts exact JSON uint64 integer tokens and decimal strings; send IDs as strings from JavaScript or any client whose JSON number type cannot represent every uint64 exactly. ID fields in responses are emitted as JSON integer tokens. JavaScript clients should parse large IDs and metadata integers losslessly; the Node SDK returns response integers outside `Number.MAX_SAFE_INTEGER` as decimal strings.

Vectors are stored as float32. JSON vector responses and NDJSON exports use nine significant decimal digits so parsing and restoring a vector preserves its float32 value exactly.

Metadata filters accept an equality object such as `{"category":"books"}` or a condition array such as `[{"key":"price","op":"gte","value":10}]`. Supported condition operators are `eq`, `ne`, `gt`, `gte`, `lt`, `lte`, `exists`, `contains`, `prefix` (`startsWith`/`starts_with`), and `suffix` (`endsWith`/`ends_with`). The `exists` condition accepts an optional boolean `value`; when omitted it defaults to `true`. Empty keys and the reserved keys `__proto__`, `constructor`, and `prototype` are rejected.

### Endpoints

- **`GET /health` & `HEAD /health`**: public readiness check. `GET` verifies the database can return stats and that its dimension, metric, and vector/tombstone counters are consistent; it returns `200` with `{"status":"ok","version":"1.35.54","simd":"..."}` when ready, or `503` if the database is unavailable or inconsistent. `HEAD` returns status `200` with empty body.
- **`GET /stats`**: returns DB stats (`dim`, `metric`, `active_vectors`, `total_slots`, `tombstones`, `mmap_backed`, `hnsw_*`, `text_docs`, `memory_bytes`, `cache_capacity`, `cache_entries`, `cache_hits`, `cache_misses`, `search_p50_us`, `search_p95_us`, `search_p99_us`).
- **`GET /metrics`**: Prometheus exposition format (`nbase_requests_total`, `nbase_errors_total`, `nbase_search_queries_total`, `nbase_search_latency_microseconds_sum`, `nbase_search_latency_p50_microseconds`, `nbase_search_latency_p95_microseconds`, `nbase_search_latency_p99_microseconds`, `nbase_keepalive_requests_total`, `nbase_vectors_active`, `nbase_vectors_tombstones`, `nbase_hnsw_nodes_active`, `nbase_text_docs_active`, `nbase_memory_bytes`, `nbase_cache_entries`, `nbase_cache_hits_total`, `nbase_cache_misses_total`).
- **`GET /api/vectors`**: paginated sorted vector listing (`?offset=0&limit=50&includeVectors=false&includeMetadata=false&includeText=false`).
- **`GET /api/vectors/count` & `POST /api/vectors/count`**: count active vectors (`POST` accepts optional `"filters"`).
- **`GET /api/vectors/export` & `POST /api/vectors/export`**: export active (`GET` accepts `?includeVectors=true&includeMetadata=true&includeText=true`), ID-selected, or metadata-filtered (`POST` `{"ids":[...], "filters":..., "includeVectors":..., "includeMetadata":..., "includeText":...}`) records as `application/x-ndjson`. Responses are capped at `NBASE_MAX_RESPONSE_BYTES` (default 64 MiB); an oversized export returns HTTP 413, so request smaller ID pages.
- **`POST /api/vectors/import`**: ingest up to 10,000 NDJSON lines (`?upsert=true`, `?threads=4`) including `vector`, `metadata`, and `text`. For add mode, the server validates the full batch and checks IDs before writing; a conflict returns HTTP 409 without adding records, while the database's atomic batch check remains authoritative if another writer races the preflight. With upsert, an explicit empty metadata object clears existing metadata and `"text": null` clears existing searchable text; an omitted field is left unchanged. If a vector, WAL, or index error occurs after vector mutations begin, or a later metadata/text write fails, HTTP 500 returns `{"partial":true,"vectors_written":N}`; inspect those IDs and their metadata/text before retrying.
- **`POST /api/vectors`**: single insert `{"id": "1", "vector": [...], "metadata": {...}, "text": "..."}` or bulk insert `{"vectors": [...], "threads": 4}`. Bulk add validates metadata and preflights duplicate IDs before writing. If a vector, WAL, or index error occurs after vector mutations begin, or a later metadata/text write fails, HTTP 500 returns `{"partial":true,"vectors_written":N}`; inspect those IDs before retrying.
- **`POST /api/vectors/upsert`**: single upsert `{"id": "1", "vector": [...], "metadata": {...}, "text": "..."}` or bulk upsert `{"vectors": [...], "threads": 4}`. If a vector, WAL, or index error occurs after mutations begin, or a later metadata/text write fails, HTTP 500 returns `partial:true` and the number of records whose vectors were applied; inspect those IDs and their metadata/text before retrying.
- **`PATCH /api/vectors/patch` & `POST /api/vectors/patch`**: bulk patch `{"items": [{"id": 1, "vector": [...], "metadata": {...}|null, "replaceMetadata": true, "text": "...|null"}]}` (validates all items & IDs before applying updates). Metadata objects are merged by default; `replaceMetadata: true` replaces the full object, `metadata: null` removes all metadata fields, and `text: null` removes searchable text.
- **`POST /api/vectors/get`**: batch fetch `{"ids": ["1", "2"], "includeVectors": true, "includeMetadata": true, "includeText": false}`.
- **`POST /api/vectors/exists`**: batch ID existence check `{"ids": ["1", "2", "99"]}` returning per-ID booleans and `existingCount`.
- **`POST /api/vectors/metadata`**, **`PATCH /api/vectors/metadata`**, **`POST /api/vectors/metadata/get`**, & **`DELETE /api/vectors/metadata`** (`POST /api/vectors/metadata/delete`): atomic bulk metadata replace (`POST` / `"mode":"set"`), partial update (`PATCH` / `"mode":"update"`) via `{"items": [{"id": 1, "metadata": {...}}]}`, batch metadata lookup `{"ids": [1, 2]}`, or batch metadata deletion `{"ids": [1, 2]}`.
- **`POST /api/vectors/text`**, **`POST /api/vectors/text/get`**, & **`DELETE /api/vectors/text`** (`POST /api/vectors/text/delete`): atomic bulk text indexing `{"items": [{"id": 1, "text": "..."}]}`, batch text lookup `{"ids": [1, 2]}`, or batch text deletion `{"ids": [1, 2]}`.
- **`POST /api/vectors/delete` & `DELETE /api/vectors`**: batch/filter delete via `{"ids": [1, 2]}` or `{"filters": [...]}`. If a storage/WAL error interrupts a batch, the error response includes `deleted` with the number of records already removed in memory; inspect server health and database state before retrying.
- **`GET /api/vectors/:id`** (`?includeVector=true&includeMetadata=true&includeText=true`), **`HEAD /api/vectors/:id`** (`200`/`404`), **`PUT /api/vectors/:id`** (upsert), **`PATCH /api/vectors/:id`** (partial update of `vector`, partial-merge `metadata`, and/or `text` / `null` to clear), **`DELETE /api/vectors/:id`**.
- **`GET /api/vectors/:id/exists`**, **`GET /api/vectors/:id/similar`** (`k`, `maxDistance`, `include*`), **`POST /api/vectors/:id/similar`** (`k`, `maxDistance`, `filters`, `metric`, `mode`, `efSearch`, `skipCache`, `include*`), **`GET/HEAD/PUT/PATCH/DELETE /api/vectors/:id/metadata`**, **`GET/HEAD/PUT/DELETE /api/vectors/:id/text`**.
- **`POST /api/distance`**: computes 1-to-N distances (`{"metric":"euclidean|cosine|...", "query":[...], "vectors":[[...], ...]}`).
- **`POST /api/rerank`**: standalone reranking over `candidates: [{"id": 1, "distance": 0.1}, ...]` supporting `method` (`"diversity"`, `"weighted"`, `"standard"`), `k`, `lambda`, `weights` (up to 1,024 fields with finite numeric values), `includeMetadata`, `includeVectors`, and `includeText`.
- **`POST /api/search`**: vector k-NN / radius search supporting `query`, `k`, `maxDistance`, `efSearch`, `metric`, `mode` (`"auto"`, `"exact"`, `"hnsw"`), `filters`, `skipCache`, `includeMetadata`, `includeVectors`, `includeText`, `rerank`, `rerankingMethod` (`"standard"`, `"diversity"`, `"weighted"`), `rerankLambda`, and `rerankWeights` (`{"field": weight}`, up to 1,024 fields with finite numeric values).
- **`POST /api/search/batch`**: multi-query search `{"queries": [[...], [...]], "k": 10, "maxDistance": 0.5, "threads": 4, "skipCache": false, "includeMetadata": false, "includeVectors": false, "includeText": false, ...}` (`queries` 1..10,000; `k` 1..1,000, including when `maxDistance` is supplied).
- **`POST /api/search/similar`**: parallel batch find-similar search by IDs `{"ids": [1, 2], "k": 10, "maxDistance": 0.5, "threads": 4, "filters": [...], "metric": "...", "mode": "...", "efSearch": 64, "skipCache": false, "includeMetadata": false, "includeVectors": false, "includeText": false}`.
- **`POST /api/search/radius`**: dedicated distance-threshold search requiring `query` and `maxDistance` (`maxResults`/`limit`, optional `filters`, `skipCache`, `includeMetadata`, `includeVectors`, `includeText`).
- **`POST /api/search/radius/batch`**: multi-query parallel distance-threshold search requiring `queries` (1..10,000) and `maxDistance` (`maxResults`/`limit` 1..10,000, default 100, `threads` `0..64`, `filters`, `metric`, `mode`, `efSearch`, `skipCache`, `include*`).
- **`POST /api/search/metadata`**: paginated metadata predicate scan (`filters`, `offset`, `limit`, `includeMetadata`, `includeVectors`, `includeText`; returns `total`, `offset`, `limit`, `count`, and `results`).
- **`POST /api/search/text`**: BM25 full-text search (`query`, `k`, `filters`, `include*`).
- **`POST /api/search/text/batch`**: multi-query parallel BM25 full-text search (`queries` array of 1..1,000 strings, `k` 1..10,000, optional `threads` `0..64`, `filters`, `includeMetadata`, `includeVectors`, `includeText`).
- **`POST /api/search/hybrid`**: Vector + BM25 RRF fusion (`query`, `text`, `k`, `alpha`, `rrfK`, `skipCache`, `include*`).
- **`POST /api/search/hybrid/batch`**: multi-query parallel hybrid RRF search (`queries` array of 1..1,000 `{"query":[...], "text":"..."}` objects, `k` 1..10,000, `alpha`, `rrfK`, `metric`, `mode`, `efSearch`, optional `threads` `0..64`, `skipCache`, `filters`, `include*`).
- **`POST /api/search/relationships`** & **`POST /api/search/communities`**: k-NN edge extraction and Union-Find community labels (`kNeighbors`, `maxDistance`, optional `filters`).
- **`POST /api/admin/save`**, **`POST /api/admin/checkpoint`**, **`POST /api/admin/compact`**, **`POST /api/admin/rebuild`**, **`POST /api/admin/cache`** (`{"max_entries": 256, "clear": false}`). `save` checkpoints the WAL first and falls back to `nbase_save` when no save directory is configured.

## CLI Tool (`nbase-cli`)

- `nbase-cli version`
- `nbase-cli init <dir> --dim <D> [--metric <M>] [--no-hnsw]`
- `nbase-cli info <dir>` — Prints DB dimensions, active count, tombstones, HNSW levels, `text_docs`, `memory_bytes`, and `cache_*` JSON
- `nbase-cli add <dir> <id> <v0,v1,...>` / `upsert <dir> <id> <v0,v1,...>` / `patch <dir> <id> [--vector <v0,v1,...>] [--meta <json>] [--replace-meta] [--clear-meta] [--text <str>|--clear-text]` / `patch-batch <dir> <file.ndjson|->` / `get <dir> <id>` / `get-batch <dir> <id1,id2,...> [--include-vectors|--no-vectors] [--include-meta] [--include-text]` / `exists <dir> <id1,id2,...>` / `list <dir> [--offset <N>] [--limit <M>] [--include-vectors] [--include-meta] [--include-text]` / `count <dir> [--filter <json>]` / `delete <dir> <id>` / `delete-batch <dir> <id1,id2,...>` / `delete-by-filter <dir> --filter <json>`
- `nbase-cli set-meta <dir> <id> <json-object> [--update]` / `set-meta-batch <dir> <file.ndjson|-> [--update]` / `get-meta <dir> <id>` / `get-meta-batch <dir> <id1,id2,...>` / `delete-meta <dir> <id>` / `delete-meta-batch <dir> <id1,id2,...>` / `set-text <dir> <id> <text>` / `set-text-batch <dir> <file.ndjson|->` / `get-text <dir> <id>` / `get-text-batch <dir> <id1,id2,...>` / `delete-text <dir> <id>` / `delete-text-batch <dir> <id1,id2,...>`
- `nbase-cli search <dir> <q0,q1,...> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]` / `search-batch <dir> <file.ndjson|-> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]`
- `nbase-cli search-meta <dir> [--filter <json>] [--offset <N>] [--limit <N>] [--include-vectors] [--include-meta] [--include-text]`
- `nbase-cli rerank <dir> <diversity|weighted|standard> <id1:dist1,id2:dist2,...> [--k <K>] [--lambda <L>] [--weights <json>]`
- `nbase-cli find-similar <dir> <id> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]` / `find-similar-batch <dir> <id1,id2,...> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]`
- `nbase-cli relationships <dir> [--k <K>] [--max-distance <D>] [--filter <json>]`
- `nbase-cli communities <dir> [--k <K>] [--max-distance <D>] [--filter <json>]`
- `nbase-cli distance <metric> <q0,q1,...> <v0,v1,...> [<w0,w1,...> ...]`
- `nbase-cli search-text <dir> <query> [--k <K>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]` / `search-text-batch <dir> <file.ndjson|-> [--k <K>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]` / `search-hybrid <dir> <q0,q1,...|-> <query_text> [--k <K>] [--alpha <A>] [--rrf-k <R>] [--metric <M>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]` / `search-hybrid-batch <dir> <file.ndjson|-> [--k <K>] [--alpha <A>] [--rrf-k <R>] [--metric <M>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]`
- `nbase-cli rebuild <dir> [--threads <T>]` / `compact <dir>` / `checkpoint <dir>`
- `nbase-cli import <dir> <file.ndjson|-> [--upsert] [--threads <T>]` / `export <dir> [file.ndjson|-] [--ids <id1,id2,...>] [--filter <json>] [--include-vectors|--no-vectors] [--include-meta|--no-meta] [--include-text|--no-text]`

The CLI `get` comma-separated vector output and vector fields in JSON/NDJSON output use nine significant digits for float32 round-trip fidelity.

When run against a directory with uncheckpointed `wal.nbw` frames (for example after an unclean `nbased` shutdown), read-only CLI commands replay `wal.nbw` in memory without truncating it, while mutating CLI commands (`add`, `upsert`, `patch*`, `delete*`, `set-meta*`, `set-text*`, `import`, `compact`, `rebuild`) persist the updated snapshot and reset superseded `wal.nbw` entries to the 64-byte header; `checkpoint` checkpoints via `nbase_open_wal` and `nbase_wal_checkpoint`.
