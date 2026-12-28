using System.Net;
using System.Text;
using System.Text.Json.Nodes;
using NBase;

var tests = new (string Name, Func<Task> Run)[]
{
    ("validates inputs locally", ValidatesInputsLocally),
    ("add sends JSON, metadata, and API key", AddSendsJsonAndMetadata),
    ("preserves uint64 IDs and signed metadata", PreservesUint64Ids),
    ("search forwards advanced options", SearchForwardsOptions),
    ("HTTP errors expose status and payload", HttpErrorsExposeStatus),
    ("export and import NDJSON", ExportAndImportNdjson),
    ("patch and metadata helpers serialize bodies", PatchAndMetadataHelpers),
    ("rejects non-success statuses without retrying", RejectsRedirects),
    ("supports multi-collection CRUD and path scoping", MultiCollectionCrudAndScoping),
    ("supports dim=0 table collections and rows API", TableCollectionsAndRowsApi),
};

var failures = 0;
foreach (var test in tests)
{
    try
    {
        await test.Run();
        Console.WriteLine($"PASS {test.Name}");
    }
    catch (Exception error)
    {
        failures++;
        Console.Error.WriteLine($"FAIL {test.Name}: {error.Message}");
    }
}

if (failures > 0)
{
    Console.Error.WriteLine($"{failures} test(s) failed");
    return 1;
}

Console.WriteLine($"{tests.Length} tests passed");
return 0;

static Task ValidatesInputsLocally()
{
    using var client = new NBaseClient("http://127.0.0.1:1", handler: new FakeHandler(_ => throw new InvalidOperationException("validation must not send a request")));

    var emptyVector = ThrowsAsync<ArgumentException>(() => client.SearchAsync(Array.Empty<float>()), "empty vector");
    var nanVector = ThrowsAsync<ArgumentException>(() => client.SearchAsync(new[] { float.NaN }), "NaN vector");
    var smallK = ThrowsAsync<ArgumentOutOfRangeException>(() => client.SearchAsync(new[] { 1f }, 0), "k range");
    var nanDistance = ThrowsAsync<ArgumentException>(() => client.SearchRadiusAsync(new[] { 1f }, float.PositiveInfinity), "max distance");

    var emptyKey = new JsonObject { [""] = JsonValue.Create(1) };
    var emptyKeyResult = ThrowsAsync<ArgumentException>(
        () => client.AddAsync(1, new[] { 1f }, emptyKey),
        "empty metadata key");
    var reserved = new JsonObject { ["__proto__"] = JsonValue.Create(1) };
    var reservedResult = ThrowsAsync<ArgumentException>(
        () => client.AddAsync(1, new[] { 1f }, reserved),
        "reserved metadata key");
    var tooLarge = new JsonObject { ["big"] = JsonValue.Create(ulong.MaxValue) };
    var tooLargeResult = ThrowsAsync<ArgumentOutOfRangeException>(
        () => client.AddAsync(1, new[] { 1f }, tooLarge),
        "metadata integer range");

    var badFilter = JsonNode.Parse("""[{ "key": "tag", "op": "regex", "value": "a" }]""")!;
    var badFilterResult = ThrowsAsync<ArgumentException>(
        () => client.SearchAsync(new[] { 1f }, 5, new SearchOptions { Filters = badFilter }),
        "invalid filter op");
    var badPrefix = JsonNode.Parse("""[{ "key": "tag", "op": "prefix", "value": 1 }]""")!;
    var badPrefixResult = ThrowsAsync<ArgumentException>(
        () => client.SearchAsync(new[] { 1f }, 5, new SearchOptions { Filters = badPrefix }),
        "prefix value type");

    var emptyPatch = ThrowsAsync<ArgumentException>(
        () => client.PatchAsync(new VectorPatch { Id = 1 }),
        "empty patch");
    var replaceWithoutMetadata = ThrowsAsync<ArgumentException>(
        () => client.PatchAsync(new VectorPatch { Id = 1, ReplaceMetadata = true }),
        "replaceMetadata without metadata");
    var dimensionMismatch = ThrowsAsync<ArgumentException>(
        () => client.DistanceAsync(new[] { 1f }, new[] { new[] { 1f, 2f } }),
        "distance dimension");
    var badMetric = ThrowsAsync<ArgumentException>(
        () => client.DistanceAsync(new[] { 1f }, new[] { new[] { 1f } }, "bogus"),
        "metric");
    var badRerank = ThrowsAsync<ArgumentException>(
        () => client.RerankAsync(
            new[] { new RerankCandidate { Id = 1, Distance = 0.5f } },
            new RerankOptions { Method = "bad" }),
        "rerank method");
    var badLambda = ThrowsAsync<ArgumentOutOfRangeException>(
        () => client.RerankAsync(
            new[] { new RerankCandidate { Id = 1, Distance = 0.5f } },
            new RerankOptions { Lambda = 1.5f }),
        "rerank lambda");
    var badLimit = ThrowsAsync<ArgumentOutOfRangeException>(
        () => client.SearchMetadataAsync(options: new MetadataSearchOptions { Limit = 0 }),
        "metadata limit");
    var badImport = ThrowsAsync<ArgumentException>(
        () => client.ImportVectorsAsync(new[]
        {
            new VectorRecord { Id = 1, Vector = new[] { 1f, 2f } },
            new VectorRecord { Id = 2, Vector = new[] { 1f, 2f, 3f } },
        }),
        "import dimension");
    var batchRange = ThrowsAsync<ArgumentOutOfRangeException>(
        () => client.SearchBatchAsync(Array.Empty<IReadOnlyList<float>>()),
        "empty batch");

    return Task.WhenAll(
        emptyVector, nanVector, smallK, nanDistance, emptyKeyResult, reservedResult,
        tooLargeResult, badFilterResult, badPrefixResult, emptyPatch, replaceWithoutMetadata,
        dimensionMismatch, badMetric, badRerank, badLambda, badLimit, badImport, batchRange);
}

static async Task AddSendsJsonAndMetadata()
{
    var handler = new FakeHandler(request =>
    {
        Equal("POST", request.Method, "method");
        Equal("/api/vectors", request.PathAndQuery, "path");
        return (HttpStatusCode.OK, """{"success":true,"id":7}""");
    });
    using var client = new NBaseClient("http://127.0.0.1:3000", "secret-key", handler: handler);
    var metadata = new JsonObject { ["kind"] = JsonValue.Create("demo") };

    var response = await client.AddAsync(7, new[] { 0.25f, -1.5f }, metadata, "hello world");

    Equal(true, response!["success"]!.GetValue<bool>(), "success");
    var request = handler.Requests.Single();
    Equal("Bearer secret-key", request.Headers["Authorization"], "authorization");
    True(request.ContentType!.StartsWith("application/json", StringComparison.Ordinal), "content type");
    var body = JsonNode.Parse(request.Body)!.AsObject();
    Equal(7UL, body["id"]!.GetValue<ulong>(), "id");
    Equal(0.25, body["vector"]![0]!.GetValue<double>(), "vector[0]");
    Equal(-1.5, body["vector"]![1]!.GetValue<double>(), "vector[1]");
    Equal("demo", body["metadata"]!["kind"]!.GetValue<string>(), "metadata");
    Equal("hello world", body["text"]!.GetValue<string>(), "text");
}

static async Task PreservesUint64Ids()
{
    var handler = new FakeHandler(request =>
    {
        Equal("/api/vectors/get", request.PathAndQuery, "path");
        return (
            HttpStatusCode.OK,
            $"{{\"vectors\":[{{\"id\":{ulong.MaxValue},\"vector\":[0.5],\"metadata\":{{\"big\":{long.MaxValue},\"neg\":{long.MinValue},\"small\":7}}}}]}}");
    });
    using var client = new NBaseClient("http://127.0.0.1:3000", handler: handler);

    var response = await client.GetManyAsync(new[] { ulong.MaxValue, 1UL });

    var record = response!["vectors"]![0]!;
    Equal(ulong.MaxValue, record["id"]!.GetValue<ulong>(), "response id");
    Equal(long.MaxValue, record["metadata"]!["big"]!.GetValue<long>(), "max int64");
    Equal(long.MinValue, record["metadata"]!["neg"]!.GetValue<long>(), "min int64");
    Equal(7L, record["metadata"]!["small"]!.GetValue<long>(), "small int");
    var body = JsonNode.Parse(handler.Requests.Single().Body)!.AsObject();
    Equal(ulong.MaxValue, body["ids"]![0]!.GetValue<ulong>(), "request id");
    Equal(true, body["includeVectors"]!.GetValue<bool>(), "include vectors");
}

static async Task SearchForwardsOptions()
{
    var handler = new FakeHandler(request =>
    {
        Equal("POST", request.Method, "method");
        Equal("/api/search", request.PathAndQuery, "path");
        return (HttpStatusCode.OK, """{"results":[]}""");
    });
    using var client = new NBaseClient("http://127.0.0.1:3000", handler: handler);
    var options = new SearchOptions
    {
        Filters = JsonNode.Parse("""{ "category": "books" }"""),
        Metric = "cosine",
        Mode = "exact",
        EfSearch = 64,
        SkipCache = true,
        IncludeMetadata = true,
        IncludeVectors = true,
        IncludeText = true,
        Rerank = true,
        RerankingMethod = "diversity",
        RerankLambda = 0.4f,
    };
    options.Extra["kNeighbors"] = JsonValue.Create(2);

    await client.SearchAsync(new[] { 0.5f, 0.5f }, 3, options);

    var body = JsonNode.Parse(handler.Requests.Single().Body)!.AsObject();
    Equal("books", body["filters"]!["category"]!.GetValue<string>(), "filters");
    Equal("cosine", body["metric"]!.GetValue<string>(), "metric");
    Equal("exact", body["mode"]!.GetValue<string>(), "mode");
    Equal(64, body["efSearch"]!.GetValue<int>(), "efSearch");
    Equal(true, body["skipCache"]!.GetValue<bool>(), "skipCache");
    Equal(true, body["includeMetadata"]!.GetValue<bool>(), "includeMetadata");
    Equal(true, body["includeVectors"]!.GetValue<bool>(), "includeVectors");
    Equal(true, body["includeText"]!.GetValue<bool>(), "includeText");
    Equal(true, body["rerank"]!.GetValue<bool>(), "rerank");
    Equal("diversity", body["rerankingMethod"]!.GetValue<string>(), "rerankingMethod");
    Equal(0.4, body["rerankLambda"]!.GetValue<double>(), "rerankLambda");
    Equal(2, body["kNeighbors"]!.GetValue<int>(), "extra");
    Equal(3, body["k"]!.GetValue<int>(), "k");
}

static async Task HttpErrorsExposeStatus()
{
    var handler = new FakeHandler(_ => (
        HttpStatusCode.NotFound,
        """{"error":"vector not found","partial":true}"""));
    using var client = new NBaseClient("http://127.0.0.1:3000", handler: handler);

    var error = await ThrowsAsync<NBaseException>(() => client.GetAsync(9), "404");

    Equal(404, error.Status, "status");
    Equal("vector not found", error.Message, "message");
    Equal(true, error.Payload!["partial"]!.GetValue<bool>(), "payload");
}

static async Task ExportAndImportNdjson()
{
    var handler = new FakeHandler(request => request.PathAndQuery switch
    {
        "/api/vectors/export" => (
            HttpStatusCode.OK,
            $"{{\"id\":{ulong.MaxValue},\"vector\":[1.0],\"text\":\"first\"}}\n{{\"id\":2,\"vector\":[0.5]}}"),
        "/api/vectors/import?upsert=true&threads=2" => (
            HttpStatusCode.OK,
            """{"success":true,"imported":2}"""),
        var path => throw new InvalidOperationException($"unexpected path {path}"),
    });
    using var client = new NBaseClient("http://127.0.0.1:3000", handler: handler);

    var raw = await client.ExportNdjsonAsync();
    True(raw.Contains(ulong.MaxValue.ToString(), StringComparison.Ordinal), "raw export id");

    var records = await client.ExportVectorsAsync();
    Equal(2, records.Count, "decoded records");
    Equal(ulong.MaxValue, records[0]["id"]!.GetValue<ulong>(), "decoded id");
    Equal("first", records[0]["text"]!.GetValue<string>(), "decoded text");

    var result = await client.ImportVectorsAsync(
        new[]
        {
            new VectorRecord { Id = 1, Vector = new[] { 0.1f, 0.2f }, Text = "first" },
            new VectorRecord { Id = ulong.MaxValue, Vector = new[] { 0.3f, 0.4f } },
        },
        upsert: true,
        threads: 2);

    Equal(2UL, result!["imported"]!.GetValue<ulong>(), "imported");
    var import = handler.Requests.Single(request => request.PathAndQuery.StartsWith("/api/vectors/import", StringComparison.Ordinal));
    True(import.ContentType!.StartsWith("application/x-ndjson", StringComparison.Ordinal), "import content type");
    var lines = import.Body.Split('\n');
    Equal(2, lines.Length, "import line count");
    var first = JsonNode.Parse(lines[0])!.AsObject();
    Equal(1UL, first["id"]!.GetValue<ulong>(), "first id");
    Equal("first", first["text"]!.GetValue<string>(), "first text");
    var second = JsonNode.Parse(lines[1])!.AsObject();
    Equal(ulong.MaxValue, second["id"]!.GetValue<ulong>(), "second id");
}

static async Task PatchAndMetadataHelpers()
{
    var handler = new FakeHandler(_ => (HttpStatusCode.OK, """{"success":true}"""));
    using var client = new NBaseClient("http://127.0.0.1:3000", handler: handler);

    await client.PatchAsync(new VectorPatch { Id = 5, ClearMetadata = true, ClearText = true });
    var metadata = new JsonObject { ["category"] = JsonValue.Create("books") };
    await client.SetMetadataAsync(5, metadata, update: true);
    await client.SetTextAsync(5, "hello");
    await client.SetTextManyAsync(new[] { new TextItem { Id = 5, Text = "updated" } });

    Equal(4, handler.Requests.Count, "request count");
    var patch = handler.Requests[0];
    Equal("PATCH", patch.Method, "patch method");
    Equal("/api/vectors/patch", patch.PathAndQuery, "patch path");
    var patchBody = JsonNode.Parse(patch.Body)!.AsObject();
    Equal(5UL, patchBody["items"]![0]!["id"]!.GetValue<ulong>(), "patch id");
    True(patchBody["items"]![0]!["metadata"] is null, "cleared metadata");
    True(patch.Body.Contains("\"metadata\":null", StringComparison.Ordinal), "cleared metadata is serialized");
    True(patch.Body.Contains("\"text\":null", StringComparison.Ordinal), "cleared text is serialized");

    var metadataRequest = handler.Requests[1];
    Equal("PATCH", metadataRequest.Method, "metadata method");
    Equal("/api/vectors/metadata", metadataRequest.PathAndQuery, "metadata path");
    var metadataBody = JsonNode.Parse(metadataRequest.Body)!.AsObject();
    Equal("books", metadataBody["items"]![0]!["metadata"]!["category"]!.GetValue<string>(), "metadata body");

    Equal("/api/vectors/text", handler.Requests[2].PathAndQuery, "text path");
    Equal("/api/vectors/text", handler.Requests[3].PathAndQuery, "text many path");
    var textBody = JsonNode.Parse(handler.Requests[3].Body)!.AsObject();
    Equal("updated", textBody["items"]![0]!["text"]!.GetValue<string>(), "text many body");
}

static async Task RejectsRedirects()
{
    var handler = new FakeHandler(_ => (
        HttpStatusCode.Found,
        """{"error":"redirect refused"}"""));
    using var client = new NBaseClient("http://127.0.0.1:3000", "secret", handler: handler);

    var error = await ThrowsAsync<NBaseException>(() => client.HealthAsync(), "redirect");

    Equal(302, error.Status, "status");
    Equal(1, handler.Requests.Count, "no retry");
}

static void Equal<T>(T expected, T actual, string context)
{
    if (!EqualityComparer<T>.Default.Equals(expected, actual))
    {
        throw new Exception($"{context}: expected {expected}, got {actual}");
    }
}

static void True(bool condition, string context)
{
    if (!condition)
    {
        throw new Exception(context);
    }
}

static async Task<T> ThrowsAsync<T>(Func<Task> action, string context) where T : Exception
{
    try
    {
        await action();
    }
    catch (T error)
    {
        return error;
    }
    catch (Exception error)
    {
        throw new Exception($"{context}: expected {typeof(T).Name}, got {error.GetType().Name}: {error.Message}");
    }
    throw new Exception($"{context}: expected {typeof(T).Name}, no exception was thrown");
}

static async Task MultiCollectionCrudAndScoping()
{
    var handler = new FakeHandler(_ => (HttpStatusCode.OK, "{\"success\":true}"));
    using var client = new NBaseClient("http://127.0.0.1:1307", "secret", handler: handler);
    await client.ListCollectionsAsync();
    await client.CreateCollectionAsync("qwen3", 1024, "cosine", 128);
    await client.GetCollectionAsync("qwen3");
    await client.DeleteCollectionAsync("qwen3");

    var scoped = client.WithCollection("qwen3");
    await scoped.StatsAsync();
    await scoped.SearchAsync(new[] { 1.0f, 0.0f }, 3);
    await scoped.HealthAsync();
    await scoped.ListCollectionsAsync();

    var actual = handler.Requests.Select(r => $"{r.Method} {r.PathAndQuery}").ToArray();
    var expected = new[]
    {
        "GET /api/collections",
        "POST /api/collections",
        "GET /api/collections/qwen3",
        "DELETE /api/collections/qwen3",
        "GET /api/collections/qwen3/stats",
        "POST /api/collections/qwen3/search",
        "GET /health",
        "GET /api/collections",
    };
    if (!actual.SequenceEqual(expected))
    {
        throw new InvalidOperationException($"Unexpected paths: {string.Join(", ", actual)}");
    }

    static void ExpectThrows<T>(Action fn) where T : Exception
    {
        try { fn(); }
        catch (T) { return; }
        throw new InvalidOperationException($"Expected {typeof(T).Name}");
    }
    ExpectThrows<ArgumentException>(() => client.WithCollection("../bad"));
    ExpectThrows<ArgumentException>(() => client.CreateCollectionAsync("bad name", 4));
    ExpectThrows<ArgumentException>(() => client.CreateCollectionAsync("ok", 4, "invalid_metric"));
    ExpectThrows<ArgumentOutOfRangeException>(() => client.CreateCollectionAsync("ok", 4, "cosine", -1));
    ExpectThrows<ArgumentException>(() => client.DeleteCollectionAsync("default"));

    var existing = new HashSet<string>(StringComparer.Ordinal) { "qwen3" };
    var existsHandler = new FakeHandler(req =>
    {
        if (req.Method == "GET" && req.PathAndQuery.StartsWith("/api/collections/", StringComparison.Ordinal))
        {
            var name = Uri.UnescapeDataString(req.PathAndQuery["/api/collections/".Length..]);
            return existing.Contains(name)
                ? (HttpStatusCode.OK, $"{{\"name\":\"{name}\",\"dim\":128}}")
                : (HttpStatusCode.NotFound, "{\"error\":\"not found\"}");
        }
        if (req.Method == "POST" && req.PathAndQuery == "/api/collections")
        {
            existing.Add("new_col");
            return (HttpStatusCode.Created, "{\"name\":\"new_col\",\"dim\":64}");
        }
        return (HttpStatusCode.OK, "{\"success\":true}");
    });
    using var c2 = new NBaseClient("http://127.0.0.1:1307", "secret", handler: existsHandler);
    if (!await c2.CollectionExistsAsync("qwen3")) throw new InvalidOperationException("Expected qwen3 to exist");
    if (await c2.CollectionExistsAsync("new_col")) throw new InvalidOperationException("Expected new_col missing");
    var created = await c2.EnsureCollectionAsync("new_col", 64, "cosine");
    var fetched = await c2.EnsureCollectionAsync("new_col", 64, "cosine");
    if (created?["name"]?.GetValue<string>() != "new_col" || fetched?["name"]?.GetValue<string>() != "new_col")
        throw new InvalidOperationException("EnsureCollectionAsync mismatch");
    if (existsHandler.Requests.Count(r => r.Method == "POST") != 1)
        throw new InvalidOperationException("EnsureCollectionAsync should POST once");
}

static async Task TableCollectionsAndRowsApi()
{
    var handler = new FakeHandler(req =>
    {
        if (req.Method == "GET" && req.PathAndQuery == "/api/collections/sessions")
        {
            return (HttpStatusCode.NotFound, "{\"error\":\"not found\"}");
        }
        if (req.Method == "POST" && req.PathAndQuery == "/api/collections")
        {
            return (HttpStatusCode.Created, "{\"success\":true,\"kind\":\"table\",\"dim\":0}");
        }
        return (HttpStatusCode.OK, "{\"success\":true}");
    });
    using var client = new NBaseClient("http://127.0.0.1:1307", "secret", handler: handler);

    await client.CreateTableAsync("sessions");
    var ensured = await client.EnsureTableAsync("sessions");
    if (ensured?["kind"]?.GetValue<string>() != "table")
        throw new InvalidOperationException("EnsureTableAsync mismatch");

    var tbl = client.WithCollection("sessions");
    await tbl.UpsertRowAsync(
        "user:a/b?c",
        new JsonObject { ["user"] = "alice" },
        new UpsertRowOptions
        {
            TtlSec = 60,
            IfAbsent = false,
            IfMatch = new RowIfMatch { Key = "tier", Value = JsonValue.Create("pro")! },
            AtomicInc = new JsonObject { ["visits"] = 1 },
            ReplaceAll = false,
        });
    await tbl.GetRowAsync("user:a/b?c");
    await tbl.ListRowsAsync(new ListRowsOptions { Limit = 10, Offset = 2, SortBy = "visits", SortDesc = true });
    await tbl.QueryRowsAsync(new QueryRowsOptions
    {
        Filter = new JsonArray(new JsonObject { ["key"] = "user", ["op"] = "eq", ["value"] = "alice" }),
        SortBy = "visits",
        SortDesc = false,
        Limit = 5,
        Offset = 1,
    });
    await tbl.SweepExpiredAsync();
    await tbl.DeleteRowAsync("user:a/b?c");

    var routes = handler.Requests.Select(r => $"{r.Method} {r.PathAndQuery}").ToArray();
    var expected = new[]
    {
        "POST /api/collections",
        "GET /api/collections/sessions",
        "POST /api/collections",
        "POST /api/collections/sessions/rows/upsert",
        "GET /api/collections/sessions/rows/user%3Aa%2Fb%3Fc",
        "GET /api/collections/sessions/rows?limit=10&offset=2&sort_by=visits&sort_desc=true",
        "POST /api/collections/sessions/rows/query",
        "POST /api/collections/sessions/admin/sweep",
        "DELETE /api/collections/sessions/rows/user%3Aa%2Fb%3Fc",
    };
    if (!routes.SequenceEqual(expected))
        throw new InvalidOperationException($"Unexpected routes: {string.Join(", ", routes)}");

    var createBody = JsonNode.Parse(handler.Requests[0].Body)!.AsObject();
    if (createBody["dim"]!.GetValue<int>() != 0 || createBody["kind"]!.GetValue<string>() != "table" || createBody.ContainsKey("metric"))
        throw new InvalidOperationException("Unexpected create_table payload");

    var upsertBody = JsonNode.Parse(handler.Requests[3].Body)!.AsObject();
    if (upsertBody["pk"]!.GetValue<string>() != "user:a/b?c" ||
        upsertBody["ttl_sec"]!.GetValue<long>() != 60 ||
        upsertBody["atomic_inc"]!["visits"]!.GetValue<int>() != 1)
        throw new InvalidOperationException("Unexpected upsert_row payload");

    static async Task ExpectThrowsAsync<T>(Func<Task> fn) where T : Exception
    {
        try { await fn(); }
        catch (T) { return; }
        throw new InvalidOperationException($"Expected {typeof(T).Name}");
    }

    await ExpectThrowsAsync<InvalidOperationException>(() => client.UpsertRowAsync("k"));
    await ExpectThrowsAsync<InvalidOperationException>(() => client.WithCollection("default").GetRowAsync("k"));
    await ExpectThrowsAsync<ArgumentException>(() => tbl.GetRowAsync(""));
    await ExpectThrowsAsync<ArgumentException>(() => tbl.GetRowAsync(new string('a', 256)));
    await ExpectThrowsAsync<ArgumentException>(() => tbl.GetRowAsync("bad\npk"));
    await ExpectThrowsAsync<ArgumentOutOfRangeException>(() => tbl.UpsertRowAsync("u", null, new UpsertRowOptions { TtlSec = -2 }));
    await ExpectThrowsAsync<ArgumentException>(() => tbl.UpsertRowAsync("u", null, new UpsertRowOptions { AtomicInc = new JsonObject { ["bad"] = true } }));
    await ExpectThrowsAsync<ArgumentOutOfRangeException>(() => tbl.ListRowsAsync(new ListRowsOptions { Limit = 1001 }));
    await ExpectThrowsAsync<ArgumentOutOfRangeException>(() => client.CreateCollectionWithKindAsync("bad_tbl", 4, "table"));
    await ExpectThrowsAsync<ArgumentException>(() => client.CreateCollectionWithKindAsync("bad_kind", 4, "graph"));
}

internal sealed record CapturedRequest(
    string Method,
    string PathAndQuery,
    IReadOnlyDictionary<string, string> Headers,
    string? ContentType,
    string Body);

internal sealed class FakeHandler : HttpMessageHandler
{
    private readonly Func<CapturedRequest, (HttpStatusCode Status, string Body)> _responder;
    private readonly List<CapturedRequest> _requests = new();

    public FakeHandler(Func<CapturedRequest, (HttpStatusCode Status, string Body)> responder)
    {
        _responder = responder;
    }

    public IReadOnlyList<CapturedRequest> Requests => _requests;

    protected override async Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request,
        CancellationToken cancellationToken)
    {
        var body = request.Content is null
            ? string.Empty
            : await request.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
        var headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var header in request.Headers)
        {
            headers[header.Key] = string.Join(",", header.Value);
        }
        var captured = new CapturedRequest(
            request.Method.Method,
            request.RequestUri!.PathAndQuery,
            headers,
            request.Content?.Headers.ContentType?.ToString(),
            body);
        _requests.Add(captured);
        var (status, responseBody) = _responder(captured);
        return new HttpResponseMessage(status)
        {
            Content = new StringContent(responseBody, Encoding.UTF8, "application/json"),
        };
    }
}
