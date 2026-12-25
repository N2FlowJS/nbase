# `@n2flowjs/nbase` Node.js SDK

Node.js client for the nbase HTTP API served by `nbased`. This package replaces the former embedded TypeScript database API with an SDK for the current C11 nbase engine. It requires Node.js 18 or newer and has no runtime dependencies.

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

IDs may be passed as decimal strings or `bigint` values across the full unsigned 64-bit range. JavaScript `number` IDs are accepted only when they are safe integers. For exact metadata integers outside JavaScript's safe range, pass a `bigint`; unsafe `number` metadata values are rejected before sending. Response IDs and metadata integers outside JavaScript's safe range are returned as decimal strings to avoid precision loss.

## Client API

- `health()` and `stats()`
- `add`, `upsert`, `patch`, `patchMany`, `addMany`, `get`, `getMany`, `exists`, `existsMany`, `delete`, `deleteMany`, `deleteByFilter`, `count`
- `getMetadata`, `setMetadata`, `deleteMetadata`, `getText`, `setText`, `deleteText`
- `getMetadataMany`, `setMetadataMany`, `deleteMetadataMany`, `getTextMany`, `setTextMany`, `deleteTextMany`
- `save`, `checkpoint`, `compact`, `rebuild`, `configureCache`, `setCacheCapacity`, `clearCache`
- `exportNdjson` for raw newline-delimited output and `exportVectors` for parsed records
- `importNdjson` for raw NDJSON and `importVectors` for validated record arrays
- `search`, `searchBatch`, `searchMetadata`, `searchSimilar`, `searchRadius`, `searchRadiusBatch`, `searchText`, `searchTextBatch`, `searchHybrid`, `searchHybridBatch`, `searchRelationships`, `searchCommunities`, `distance`, `rerank`
- `request(method, path, body)` for other documented REST endpoints

`patch` and `patchMany` merge metadata by default. Set `replaceMetadata: true` to replace the full metadata object; pass `metadata: null` or `text: null` to clear those fields.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch`, `maxDistance`, `skipCache`, and `includeMetadata`/`includeVectors`/`includeText`. Errors reject with `NBaseError`, with `status` and `payload` populated for HTTP errors.

Search helpers validate vector values, `k` in `1..10000`, batch sizes, text query types, metadata filters, and float32 radius limits before sending a request. Vector dimensions must still match the connected database and are checked by the server.

The `distance` helper validates query/vector dimensions and supported metrics; `rerank` validates candidate distances, reranking method, `k`, lambda, and weights before sending a request.

Metadata validation rejects empty keys and the reserved keys `__proto__`, `constructor`, and `prototype` across CRUD, bulk updates, and `importVectors`.

`NBaseError` exposes the HTTP `status` and parsed `payload` (typed as `NBaseErrorPayload`); check `error.payload?.partial` and `error.payload?.vectors_written` before retrying a write that reports a partial result.
The client rejects HTTP redirects so requests carrying an API key are sent only to the configured server URL.

Use `searchMetadata({ category: "books" }, { limit: 100, includeText: true })` for a metadata scan, or pass condition filters such as `[{ key: "title", op: "contains", value: "guide" }]`. `deleteByFilter` accepts the same filter forms and requires at least one condition. The `exists` operator may omit `value`.

Hybrid search accepts a vector, text, or both. For text-only search pass `null` as the vector; for vector-only search pass `null` as the text. Hybrid batch entries use the same combinations.

`patchMany` and `existsMany` follow the server's 100,000 item limit and accept IDs across the full unsigned 64-bit range.
`save()` requires a server configured with a save directory; the other maintenance methods follow the server's administrative API behavior.
`importVectors` validates each record before sending a batch of up to 10,000 records. Use `importNdjson` to send a prebuilt NDJSON string; both methods can use `upsert: true` and optional `threads`.

Start a server with the nbase daemon, for example:

```bash
nbased --host 127.0.0.1 --port 1307 --dim 3
```

See the [REST API reference](https://github.com/N2FlowJS/nbase/blob/main/docs/server.md) for filters and endpoint details.

## Multi-Collection API

```js
const cols = await client.listCollections();
await client.createCollection({ name: "qwen3", dim: 1024, metric: "cosine", cacheSize: 128 });
const info = await client.getCollection("qwen3");

const qwen = client.collection("qwen3");
await qwen.add(1, vec1024, { text: "hello", metadata: { source: "docs" } });
const hits = await qwen.search(vec1024, 5);
await client.deleteCollection("qwen3");
```
