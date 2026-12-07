# Node.js & Python SDKs

The `sdk/` directory contains dependency-free HTTP clients for the `nbased` REST API. Both clients cover the same endpoint surface; the language-specific READMEs document every method and option.

- [Node.js SDK](../sdk/nodejs/README.md): `@n2flowjs/nbase`, Node.js 18+, no runtime dependencies.
- [Python SDK](../sdk/python/README.md): `nbase`, Python 3.8+, standard library only.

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

## Shared Capabilities

- Vector CRUD and batch helpers: `add`, `addMany` / `add_many`, `upsert`, `get`, `getMany` / `get_many`, `exists`, `delete`, `deleteMany` / `delete_many`, `deleteByFilter` / `delete_by_filter`.
- Partial updates with `patch` / `patch_many`: metadata is merged by default, `replaceMetadata` / `replace_metadata` replaces the full object, and `metadata: null` or `text: null` clears the field.
- Metadata and searchable-text helpers: get, set, delete, and batch variants for both.
- Search: vector, metadata scan, similar-by-ID, single and batch radius, BM25 text (single and batch), hybrid (single and batch), relationships, and communities.
- Distance and reranking: `distance` and `rerank`.
- Maintenance: `save`, `checkpoint`, `compact`, `rebuild`, `configureCache` / `configure_cache`, `setCacheCapacity` / `set_cache_capacity`, and `clearCache` / `clear_cache`.
- NDJSON: `exportNdjson` / `export_ndjson` for raw output, `exportVectors` / `export_vectors` for decoded records, `importNdjson` / `import_ndjson`, and `importVectors` / `import_vectors`.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch` / `ef_search`, `maxDistance` / `max_distance`, `skipCache` / `skip_cache`, and `includeMetadata` / `include_metadata`, `includeVectors`, and `includeText`.

## Validation & IDs

- Helpers validate vector values, `k` in `1..10000`, batch sizes, text query types, metadata filters, and float32 radius limits before sending a request. Vector dimensions are still checked by the server.
- Metadata validation rejects empty keys and the reserved keys `__proto__`, `constructor`, and `prototype`.
- Vector IDs span the full unsigned 64-bit range.
  - Node.js accepts decimal strings or `bigint`. JavaScript `number` IDs are accepted only when they are safe integers. Response integers outside `Number.MAX_SAFE_INTEGER` are returned as decimal strings.
  - Python accepts integers or decimal strings and preserves response integers exactly.
- Metadata integers must fit the server's signed 64-bit range. Node.js callers should pass `bigint` for values outside the safe-integer range.

## Errors & Partial Writes

Both clients raise a typed error with the HTTP `status` and parsed `payload`:

- Node.js: `NBaseError`.
- Python: `NBaseError` with `status` and `payload`.

For write failures that occur after some vectors were applied, the payload contains `partial: true` and `vectors_written`. Inspect the affected IDs before retrying. The clients reject HTTP redirects so API keys are never forwarded to another host.

## Compatibility

The SDKs target the current `nbased` REST API. The npm package keeps the name `@n2flowjs/nbase`, but its former embedded TypeScript database API has been replaced by this REST client, which is a breaking change. See the [migration guide](migration.md) for legacy environment variables and code mappings.

## Running SDK Tests

Both SDK test suites use only language-builtin test runners (`node:test` and `unittest`) with no external dependencies:

```bash
npm --prefix sdk/nodejs test
python3 -m unittest discover -s sdk/python/tests -t sdk/python -v
```
