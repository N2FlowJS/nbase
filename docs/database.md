# Database Lifecycle, Durability & Caching

## Opening & Creating (`nbase_db_t`)

- **`nbase_create(&cfg, &out_db)`**: Initializes an in-memory vector store, metadata store, optional HNSW graph (`cfg.enable_hnsw`), RW lock, and LRU query cache (`cfg.cache_capacity`).
- **`nbase_save(db, dir_path)`**: Atomically replaces each snapshot file via temp-file + `fsync` + `rename` in order: `vectors.nbv`, `hnsw.nbi` (when HNSW is enabled, otherwise unlinked), `meta.nbm` (when metadata exists, otherwise unlinked), and `bm25.nbbm` (when text docs exist, otherwise unlinked). A failure on one file leaves the previous complete version of that file and subsequent files intact. When `db` has no attached WAL handle (`nbase_create` or `nbase_open`) and `dir_path` already contains an uncheckpointed `wal.nbw` (`> 64` bytes), `nbase_save` resets `wal.nbw` back to its 64-byte header (preserving `next_seq`) only after every snapshot file succeeds; if any snapshot write fails (`NBASE_ERR_IO`), `wal.nbw` is preserved untouched. When `db` has an attached WAL (`nbase_open_wal` or `nbase_wal_enable`), calling `nbase_save` to a separate backup directory neither creates `wal.nbw` there nor resets the live `wal.nbw`.
- **`nbase_open(dir_path, &out_db)`**: Loads persisted snapshots into memory and replays `wal.nbw` if present. If `hnsw.nbi` is corrupt, truncated, or its node counts disagree with the vector store, the index is rebuilt from active vectors; the old file is preserved as `hnsw.nbi.corrupt.<pid>.<n>` and the rebuilt index is written atomically. Corrupt vector, metadata, or WAL files still fail startup so their contents are not silently replaced. An unsupported HNSW file version returns `NBASE_ERR_UNSUPPORTED` and is not overwritten.
- **`nbase_open_mmap(dir_path, &out_db)`**: Maps `vectors.nbv` read-only with zero heap copy for vector payloads (`mmap_backed = true`; write/mutation operations return `NBASE_ERR_UNSUPPORTED`).
- **`nbase_open_wal(dir_path, &out_db)`**: Opens directory, replays any uncheckpointed `wal.nbw` frames, and keeps `wal.nbw` attached so all subsequent mutations are crash-safe.

## Write-Ahead Log (`src/wal.c`)

- Call `nbase_wal_enable(db, dir_path)` on a live DB to write a baseline checkpoint and begin appending binary CRC32-protected `nbw_frame_hdr_t` frames (`ADD`, `UPSERT`, `DELETE`, `SET_META`, `UPDATE_META`, `DELETE_META`, `COMPACT`, `SET_TEXT`, `DELETE_TEXT`).
- Partial/torn tail frames left by power loss or mid-write crashes are automatically detected and truncated cleanly on replay.
- Batched vector appends roll back to the pre-append file offset and restore the next sequence number if a write or `fsync` fails, so a failed batch does not leave a partial frame group behind.
- `nbase_wal_checkpoint(db)` writes the full snapshot (`vectors.nbv` -> `hnsw.nbi` -> `meta.nbm` -> `bm25.nbbm`) and resets `wal.nbw` only after every file persists cleanly. If snapshot persistence fails mid-checkpoint (e.g., `NBASE_ERR_IO` after writing `vectors.nbv` but before `hnsw.nbi`, `meta.nbm`, or `bm25.nbbm`), `wal.nbw` is preserved untouched.
- WAL replay handlers (`nbase_db_replay_vec`, `nbase_db_replay_delete`, `nbase_db_replay_meta`, `nbase_db_replay_text`) are idempotent across partially or fully checkpointed snapshots: vector adds/upserts replay as idempotent upserts (preventing `NBASE_ERR_ALREADY_EXISTS`), deletes clean remaining metadata/BM25 state when the vector slot is already gone, and metadata/text replays check slot existence and ignore redundant deletes.

## Compaction & Index Maintenance

- **`nbase_compact(db)`**: Reclaims tombstone slots (`NBASE_SLOT_TOMBSTONE`) inside `nbase_store_t`, shrinks contiguous arrays, and rebuilds the HNSW graph cleanly.
- **`nbase_rebuild_hnsw(db)`** / **`nbase_rebuild_hnsw_mt(db, num_threads)`**: Drops deleted-node tombstones from the HNSW graph and inserts active nodes in parallel across 256 lock stripes.

## Thread-Safe LRU Query Result Cache

- Configure either at startup (`cfg.cache_capacity`) or at runtime (`nbase_cache_configure(db, max_entries)`). Set `max_entries = 0` to disable and free cached results, or `nbase_cache_clear(db)` to flush entries.
- Cache keys encode `(dim, k, ef_search, mode, metric, query_bytes, serialized_meta_filter)` and bypass caching when `opts.skip_cache = true` or a C function pointer `opts.filter != NULL` is supplied.
- Mutations (`add`, `add_batch`, `upsert`, `delete`, `delete_batch`, `delete_by_filter`, `set_meta`, `update_meta`, `delete_meta`, `compact`, `rebuild_hnsw*`) automatically invalidate the query cache so stale results are never served.
- Strict lock order prevents deadlocks: `pthread_rwlock_*(&db->rwlock)` -> `pthread_mutex_lock(&db->cache_lock)`.

## Memory Accounting

`nbase_stats(db, &st)` computes `st.memory_bytes` across active store buffers, HNSW adjacency lists/metadata, typed metadata tables, BM25 inverted index allocations, and live LRU cache entries.
