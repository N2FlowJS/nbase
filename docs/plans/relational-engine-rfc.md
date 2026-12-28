# RFC: Pure-C11 Relational Engine Layer for `nbase` (Tables, Indexes, Foreign Keys via `nbase_edge`, Joins & ACID Transactions)

- **Status**: Proposed for Research & Incremental Implementation
- **Target Repo**: [`N2FlowJS/nbase`](https://github.com/N2FlowJS/nbase) (baseline `v1.35.52`, pure C11, zero third-party runtime dependencies)
- **Origin / Production Field Test**: Derived from real production migration of **`nga4_hub`** (`game-livestream-tiktok`), which replaced SQLite (`1,148 KB` static binary) 100% with `nbased :1307` (`46 KB` `arm64-v8a` hub binary, `2,720+` live records, `< 10 ms` round-trip on Android `YF_023D` arm64, 2 GB RAM).

---

## 1. Executive Summary

Today, real applications using `nbased` (like multi-shop TikTok LIVE sync hubs, game state coordinators, and AI agent backends) store **two classes of data**:
1. **Vector + Full-Text Embeddings**: semantic similarity, player/document profiles, BM25 + HNSW hybrid search.
2. **Relational / Transactional State**: strict schemas, unique primary keys, atomic Compare-And-Swap (`CAS` / lock ownership), automatic row expiration (`ttl_sec`), foreign-key integrity, multi-table `JOIN`, `ORDER BY` leaderboards, and multi-row transactions.

Because **`nbase` already implements ~70% of a relational storage engine in pure C11**, adding a lightweight relational module allows applications to eliminate SQLite completely without sacrificing `nbase`'s single-binary, zero-dependency, low-RAM footprint:

| Existing `nbase` Primitive | Location | Relational Role |
|---|---|---|
| Dynamic typed fields & filters | [`include/nbase.h`](../../include/nbase.h) (`nbase_meta_field`, `nbase_meta_cond`) & [`src/meta.c`](../../src/meta.c) | Typed columns (`INT64`, `DOUBLE`, `BOOL`, `TEXT`), `WHERE` predicates (`eq`, `gt`, `lt`, `in`) |
| Slot store + collections | [`src/store.c`](../../src/store.c), [`src/nbase.c`](../../src/nbase.c) | Row storage (`dim = 0` vectorless table collections) |
| Append-only durable log + auto-checkpoint | [`src/wal.c`](../../src/wal.c) | ACID WAL persistence & multi-row `BEGIN`/`COMMIT`/`ROLLBACK` |
| Graph relationship edges | [`include/nbase.h`](../../include/nbase.h) (`nbase_edge`) | Native `1:N` / `N:M` Foreign-Key adjacency index & cascade checks |
| HTTP JSON server | [`src/http_server.c`](../../src/http_server.c) | REST `/api/tables/*` + hybrid relational+vector queries |

---

## 2. Production Pain Points Observed in Real Deployment (`YF_023D` arm64)

During live multi-channel streaming stress tests (`nga4_hub` + `nbased v1.35.52` on 2 GB RAM):
1. **Mandatory 64-dim vector allocation on non-vector entities**: Storing `maps`, `shops`, and `channels` via `/api/vectors/upsert` forces HNSW node + `float[dim]` memory even though those tables are only queried by exact key (`map_id`, `shop_id`).
2. **O(N) scans for leaderboards & full table hydration**: Without sorted secondary indexes on `score DESC` or `(map_id, shop_id)`, upstream hubs have to maintain an in-memory copy hydrated via paginated `/api/search/metadata`.
3. **Lack of native `TTL` & atomic `CAS` (`SET NX`)**: Expiring offline livestream hosts (`120s` heartbeat TTL) and enforcing 1-shop-per-channel required application-level mutexes instead of atomic DB primitives.
4. **No multi-table `JOIN` or Foreign Keys**: Resolving `shops ⋈ channels` (`host_channel_id` online status) currently needs either a manual C loop or SQLite.

---

## 3. Proposed Architecture (Zero External Dependencies, Pure C11)

Add a clean modular unit **`src/rel.c`** + **`src/rel_internal.h`** (strictly zero `sqlite3`/`libpq` dependencies) integrated with `nbase_db_t`, `wal.c`, `meta.c`, and `http_server.c`.

### Phase 1 — Vectorless Table Mode (`dim = 0`) + Schema Catalog
Allow creating a collection/table with `dim = 0` (`NBASE_COLLECTION_TABLE`), bypassing HNSW index construction and `float[]` vector buffers completely (~90% RAM reduction for relational entities).

```c
typedef enum nbase_col_type {
    NBASE_COL_INT64 = 1,
    NBASE_COL_DOUBLE,
    NBASE_COL_BOOL,
    NBASE_COL_TEXT,
    NBASE_COL_TIMESTAMP
} nbase_col_type_t;

typedef struct nbase_col_def {
    char name[64];
    nbase_col_type_t type;
    bool not_null;
    bool unique;
    nbase_meta_value_t default_val;
} nbase_col_def_t;
```

- Reuse `meta.c` row storage & `nbase_wal_append_meta*` in `wal.c`.
- **Expected gain**: `shops`, `maps`, `channels`, `orders` occupy only compact metadata structs with zero HNSW overhead.

### Phase 2 — Primary Key, Secondary Indexes, `TTL`, and Atomic `CAS`
- **Primary Key Hash Index** (`O(1)`): string or `uint64_t` PK lookup (composite PK via canonical `"key1\x1fkey2"`).
- **Secondary Sorted Index** (compact B-Tree or sorted dynamic block array on declared columns like `score DESC`, `(map_id, total_orders)`): unlocks instant `ORDER BY ... LIMIT K` leaderboards without scanning all rows.
- **Native Row `ttl_sec` + Passive/Active Sweeper**:
  - Each row stores optional `expires_at_ms`.
  - Expired rows are skipped atomically on reads, reclaimed cleanly during WAL compaction / auto-compact.
- **Atomic Conditional Writes (`CAS` / `UPSERT`)**:
  - `if_absent` (returns `409 Conflict` if PK already exists and not expired).
  - `if_match` (optimistic locking / compare-and-swap on a column value, e.g., claim shop only if `host_channel_id == ""` or owner expired).
  - `atomic_inc` (`total_orders += 1`, `total_score += delta` without read-modify-write races).

### Phase 3 — Foreign Keys (`FOREIGN KEY`) Built on `nbase_edge`
Leverage `nbase`'s existing `nbase_edge` infrastructure rather than building a separate pointer manager:
- Declaring `FOREIGN KEY (map_id) REFERENCES maps(map_id) ON DELETE CASCADE` creates and maintains typed edges (`edge_type = "fk:shops.map_id"`).
- **Write-time enforcement**: `INSERT`/`UPDATE` checks PK existence in parent table index in `O(1)` (rejects orphan rows with `NBASE_ERR_CONSTRAINT`).
- **Delete modes**: `RESTRICT` (fail if edge degree > 0), `CASCADE` (traverse child edges & delete in same TX), `SET NULL`.
- **Bonus capability**: graph traversal (`/api/search/relationships`) and relational FKs share the exact same underlying edge graph!

### Phase 4 — Relational Query Engine (`JOIN`, `GROUP BY`, `ORDER BY`, Hybrid SQL+Vector)
Expose clean REST JSON AST endpoints under `/api/tables/*` (plus optional lightweight SQL-subset parser later):

```text
POST /api/tables                    # Create table schema + PK + FKs + indexes
GET  /api/tables                    # List tables & row counts
POST /api/tables/{name}/rows/upsert # Upsert/Insert with CAS, TTL & atomic_inc
POST /api/tables/{name}/rows/delete # Delete with FK cascade/restrict
POST /api/tables/{name}/query       # Filter, Join, GroupBy, OrderBy, Limit/Offset
POST /api/tables/tx                 # Multi-statement atomic transaction batch
```

Example **Relational + TTL Query** (replaces SQLite completely in `nga4_hub`):
```json
{
  "from": "shops s",
  "join": [
    { "table": "channels c", "on": "c.channel_id = s.host_channel_id", "type": "LEFT" }
  ],
  "where": { "s.map_id": "nga4_bat_on" },
  "order_by": [{ "col": "s.shop_id", "dir": "asc" }],
  "limit": 50
}
```

- **Execution pipeline**:
  1. Index seek on `where` clauses (PK / secondary index before sequential scan).
  2. Hash Join (build hash table on smaller side — e.g. active `channels` — probe `shops`).
  3. Grouping & aggregates (`COUNT`, `SUM`, `AVG`, `MIN`, `MAX`).
  4. **Hybrid Relational + Vector Join**: filter/join relational tables first (`WHERE shop_id = 'caphe'`), then rank matching IDs via HNSW cosine/euclidean or BM25 full-text score in a single round-trip!

### Phase 5 — Multi-Row ACID Transactions on `wal.c`
Extend `nbase_wal_op_t` in [`src/nbase_internal.h`](../../src/nbase_internal.h):
- Add `NBASE_WAL_OP_TX_BEGIN`, `NBASE_WAL_OP_TX_COMMIT`, `NBASE_WAL_OP_TX_ABORT` tagged with `uint64_t tx_id`.
- During `nbase_wal_replay(...)`, buffer per-`tx_id` operations and apply atomically only when `TX_COMMIT` is present (discard uncommitted tail entries safely after power loss on edge devices).
- Under runtime execution, stage mutations in a small thread-local write-set, verify PK/UNIQUE/FK constraints & `CAS` preconditions, write `TX_BEGIN -> ops -> TX_COMMIT` cleanly to WAL under collection locks, then commit to memory indexes.

---

## 4. Suggested Rollout Milestones

1. **M1 — Table Collection (`dim = 0`) & PK Index**: ~400 LOC in `src/rel_table.c`, zero breaking changes to existing HNSW collections.
2. **M2 — Native `ttl_sec` + `CAS` + Atomic Increment**: Immediately eliminates custom TTL loops in downstream services (`nga4_hub`).
3. **M3 — Secondary Sorted Indexes (`ORDER BY ... LIMIT K`)**: Replaces O(N log N) client-side leaderboard sorting.
4. **M4 — Foreign Keys via `nbase_edge` + Hash `JOIN`**: Full relational integrity & `/api/tables/{name}/query`.
5. **M5 — Multi-Row WAL Transactions (`POST /api/tables/tx`)**: Crash-safe atomic cross-table updates (e.g., transfer shop ownership + close old channel session in one commit).
