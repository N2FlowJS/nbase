# nbase SDKs

Both SDKs connect to the `nbased` REST server. The Node.js SDK uses the existing npm package name `@n2flowjs/nbase` and replaces its former embedded TypeScript implementation with a client for the current C11 engine.

- [Node.js SDK](nodejs/README.md): `@n2flowjs/nbase`, Node.js 18+, no runtime dependencies.
- [Python SDK](python/README.md): Python 3.8+, standard library only.

## Shared Capabilities

- Vector CRUD and batch helpers, including partial updates with `patch` / `patch_many`.
- Metadata and searchable-text get, set, delete, and batch variants.
- Vector, metadata, similar-by-ID, radius, BM25 text, and hybrid search, including single and batch variants, relationships, and communities.
- Distance and reranking helpers.
- Administration: `save`, `checkpoint`, `compact`, `rebuild`, and query-cache configuration.
- NDJSON export and import.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch`, `maxDistance`, `skipCache`, and `includeMetadata`/`includeVectors`/`includeText`. Both clients validate inputs before sending a request and reject HTTP redirects so API keys are not forwarded to another host.

Vector IDs span the full unsigned 64-bit range: the Node.js client accepts decimal strings or `bigint`, and the Python client accepts integers or decimal strings. See [Node.js & Python SDKs](../docs/sdks.md) for shared behavior, validation rules, and partial-write handling, and the [server API documentation](../docs/server.md) for endpoint behavior and filter formats.
