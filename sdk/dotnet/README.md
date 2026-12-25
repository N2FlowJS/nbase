# nbase .NET SDK

Async .NET client for an nbase `nbased` server. Targets .NET 8 and uses only the
base class library (`HttpClient` and `System.Text.Json`).

```xml
<ItemGroup>
  <ProjectReference Include="sdk/dotnet/NBase/NBase.csproj" />
</ItemGroup>
```

```csharp
using System.Text.Json.Nodes;
using NBase;

using var db = new NBaseClient("http://localhost:1307", apiKey: "secret");

await db.AddAsync(
    1,
    new[] { 0.1f, 0.2f, 0.3f },
    new JsonObject { ["kind"] = "example" },
    "hello world");

var hits = await db.SearchAsync(
    new[] { 0.1f, 0.2f, 0.3f },
    5,
    new SearchOptions { IncludeMetadata = true, IncludeVectors = true });

Console.WriteLine(hits);
```

## Methods

The client covers the same endpoint surface as the Node.js, Python, and Rust
SDKs:

- Vector CRUD and batch helpers: `AddAsync`, `UpsertAsync`, `PatchAsync`, `PatchManyAsync`, `AddManyAsync`, `GetAsync`, `GetManyAsync`, `ExistsAsync`, `ExistsManyAsync`, `DeleteAsync`, `DeleteManyAsync`, `DeleteByFilterAsync`, `CountAsync`.
- `VectorPatch` supports partial updates. `Metadata` merges into the stored object, `ClearMetadata` and `ClearText` send `null` to clear fields, and `ReplaceMetadata` replaces the complete metadata object.
- Metadata and text helpers: `GetMetadataAsync`, `SetMetadataAsync`, `DeleteMetadataAsync`, `GetMetadataManyAsync`, `SetMetadataManyAsync`, `DeleteMetadataManyAsync`, and the equivalent text helpers.
- Search: `SearchAsync`, `SearchMetadataAsync`, `SearchBatchAsync`, `SearchSimilarAsync`, `SearchRadiusAsync`, `SearchRadiusBatchAsync`, `SearchTextAsync`, `SearchTextBatchAsync`, `SearchHybridAsync`, `SearchHybridBatchAsync`, `SearchRelationshipsAsync`, `SearchCommunitiesAsync`.
- `SearchOptions` forwards `Filters`, `Metric`, `Mode`, `EfSearch`, `MaxDistance`, `SkipCache`, `IncludeMetadata`, `IncludeVectors`, `IncludeText`, `Alpha`, `RrfK`, `Rerank`, `RerankingMethod`, `RerankLambda`, `RerankWeights`, and `Threads`. Use `options.Extra["name"] = value` for any other server option.
- `DistanceAsync` and `RerankAsync` helpers.
- Maintenance: `SaveAsync`, `CheckpointAsync`, `CompactAsync`, `RebuildAsync`, `ConfigureCacheAsync`, `SetCacheCapacityAsync`, `ClearCacheAsync`.
- NDJSON: `ExportNdjsonAsync` returns raw text, `ExportVectorsAsync` returns decoded records, `ImportNdjsonAsync` sends raw text, and `ImportVectorsAsync` validates and imports records.

All methods accept an optional `CancellationToken`.

## Validation and IDs

- Vector IDs use `ulong`, covering the full unsigned 64-bit range.
- Metadata is `JsonObject`. Empty keys and the reserved keys `__proto__`, `constructor`, and `prototype` are rejected. Values must be scalar strings, booleans, or numbers, and integers must fit the signed 64-bit range.
- Helpers validate vectors, `k` in `1..10000`, batch sizes, filters, `MaxDistance`, reranking options, and import dimensions before sending a request. Local validation throws `ArgumentException` or `ArgumentOutOfRangeException`; vector dimensions are still checked by the server.

## Errors

HTTP and transport failures throw `NBaseException`:

- `Status` is the HTTP status code, or `null` for transport failures.
- `Payload` contains the parsed error body when available.
- `InnerException` exposes the underlying transport error.

For write failures that occur after some vectors were applied, the payload contains `partial: true` and `vectors_written`.

The default handler sets `AllowAutoRedirect = false`, so redirects do not forward the API key. A custom `HttpMessageHandler` must also disable automatic redirects when API keys are used.

## Tests

The test runner uses a fake `HttpMessageHandler` and needs no external services:

```bash
dotnet run --project sdk/dotnet/NBase.Tests
```

## License

MIT

## Multi-Collection API

```csharp
var cols = await client.ListCollectionsAsync();
await client.CreateCollectionAsync("qwen3", 1024, "cosine", cacheSize: 128);
var info = await client.GetCollectionAsync("qwen3");

var qwen = client.WithCollection("qwen3");
var stats = await qwen.StatsAsync();
var hits = await qwen.SearchAsync(vec1024, 5);
await client.DeleteCollectionAsync("qwen3");
```
