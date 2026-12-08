# nbase SDKs

The `sdk/` directory contains HTTP clients for the `nbased` REST API. All four clients cover the same endpoint surface; the language-specific READMEs document every method and option.

- [Node.js SDK](nodejs/README.md): `@n2flowjs/nbase`, Node.js 18+, no runtime dependencies.
- [Python SDK](python/README.md): `nbase`, Python 3.8+, standard library only.
- [Rust SDK](rust/README.md): `nbase`, Rust 1.88+, blocking client backed by `ureq` and `serde_json`.
- [.NET SDK](dotnet/README.md): `NBase`, .NET 8+, async client using `HttpClient` and `System.Text.Json`.

## Shared Capabilities

- Vector CRUD and batch helpers, including partial updates with `patch` / `patch_many`.
- Metadata and searchable-text get, set, delete, and batch variants.
- Vector, metadata, similar-by-ID, radius, BM25 text, and hybrid search, including single and batch variants, relationships, and communities.
- Distance and reranking helpers.
- Administration: `save`, `checkpoint`, `compact`, `rebuild`, and query-cache configuration.
- NDJSON export and import.

Search options are forwarded to the server, including `filters`, `metric`, `mode`, `efSearch`, `maxDistance`, `skipCache`, and `includeMetadata`/`includeVectors`/`includeText`. All clients validate inputs before sending a request and reject HTTP redirects so API keys are not forwarded to another host.

Vector IDs span the full unsigned 64-bit range: the Node.js client accepts decimal strings or `bigint`, the Python client accepts integers or decimal strings, Rust uses `u64`, and .NET uses `ulong`. See [Node.js, Python, Rust & .NET SDKs](../docs/sdks.md) for shared behavior, validation rules, and partial-write handling, and the [server API documentation](../docs/server.md) for endpoint behavior and filter formats.
