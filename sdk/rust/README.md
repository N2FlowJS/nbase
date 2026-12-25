# nbase Rust SDK

Blocking Rust client for an nbase `nbased` server. Responses are returned as
[`serde_json::Value`], so any endpoint field can be inspected without a local
schema.

```toml
[dependencies]
nbase = { path = "sdk/rust" }
serde_json = "1"
```

```rust
use nbase::{json, AddOptions, Metadata, NBaseClient, SearchOptions};

let db = NBaseClient::new("http://localhost:1307").with_api_key("secret");

let mut metadata = Metadata::new();
metadata.insert("kind".to_string(), json!("example"));

db.add(
    1,
    &[0.1, 0.2, 0.3],
    AddOptions {
        metadata: Some(metadata),
        text: Some("hello world".to_string()),
    },
)?;

let hits = db.search(
    &[0.1, 0.2, 0.3],
    5,
    SearchOptions::default()
        .include_metadata(true)
        .include_vectors(true),
)?;
println!("{hits}");
# Ok::<(), nbase::NBaseError>(())
```

## Methods

The client covers the same endpoint surface as the Node.js and Python SDKs:

- Vector CRUD and batch helpers: `add`, `upsert`, `patch`, `patch_many`, `add_many`, `get`, `get_many`, `exists`, `exists_many`, `delete`, `delete_many`, `delete_by_filter`, `count`.
- Partial updates use `PatchValue`: `Patch::new(id).metadata(metadata)` merges metadata, `clear_metadata()` and `clear_text()` clear fields, and `replace_metadata(true)` replaces the complete metadata object.
- Metadata and text helpers: `get_metadata`, `set_metadata`, `delete_metadata`, `get_metadata_many`, `set_metadata_many`, `delete_metadata_many`, and the equivalent text helpers.
- Search: `search`, `search_metadata`, `search_batch`, `search_similar`, `search_radius`, `search_radius_batch`, `search_text`, `search_text_batch`, `search_hybrid`, `search_hybrid_batch`, `search_relationships`, `search_communities`.
- `SearchOptions` forwards `filters`, `metric`, `mode`, `efSearch`, `maxDistance`, `skipCache`, `includeMetadata`, `includeVectors`, `includeText`, `alpha`, `rrfK`, `rerank`, `rerankingMethod`, `rerankLambda`, `rerankWeights`, and `threads`. Use `SearchOptions::extra("name", value)` for any other server option.
- `distance` and `rerank` helpers.
- Maintenance: `save`, `checkpoint`, `compact`, `rebuild`, `configure_cache`, `set_cache_capacity`, `clear_cache`.
- NDJSON: `export_ndjson` returns raw text, `export_vectors` returns decoded records, `import_ndjson` sends raw text, and `import_vectors` validates and imports records.

## Validation and IDs

- Vector IDs use `u64`, covering the full unsigned 64-bit range. `NBaseClient::parse_id("18446744073709551615")` converts decimal strings; out-of-range values return an error.
- Metadata is `serde_json::Map<String, Value>`. Empty keys and the reserved keys `__proto__`, `constructor`, and `prototype` are rejected. Values must be scalar strings, booleans, or numbers, and integers must fit the signed 64-bit range.
- Helpers validate vectors, `k` in `1..=10000`, batch sizes, filters, `maxDistance`, reranking options, and import dimensions before sending a request. Vector dimensions are still checked by the server.

## Errors

All failures return `NBaseError`:

- `status()` is `Some(u16)` for HTTP errors and `None` for validation or transport failures.
- `payload()` returns the parsed error body when available.
- `source()` exposes the underlying transport error.

For write failures that occur after some vectors were applied, the payload contains `partial: true` and `vectors_written`. The client rejects HTTP redirects, so an API key is never forwarded to another host.

## Tests

The test suite starts local mock HTTP servers and uses no external services:

```bash
cargo test
```

## License

MIT

## Multi-Collection API

```rust
let cols = client.list_collections()?;
client.create_collection("qwen3", 1024, "cosine", Some(128))?;
let info = client.get_collection("qwen3")?;

let qwen = client.collection("qwen3");
let stats = qwen.stats()?;
let hits = qwen.search(&vec_1024, 5, SearchOptions::default())?;
client.delete_collection("qwen3")?;
```
