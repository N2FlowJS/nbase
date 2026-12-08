# Node.js, Python, Rust & .NET SDKs

The `sdk/` directory contains HTTP clients for the `nbased` REST API. All four
clients cover the same endpoint surface; the language-specific READMEs document
every method and option.

- [Node.js SDK](../sdk/nodejs/README.md): `@n2flowjs/nbase`, Node.js 18+, no runtime dependencies.
- [Python SDK](../sdk/python/README.md): `nbase`, Python 3.8+, standard library only.
- [Rust SDK](../sdk/rust/README.md): `nbase`, Rust 1.88+, blocking client backed by `ureq` and `serde_json`.
- [.NET SDK](../sdk/dotnet/README.md): `NBase`, .NET 8+, async client using `HttpClient` and `System.Text.Json`.

## Install & Connect

```bash
npm install @n2flowjs/nbase
```

```js
import { NBaseClient } from "@n2flowjs/nbase";

const db = new NBaseClient({
  url: "http://localhost:1307",
  apiKey: process.env.NBASE_API_KEY,
});

await db.add("1", [0.1, 0.2, 0.3], {
  metadata: { category: "demo" },
  text: "A sample document",
});

const hits = await db.search([0.1, 0.2, 0.3], 5, {
  includeMetadata: true,
});
console.log(hits);
```

```bash
pip install ./sdk/python
```

```python
from nbase import NBaseClient

db = NBaseClient("http://localhost:1307", api_key="secret")
db.add(1, [0.1, 0.2, 0.3], metadata={"category": "demo"}, text="A sample document")
hits = db.search([0.1, 0.2, 0.3], k=5, include_metadata=True)
print(hits)
```

```toml
# Cargo.toml
[dependencies]
nbase = { path = "sdk/rust" }
```

```rust
use nbase::{AddOptions, Metadata, NBaseClient, SearchOptions, json};

let db = NBaseClient::new("http://localhost:1307").with_api_key("secret");
let mut metadata = Metadata::new();
metadata.insert("category".to_string(), json!("demo"));

db.add(
    1,
    &[0.1, 0.2, 0.3],
    AddOptions { metadata: Some(metadata), text: Some("A sample document".to_string()) },
)?;
let hits = db.search(
    &[0.1, 0.2, 0.3],
    5,
    SearchOptions::default().include_metadata(true),
)?;
println!("{hits}");
# Ok::<(), nbase::NBaseError>(())
```

```csharp
using System.Text.Json.Nodes;
using NBase;

using var db = new NBaseClient("http://localhost:1307", apiKey: "secret");
await db.AddAsync(
    1,
    new[] { 0.1f, 0.2f, 0.3f },
    new JsonObject { ["category"] = "demo" },
    "A sample document");
var hits = await db.SearchAsync(
    new[] { 0.1f, 0.2f, 0.3f },
    5,
    new SearchOptions { IncludeMetadata = true });
Console.WriteLine(hits);
```

## Shared Capabilities

- Vector CRUD and batch helpers: `add`, `addMany` / `add_many` / `add_many` / `AddManyAsync`, `upsert`, `get`, `getMany` / `get_many` / `get_many` / `GetManyAsync`, `exists`, `delete`, `deleteMany` / `delete_many` / `delete_many` / `DeleteManyAsync`, `deleteByFilter` / `delete_by_filter` / `delete_by_filter` / `DeleteByFilterAsync`.
- Partial updates with `patch` / `patch_many` / `patch` / `PatchAsync`: metadata is merged by default, `replaceMetadata` / `replace_metadata` / `replace_metadata` / `ReplaceMetadata` replaces the full object, and `metadata: null` or `text: null` clears the field. Rust uses `PatchValue::Null` via `clear_metadata` and `clear_text`; .NET uses `ClearMetadata` and `ClearText`.
- Metadata and searchable-text helpers: get, set, delete, and batch variants for both.
- Search: vector, metadata scan, similar-by-ID, single and batch radius, BM25 text (single and batch), hybrid (single and batch), relationships, and communities.
- Distance and reranking: `distance` and `rerank`.
- Maintenance: `save`, `checkpoint`, `compact`, `rebuild`, `configureCache` / `configure_cache` / `configure_cache` / `ConfigureCacheAsync`, `setCacheCapacity` / `set_cache_capacity` / `set_cache_capacity` / `SetCacheCapacityAsync`, and `clearCache` / `clear_cache` / `clear_cache` / `ClearCacheAsync`.
- NDJSON: `exportNdjson` / `export_ndjson` / `export_ndjson` / `ExportNdjsonAsync` for raw output, `exportVectors` / `export_vectors` / `export_vectors` / `ExportVectorsAsync` for decoded records, `importNdjson` / `import_ndjson` / `import_ndjson` / `ImportNdjsonAsync`, and `importVectors` / `import_vectors` / `import_vectors` / `ImportVectorsAsync`.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch` / `ef_search`, `maxDistance`, `skipCache`, and `includeMetadata` / `include_metadata`, `includeVectors`, and `includeText`. The Rust and .NET clients expose `extra` / `Extra` for server options without a dedicated field.

## Validation & IDs

- Helpers validate vector values, `k` in `1..10000`, batch sizes, text query types, metadata filters, and float32 radius limits before sending a request. Vector dimensions are still checked by the server.
- Metadata validation rejects empty keys and the reserved keys `__proto__`, `constructor`, and `prototype`.
- Vector IDs span the full unsigned 64-bit range.
  - Node.js accepts decimal strings or `bigint`. JavaScript `number` IDs are accepted only when they are safe integers. Response integers outside `Number.MAX_SAFE_INTEGER` are returned as decimal strings.
  - Python accepts integers or decimal strings and preserves response integers exactly.
  - Rust uses `u64`; `NBaseClient::parse_id` converts decimal strings.
  - .NET uses `ulong`.
- Metadata integers must fit the server's signed 64-bit range. Node.js callers should pass `bigint` for values outside the safe-integer range. Rust and .NET reject unsigned integers above `i64::MAX` / `long.MaxValue` during local validation.
- Local validation failures use the language's conventional error type: `TypeError`/`RangeError` in Node.js, `TypeError`/`ValueError` in Python, `NBaseError` in Rust, and `ArgumentException`/`ArgumentOutOfRangeException` in .NET.

## Errors & Partial Writes

HTTP and transport failures raise a typed error with the status and parsed payload:

- Node.js and Python: `NBaseError` (`status` and `payload`).
- Rust: `NBaseError` (`status()`, `payload()`, and `source()`).
- .NET: `NBaseException` (`Status`, `Payload`, and `InnerException`).

For write failures that occur after some vectors were applied, the payload contains `partial: true` and `vectors_written`. Inspect the affected IDs before retrying. The clients reject HTTP redirects so API keys are never forwarded to another host.

## Compatibility

The SDKs target the current `nbased` REST API. The npm package keeps the name `@n2flowjs/nbase`, but its former embedded TypeScript database API has been replaced by this REST client, which is a breaking change. See the [migration guide](migration.md) for legacy environment variables and code mappings.

## Running SDK Tests

The test suites use only language-builtin or locally declared test harnesses with no external services:

```bash
npm --prefix sdk/nodejs test
python3 -m unittest discover -s sdk/python/tests -t sdk/python -v
cargo test --manifest-path sdk/rust/Cargo.toml
dotnet run --project sdk/dotnet/NBase.Tests
```
