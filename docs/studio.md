# nbase Studio, Docker & Backups

**nbase Studio** is a browser application bundled into the Docker image. It talks to the `nbased` REST API through the same origin, so no separate frontend build or CORS configuration is required for the default deployment.

The image runs two processes under `docker/entrypoint.sh`:

- `nginx-light` on port `80`, serving Studio and proxying `/api/*`, `/health`, `/stats`, and `/metrics` to `nbased`.
- `nbased` on `127.0.0.1:1307` inside the container, backed by the `/data` volume.

## Quick Start

```bash
cp .env.example .env
docker compose up -d --build
curl -fsS http://127.0.0.1:1307/health
```

Open <http://127.0.0.1:1307> for Studio. The REST API is available on the same origin under `/api/*`.

Without the Compose plugin, use the standalone Docker helper:

```bash
sh docker/run.sh
```

`docker/run.sh` builds the image, recreates the `nbase-studio` container, keeps the configured data volume, and waits up to 300 seconds for the healthcheck. If the new container fails to start or become healthy, it attempts to restore the previous image with the same volume and settings, prints recent logs, and exits non-zero.

To move an existing manually started container to Compose, remove it first so its name and port are free. The named volume is preserved:

```bash
docker rm -f nbase-studio
docker compose up -d --build
```

## Configuration

Copy `.env.example` to `.env` and adjust the values. Explicitly exported environment variables take precedence over `.env`.

| Variable | Default | Description |
|---|---|---|
| `STUDIO_PORT` | `1307` | Host port for Studio and the proxied REST API |
| `STUDIO_BIND` | `127.0.0.1` | Host interface to bind; set `0.0.0.0` only for intentional remote access |
| `NBASE_IMAGE` | `nbase:local` | Docker image tag built and run by Compose / `docker/run.sh` |
| `NBASE_CONTAINER` | `nbase-studio` | Container name |
| `NBASE_VOLUME` | `nbase_studio_data` | Named volume mounted at `/data` |
| `NBASE_DIM` | `128` | Vector dimension for a new database |
| `NBASE_METRIC` | `euclidean` | Distance metric |
| `NBASE_WORKERS` | `4` | `nbased` worker threads (`1..32`) |
| `NBASE_CACHE_SIZE` | `256` | LRU query cache entries (`0` disables) |
| `NBASE_MAX_BODY_BYTES` | `8388608` | Maximum HTTP request body; the Nginx proxy ceiling is 64 MiB |
| `NBASE_MAX_RESPONSE_BYTES` | `67108864` | Maximum NDJSON export response |
| `NBASE_API_KEY` | *(empty)* | Bearer token required by `/api/*` when set |
| `NBASE_RATE_LIMIT` | `0` | Maximum `/api/*` requests per second (`0` disables) |
| `NBASE_CORS_ORIGIN` | *(empty)* | Exact browser origin allowed to call the API, or `*` |

Security defaults are intentionally local-only. Before exposing Studio beyond `127.0.0.1`, set `STUDIO_BIND=0.0.0.0`, configure `NBASE_API_KEY`, and restrict `NBASE_CORS_ORIGIN` when a different browser origin is used.

## Studio Features

- Hash-routed multi-page navigation (`router.js`: `#overview`, `#vectors`, `#search`, `#batch-search`, `#graph`, `#tools`, `#api`) with a responsive mobile drawer and bottom quick navigation bar.
- Optional gateway session authentication (`auth.js`): probes `GET /auth/me` over HTTP(S), leaves Studio unlocked when static Nginx returns `404`, and supports `/auth/login`, `/auth/logout`, and `/auth/change-password` when deployed behind an auth gateway.
- Multiple saved connection profiles per browser.
- Vector create, edit, delete, single-ID lookup, and bulk deletion.
- Server-side metadata filtering of the vector table (JSON object or condition array), page sizes of 6/20/50/100 rows, and paging across matches.
- Single-ID lookup, plus batch lookup of up to 10,000 unique IDs through `POST /api/vectors/get` by entering comma- or space-separated IDs in the table filter. Missing IDs are shown as not found and the pager is disabled while lookup results are displayed.
- Bulk metadata and searchable-text updates.
- Bulk add or upsert of many vectors from a JSON array, split into bounded batches with live progress, per-record validation (ID, dimension, metadata, text), and add-mode duplicate-ID rejection.
- A **Distance & rerank** panel: compute 1-to-N distances through `POST /api/distance` with any supported metric, and rerank existing candidates through `POST /api/rerank` using `standard`, `diversity` (MMR with λ), or `weighted` (metadata weights) methods. Weighted rerank weights accept a JSON object of up to 1,024 fields with finite numeric values, matching the server limit; larger objects are rejected before sending. Rerank results can independently include metadata (`includeMetadata`), searchable text (`includeText`), and optional vector previews through `includeVectors`, rendered consistently with search and batch results. Metadata and text are enabled by default.
- NDJSON export of selected vectors, of every vector matching the current metadata filter, or of the full database, with streamed downloads where the browser supports the File System Access API.
- Validated NDJSON import with duplicate-ID checks, add/upsert modes, and a configurable worker-thread count (`?threads`, `0` = auto).
- Vector, BM25 text, hybrid, metadata, and similarity search with server-applied metadata `filters` (JSON object or condition array), with metadata and searchable text shown together in each result row when enabled. Search validates `k` as an integer in 1..10,000 before sending, rejects invalid filter JSON client-side, and includes `maxDistance` only for vector and similarity modes.
- Advanced search engine options: engine mode (`auto`/`exact`/`hnsw`), optional distance metric override (collection default or `euclidean`, `squared_euclidean`, `cosine`, `inner_product`, `manhattan`, `chebyshev`, `hamming`), optional `efSearch` (integer 1..100,000), `skipCache`, and hybrid `rrfK` (finite number > 0). Choosing collection default or leaving `efSearch`/`rrfK` blank omits those fields from the request, invalid values are rejected client-side before sending, and text search hides and omits these options.
- Vector-search-only reranking controls: method `standard`, `diversity` (MMR with optional `rerankLambda` in 0..1, blank omitted), or `weighted` (non-empty `rerankWeights` JSON object mapping fields to finite numbers, at most 1,024 fields). Selecting Off or using text, hybrid, or similarity modes hides and omits all rerank fields; invalid lambda or weights are rejected client-side before sending.
- Paginated metadata search with offset/page-size controls and a result pager.
- Find-similar for a single row through `POST /api/vectors/:id/similar` and for up to 1,000 selected IDs through `POST /api/search/similar`, both honouring metadata filters, distance metric, maximum distance, search mode, `efSearch`, `skipCache`, optional metadata (`includeMetadata`) and searchable text (`includeText`) and vectors in results; batch find-similar also forwards the selected worker-thread count (`threads`, `0` = auto).
- Delete by metadata filter through `POST /api/vectors/delete`, alongside ID-based deletion. The confirmation dialog previews how many vectors match the current filter through `POST /api/vectors/count` and refreshes the count as the filter is edited.
- Dedicated **Batch Search** page (`#batch-search`) for vector, radius, BM25 text, and hybrid RRF multi-query search with metadata filters and advanced options (search mode, `efSearch`, `skipCache`, distance metric, maximum distance for vector/radius batches, hybrid `alpha`/`rrfK`, optional metadata, searchable text, and vectors in results). Vector/radius queries accept a JSON array of vectors (`maxDistance` is required for radius and `maxResults` defaults to 100); text queries accept one query per line or a JSON array of strings and hide engine options; hybrid queries accept a JSON array of `{"query": [...], "text": "..."}` objects with at least one non-empty field. Validation matches server limits before sending: 1..10,000 vector/radius queries or 1..1,000 text/hybrid queries, `k` 1..1,000 for vector and 1..10,000 for text/hybrid, `maxResults` 1..10,000, `threads` 0..64, `efSearch` 1..100,000, `alpha` 0..1, and `rrfK` > 0. Results are grouped per query with hit counts, inspect and Copy JSON actions, and metadata/text/vector toggles honoured for every batch mode.
- k-NN relationship and community analytics.
- Rolling latency and query-cache telemetry, plus a live `GET /metrics` panel with Prometheus counters and gauges.
- Instance-health card with engine version, SIMD backend, HNSW state and level, p50 search latency, total storage slots, tombstone count, HNSW live/deleted node counts, and storage mode (`Memory-mapped` or `In-memory`), refreshed every 30 seconds.
- Interactive API playground covering the endpoint surface, including `HEAD` existence checks for `/health`, vectors, per-ID metadata, and per-ID text, plus per-ID metadata and text operations, similar-by-ID, bulk metadata/text writes, batch search, multi-line NDJSON import bodies (`Content-Type: application/x-ndjson`), export, and query-cache configuration.
- Maintenance actions: save, WAL checkpoint, compaction, HNSW rebuild, and query-cache configuration.

Studio splits export and batch-search requests when the server response limit requires it. Exports and **Select all** scoped to a metadata filter collect matching IDs page by page through `POST /api/search/metadata`, so the filter is applied by the server rather than the browser; exports then request those IDs as NDJSON chunks. Bulk operations retry rate-limited requests and split requests rejected for size when the operation supports it.

## Backup, Verify & Restore

The helper scripts require Python 3.10+ and read `.env` automatically. They use `NBASE_SERVER_URL` (or `NBASE_BACKUP_URL`) when set, otherwise `http://127.0.0.1:${STUDIO_PORT}`.

### Create a backup

```bash
sh docker/backup.sh
```

The backup is written to `./backups/nbase-<timestamp>.ndjson` by default, together with `nbase-<timestamp>.ndjson.manifest.json`. The manifest records the source version, dimension, metric, record count, and SHA-256. Set `NBASE_BACKUP_DIR` to change the destination.

The script validates every exported record against restore limits (768 KiB per record), verifies the vector ID set before and after export, and retries oversized pages in smaller ID batches. Keep the NDJSON file and its manifest together. Run backups while writes are quiescent: the REST export is not a transactionally frozen snapshot, so concurrent updates to existing IDs cannot be detected.

### Verify a backup offline

```bash
sh docker/verify.sh ./backups/nbase-20261130T120000Z.ndjson
```

Verification does not contact a server. It checks strict JSON, required record fields, consistent vector dimensions, duplicate IDs, and, when a manifest is present, the checksum and metadata. Legacy NDJSON files without a manifest are still accepted.

### Restore a backup

```bash
sh docker/restore.sh ./backups/nbase-20261130T120000Z.ndjson
```

Restore validates every record and the vector dimension before writing, checks all target IDs for conflicts in add mode, and imports in bounded batches. With a manifest it also confirms the checksum and dimension, and warns when the source version or metric differs.

Pass `--upsert` to replace matching IDs, including clearing metadata and searchable text when the backup contains an empty metadata object or `null` text:

```bash
sh docker/restore.sh ./backups/nbase-20261130T120000Z.ndjson --upsert
```

Keep writes to the target quiescent between the conflict check and the import. The REST API does not provide a transaction across batches: the server commits each batch as it arrives, so earlier batches remain applied if a later request fails. Inspect the target before retrying, especially with `--upsert`.

### Exit codes

| Code | Meaning |
|---|---|
| `0` | Success |
| `2` | Command-line usage error |
| `3` | Invalid backup data or inconsistent server response |
| `4` | Server/API connection failure |
| `5` | Local filesystem or verification-database error |
| `6` | Restore conflict: IDs already exist in add mode |
| `7` | Restore was sent or interrupted and may have partially applied; inspect the target before retrying |
| `130` | Interrupted before any uncertain writes |

An interrupted backup reports whether the NDJSON file and manifest were already published.

### Testing Backup Tooling

Run the dependency-free Python `unittest` suite (`docker/tests/test_backup_tooling.py`, backed by a local `ThreadingHTTPServer` mock, Python 3.10+ required):

```bash
# Directly via unittest
cd docker && python3 -B -m unittest discover -s tests -v

# Or through CTest after configuring a non-sanitizer build
ctest --test-dir /tmp/nbase-release -R docker_backup_suite --output-on-failure
```

## Image Details

- Runtime base: `debian:bookworm-slim` with `nginx-light` and `curl`.
- Static Studio assets (`index.html`, `app.js`, `auth.js`, `router.js`, `style.css`) are copied to `/usr/share/nginx/html/studio`, with explicit `=404` Nginx asset locations for `/auth.js`, `/app.js`, `/router.js`, and `/style.css`.
- Nginx security headers include CSP, `X-Content-Type-Options`, `X-Frame-Options`, `Referrer-Policy`, and `Permissions-Policy`.
- Request bodies are capped at 64 MiB by Nginx; keep `NBASE_MAX_BODY_BYTES` at or below that value.
- The container healthcheck verifies `/studio-health`, `/`, `/app.js`, `/style.css`, and `/health`.
- Data persists in the configured named volume at `/data`.

## Native Desktop Studios (Linux GTK3 & Windows Win32)

In addition to the **Web Studio** served directly by `nbased` from the on-disk `studio/` bundle (React + TypeScript + Tailwind SPA), `nbase` ships two pure native desktop applications with **no WebView**:

- **Linux Native Studio (`apps/linux-studio/`)** — modular C++17 GTK3 app with `Overview`, `Collections`, `Vectors`, `Search`, and `Configuration` tabs.
- **Windows Native Studio (`apps/win-studio/`)** — modular Win32 GDI Unicode app built with MSVC / MinGW-w64 (`nbase-studio.exe`), using owner-drawn result cards and `CreateFontW`.

### Shared Desktop Capabilities

- **Offline `Prompt` typography**: `Prompt-Regular.ttf` and `Prompt-Bold.ttf` are bundled locally into Web Studio (`studio/fonts/`, `@font-face`) and registered via Fontconfig on Linux (`${CMAKE_INSTALL_DATAROOTDIR}/nbase/fonts`) with zero CDN dependency.
- **Light / Dark theme toggle**: Available in the header across Web, Linux GTK3 (`nb-dark` CSS), and Win32 Native (`Theme::set_dark`).
- **Overview KPIs & index stats**: Matches Web Studio with 4 KPI cards (`Active Vectors`, `Dimensions`, `Memory Footprint`, `Text Documents`), `HNSW Nodes` / `HNSW Deleted` / `Cache Capacity`, plus Cache Hit Rate & Slot Utilization progress bars.
- **Multi-model OpenAI-compatible `/embeddings`**: Configured via `apps/studio_embeddings.hpp` (`curl` on Linux, `WinHTTP` on Windows) and persisted in `<data_dir>/embeddings.tsv`. Both desktop Search tabs support switching between `BM25 Text` and `Vector (Embed)` modes using any saved model (e.g. Ollama `qwen3-embedding:0.6b` or Docker Model Runner).
- **Pairing with `nflow v2.0`**: Start `nbased` (or `nbase-studio`) on port `1307`, then launch `nflowd --port 8787 --upstream http://127.0.0.1:11434/v1 --nbase-url http://127.0.0.1:1307` to enable 2-tier semantic caching and persistent redacted trace storage directly in `nbase`.
