# CLI & Daemon Reference (`v1.35.54`)

> **Auto-generated** from [`apps/nbased.c`](../apps/nbased.c) and [`apps/nbase_cli.c`](../apps/nbase_cli.c) by `tools/generate_docs.c` (pure C11). Do not edit manually.

## `nbased` (HTTP/WAL Daemon)

```text
Usage: nbased [options]
  --host <ip>          Bind host (env NBASE_HOST / HOST, default 127.0.0.1)
  --port <port>        Listen port (env NBASE_PORT / PORT, default 3000)
  --data-dir <dir>     Persistent WAL directory (env NBASE_DATA_DIR / NBASE_DB_PATH)
  --dim <dim>          Vector dimension for new DB (env NBASE_DIM / NBASE_VECTOR_SIZE, default 128)
  --metric <name>      Distance metric (env NBASE_METRIC, default euclidean)
  --workers <n>        Worker threads (env NBASE_WORKERS, default 4)
  --ef-construction <n> HNSW build ef_construction for new DB (env NBASE_HNSW_EF_CONSTRUCTION, default 200)
  --cache-size <n>     LRU query cache entries (env NBASE_CACHE_SIZE, default 0=off)
  --max-body-bytes <n> Max HTTP request body bytes (env NBASE_MAX_BODY_BYTES, default 8 MiB, max 64 MiB)
  --max-response-bytes <n> Max NDJSON export response bytes (env NBASE_MAX_RESPONSE_BYTES, default 64 MiB)
  --api-key <key>      Optional Bearer API key (env NBASE_API_KEY / NBASE_API_KEYS)
  --rate-limit <rps>   Max /api/* requests per sec (env NBASE_RATE_LIMIT, 0=off)
  --cors-origin <orig> CORS Access-Control-Allow-Origin (env NBASE_CORS_ORIGIN / NBASE_CORS_ORIGINS)
  --studio-dir <dir>   Serve nbase Studio static files from directory (env NBASE_STUDIO_DIR)
  --max-active-collections <n> Max loaded non-default collections in RAM (env NBASE_MAX_ACTIVE_COLLECTIONS, 0=unlimited)
  --auto-memory        Auto-tune cache/limits from server/cgroup available RAM (default on, env NBASE_AUTO_MEMORY=0/1)
  --no-auto-memory     Disable automatic RAM-based tuning
  --memory-budget-pct <n> Target RAM budget % of available memory (env NBASE_MEMORY_BUDGET_PCT, 5..90, default 70)
  --wal-checkpoint-mb <n> Auto-checkpoint WAL when >= n MiB (env NBASE_WAL_CHECKPOINT_MB, 0=off, 1..1024)
  --auto-compact-tombstones <n> Auto-compact when tombstones >= n (env NBASE_AUTO_COMPACT_TOMBSTONES, 0=off)
  --version            Print version and exit
  --help               Show this help
```

## `nbase-cli` (Offline CLI & Updater)

```text
Usage: nbase-cli <command> [args]
Commands:
  version
  check-update [--json] [--repo <owner/name>]
  update [--check] [--yes] [--repo <owner/name>]
  init <dir> --dim <D> [--metric <M>] [--ef-construction <EF>] [--no-hnsw]
  info <dir>
  add <dir> <id> <v0,v1,...>
  upsert <dir> <id> <v0,v1,...>
  patch <dir> <id> [--vector <v0,v1,...>] [--meta <json>] [--replace-meta] [--clear-meta] [--text <str>|--clear-text]
  patch-batch <dir> <file.ndjson|->
  get <dir> <id>
  get-batch <dir> <id1,id2,...> [--include-vectors|--no-vectors] [--include-meta] [--include-text]
  exists <dir> <id1,id2,...>
  list <dir> [--offset <N>] [--limit <M>] [--include-vectors] [--include-meta] [--include-text]
  count <dir> [--filter <json>]
  delete <dir> <id>
  delete-batch <dir> <id1,id2,...>
  delete-by-filter <dir> --filter <json>
  set-meta <dir> <id> <json-object> [--update]
  set-meta-batch <dir> <file.ndjson|-> [--update]
  get-meta <dir> <id>
  get-meta-batch <dir> <id1,id2,...>
  delete-meta <dir> <id>
  delete-meta-batch <dir> <id1,id2,...>
  set-text <dir> <id> <text>
  set-text-batch <dir> <file.ndjson|->
  get-text <dir> <id>
  get-text-batch <dir> <id1,id2,...>
  delete-text <dir> <id>
  delete-text-batch <dir> <id1,id2,...>
  search <dir> <q0,q1,...> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]
  search-batch <dir> <file.ndjson|-> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]
  search-meta <dir> [--filter <json>] [--offset <N>] [--limit <N>] [--include-vectors] [--include-meta] [--include-text]
  rerank <dir> <diversity|weighted|standard> <id1:dist1,id2:dist2,...> [--k <K>] [--lambda <L>] [--weights <json>]
  find-similar <dir> <id> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]
  find-similar-batch <dir> <id1,id2,...> [--k <K>] [--ef <EF>] [--exact] [--metric <M>] [--max-distance <D>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]
  relationships <dir> [--k <K>] [--max-distance <D>] [--filter <json>]
  communities <dir> [--k <K>] [--max-distance <D>] [--filter <json>]
  distance <metric> <q0,q1,...> <v0,v1,...> [<w0,w1,...> ...]
  search-text <dir> <query> [--k <K>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]
  search-text-batch <dir> <file.ndjson|-> [--k <K>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]
  search-hybrid <dir> <q0,q1,...|-> <query_text> [--k <K>] [--alpha <A>] [--rrf-k <R>] [--metric <M>] [--filter <json>] [--json] [--include-vectors] [--include-meta] [--include-text]
  search-hybrid-batch <dir> <file.ndjson|-> [--k <K>] [--alpha <A>] [--rrf-k <R>] [--metric <M>] [--threads <T>] [--filter <json>] [--include-vectors] [--include-meta] [--include-text]
  rebuild <dir> [--threads <T>] [--ef-construction <EF>]
  compact <dir>
  checkpoint <dir>
  import <dir> <file.ndjson|-> [--upsert] [--threads <T>]
  export <dir> [file.ndjson|-] [--ids <id1,id2,...>] [--filter <json>] [--include-vectors|--no-vectors] [--include-meta|--no-meta] [--include-text|--no-text]
  table-init <dir>
  table-upsert <dir> <pk> [<json-fields>] [--ttl <sec>] [--if-absent] [--if-match <json>] [--atomic-inc <json>] [--replace]
  table-get <dir> <pk>
  table-delete <dir> <pk>
  table-query <dir> [--filter <json>] [--sort-by <key>] [--desc] [--limit <N>] [--offset <M>]
  table-stats <dir>
  table-sweep <dir>
  table-compact <dir>
  table-checkpoint <dir>
  table-export <dir> [file.ndjson|-] [--filter <json>] [--sort-by <key>] [--desc]
  table-import <dir> <file.ndjson|-> [--if-absent] [--replace]
```
