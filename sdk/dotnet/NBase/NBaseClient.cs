using System.Globalization;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace NBase;

/// <summary>
/// Async client for an nbase <c>nbased</c> server.
/// </summary>
/// <remarks>
/// The default handler rejects HTTP redirects so an API key is never forwarded
/// to another host. Pass a custom <see cref="HttpMessageHandler"/> to change
/// transport behavior; it must also disable automatic redirects if API keys are
/// used.
/// </remarks>
public sealed class NBaseClient : IDisposable
{
    private readonly HttpClient _http;
    private readonly string _baseUrl;
    private readonly string? _apiKey;
    private readonly string? _collection;

    public NBaseClient(
        string url = "http://127.0.0.1:3000",
        string? apiKey = null,
        TimeSpan? timeout = null,
        HttpMessageHandler? handler = null,
        string? collection = null)
    {
        _baseUrl = url.TrimEnd('/');
        _apiKey = apiKey;
        _collection = string.IsNullOrEmpty(collection) || collection == "default" ? null : collection;
        handler ??= new HttpClientHandler { AllowAutoRedirect = false };
        _http = new HttpClient(handler);
        _http.Timeout = timeout ?? TimeSpan.FromSeconds(30);
    }

    private NBaseClient(HttpClient http, string baseUrl, string? apiKey, string? collection)
    {
        _http = http;
        _baseUrl = baseUrl;
        _apiKey = apiKey;
        _collection = string.IsNullOrEmpty(collection) || collection == "default" ? null : collection;
    }

    private static readonly HashSet<string> ValidMetrics = new(StringComparer.Ordinal)
    {
        "euclidean", "squared_euclidean", "cosine", "inner_product", "dot", "manhattan", "chebyshev", "hamming",
    };

    private static void ValidateCollectionName(string name)
    {
        if (string.IsNullOrEmpty(name) || name.Length > 64)
        {
            throw new ArgumentException("Collection name must match [A-Za-z0-9_-]{1,64}.", nameof(name));
        }
        foreach (char c in name)
        {
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!ok)
            {
                throw new ArgumentException("Collection name must match [A-Za-z0-9_-]{1,64}.", nameof(name));
            }
        }
    }

    /// <summary>Return a client view scoped to the given collection name.</summary>
    public NBaseClient WithCollection(string name)
    {
        ValidateCollectionName(name);
        return new NBaseClient(_http, _baseUrl, _apiKey, name);
    }

    private string ScopePath(string path)
    {
        if (_collection is null)
        {
            return path;
        }
        var enc = Uri.EscapeDataString(_collection);
        if (path == "/stats" || path.StartsWith("/stats?", StringComparison.Ordinal))
        {
            return $"/api/collections/{enc}/{path[1..]}";
        }
        if (path.StartsWith("/api/", StringComparison.Ordinal) &&
            !path.StartsWith("/api/collections", StringComparison.Ordinal) &&
            !path.StartsWith("/api/admin/update", StringComparison.Ordinal))
        {
            return $"/api/collections/{enc}/{path[5..]}";
        }
        return path;
    }

    /// <summary>Base URL without a trailing slash.</summary>
    public string BaseUrl => _baseUrl;

    /// <inheritdoc />
    public void Dispose() => _http.Dispose();

    // -- transport ---------------------------------------------------------

    private async Task<string> SendCoreAsync(
        HttpMethod method,
        string path,
        HttpContent? content,
        string accept,
        CancellationToken cancellationToken)
    {
        using var request = new HttpRequestMessage(method, _baseUrl + ScopePath(path));
        request.Headers.Accept.ParseAdd(accept);
        if (_apiKey is not null)
        {
            request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _apiKey);
        }
        request.Content = content;

        HttpResponseMessage response;
        try
        {
            response = await _http
                .SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellationToken)
                .ConfigureAwait(false);
        }
        catch (Exception error) when (
            error is HttpRequestException ||
            (error is TaskCanceledException && !cancellationToken.IsCancellationRequested))
        {
            throw new NBaseException(error.Message, null, null, error);
        }

        using (response)
        {
            var raw = await response.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            if (!response.IsSuccessStatusCode)
            {
                JsonNode? payload = null;
                if (raw.Length > 0)
                {
                    try
                    {
                        payload = JsonNode.Parse(raw);
                    }
                    catch (JsonException)
                    {
                        payload = JsonValue.Create(raw);
                    }
                }
                var message = ErrorMessage(payload) ?? $"HTTP {(int)response.StatusCode}";
                throw new NBaseException(message, (int)response.StatusCode, payload);
            }
            return raw;
        }
    }

    private async Task<JsonNode?> SendJsonAsync(
        HttpMethod method,
        string path,
        JsonNode? body,
        CancellationToken cancellationToken)
    {
        var content = body is null
            ? null
            : new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
        var raw = await SendCoreAsync(method, path, content, "application/json", cancellationToken)
            .ConfigureAwait(false);
        return ParseJson(raw);
    }

    private Task<string> SendTextAsync(
        HttpMethod method,
        string path,
        JsonNode? body,
        CancellationToken cancellationToken)
    {
        var content = body is null
            ? null
            : new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
        return SendCoreAsync(
            method,
            path,
            content,
            "application/x-ndjson, text/plain",
            cancellationToken);
    }

    private Task<string> SendNdjsonAsync(
        string path,
        string ndjson,
        CancellationToken cancellationToken)
    {
        var content = new StringContent(ndjson, Encoding.UTF8, "application/x-ndjson");
        return SendCoreAsync(HttpMethod.Post, path, content, "application/json", cancellationToken);
    }

    private static JsonNode? ParseJson(string raw)
    {
        if (raw.Length == 0)
        {
            return null;
        }
        try
        {
            return JsonNode.Parse(raw);
        }
        catch (JsonException error)
        {
            throw new NBaseException("Server returned invalid JSON", null, null, error);
        }
    }

    private static string? ErrorMessage(JsonNode? payload)
    {
        if (payload is not JsonObject body)
        {
            return null;
        }
        foreach (var key in new[] { "error", "message" })
        {
            if (body[key] is JsonValue value && value.TryGetValue<string>(out var message))
            {
                return message;
            }
        }
        return null;
    }

    // -- helpers -----------------------------------------------------------

    private static JsonArray FloatArray(IEnumerable<float> values) =>
        new(values.Select(value => (JsonNode?)JsonValue.Create(value)).ToArray());

    private static JsonArray UlongArray(IEnumerable<ulong> values) =>
        new(values.Select(value => (JsonNode?)JsonValue.Create(value)).ToArray());

    private static JsonArray StringArray(IEnumerable<string> values) =>
        new(values.Select(value => (JsonNode?)JsonValue.Create(value)).ToArray());

    private static string Id(ulong id) => id.ToString(CultureInfo.InvariantCulture);

    private static void AddFields(JsonObject body, JsonObject? metadata, string? text)
    {
        if (metadata is not null)
        {
            Validation.ValidateMetadata(metadata, "metadata");
            body["metadata"] = metadata.DeepClone();
        }
        if (text is not null)
        {
            body["text"] = JsonValue.Create(text);
        }
    }

    private static JsonObject SearchBody(SearchOptions? options) => options?.ToJson() ?? new JsonObject();

    private static JsonObject PatchItem(VectorPatch patch)
    {
        if (patch.Vector is null && patch.Metadata is null && patch.Text is null &&
            !patch.ClearMetadata && !patch.ClearText)
        {
            throw new ArgumentException(
                "Provide at least one of Vector, Metadata, Text, ClearMetadata, or ClearText.",
                nameof(patch));
        }
        if (patch.ClearMetadata && patch.Metadata is not null)
        {
            throw new ArgumentException("Metadata and ClearMetadata cannot be combined.", nameof(patch));
        }
        if (patch.ClearText && patch.Text is not null)
        {
            throw new ArgumentException("Text and ClearText cannot be combined.", nameof(patch));
        }
        if (patch.ReplaceMetadata && patch.Metadata is null)
        {
            throw new ArgumentException("ReplaceMetadata requires Metadata.", nameof(patch));
        }

        var item = new JsonObject { ["id"] = JsonValue.Create(patch.Id) };
        if (patch.Vector is not null)
        {
            Validation.ValidateVector(patch.Vector, "vector");
            item["vector"] = FloatArray(patch.Vector);
        }
        if (patch.ClearMetadata)
        {
            item["metadata"] = null;
        }
        else if (patch.Metadata is not null)
        {
            Validation.ValidateMetadata(patch.Metadata, "metadata");
            item["metadata"] = patch.Metadata.DeepClone();
        }
        if (patch.ClearText)
        {
            item["text"] = null;
        }
        else if (patch.Text is not null)
        {
            item["text"] = JsonValue.Create(patch.Text);
        }
        if (patch.ReplaceMetadata)
        {
            item["replaceMetadata"] = JsonValue.Create(true);
        }
        return item;
    }

    private static ulong? UlongValue(JsonNode? node)
    {
        if (node is JsonValue value)
        {
            if (value.TryGetValue<ulong>(out var unsigned))
            {
                return unsigned;
            }
            if (value.TryGetValue<long>(out var signed) && signed >= 0)
            {
                return (ulong)signed;
            }
        }
        return null;
    }

    // -- health ------------------------------------------------------------

    public Task<JsonNode?> HealthAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, "/health", null, cancellationToken);

    public Task<JsonNode?> StatsAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, "/stats", null, cancellationToken);

    // -- vector CRUD -------------------------------------------------------

    public Task<JsonNode?> AddAsync(
        ulong id,
        IReadOnlyList<float> vector,
        JsonObject? metadata = null,
        string? text = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateVector(vector, nameof(vector));
        var body = new JsonObject
        {
            ["id"] = JsonValue.Create(id),
            ["vector"] = FloatArray(vector),
        };
        AddFields(body, metadata, text);
        return SendJsonAsync(HttpMethod.Post, "/api/vectors", body, cancellationToken);
    }

    public Task<JsonNode?> UpsertAsync(
        ulong id,
        IReadOnlyList<float> vector,
        JsonObject? metadata = null,
        string? text = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateVector(vector, nameof(vector));
        var body = new JsonObject
        {
            ["id"] = JsonValue.Create(id),
            ["vector"] = FloatArray(vector),
        };
        AddFields(body, metadata, text);
        return SendJsonAsync(HttpMethod.Post, "/api/vectors/upsert", body, cancellationToken);
    }

    public Task<JsonNode?> PatchAsync(VectorPatch patch, CancellationToken cancellationToken = default)
    {
        var body = new JsonObject { ["items"] = new JsonArray(PatchItem(patch)) };
        return SendJsonAsync(HttpMethod.Patch, "/api/vectors/patch", body, cancellationToken);
    }

    public Task<JsonNode?> PatchManyAsync(
        IEnumerable<VectorPatch> patches,
        CancellationToken cancellationToken = default)
    {
        var items = patches.ToList();
        Validation.ValidateBatch(items.Count, "patches", 100_000);
        var body = new JsonObject
        {
            ["items"] = new JsonArray(items.Select(PatchItem).ToArray()),
        };
        return SendJsonAsync(HttpMethod.Patch, "/api/vectors/patch", body, cancellationToken);
    }

    public Task<JsonNode?> AddManyAsync(
        IEnumerable<VectorRecord> records,
        bool upsert = false,
        int? threads = null,
        CancellationToken cancellationToken = default)
    {
        var items = records.ToList();
        Validation.ValidateBatch(items.Count, nameof(records), 100_000);
        Validation.ValidateThreads(threads);
        int? dimension = null;
        var encoded = new JsonArray();
        for (var index = 0; index < items.Count; index++)
        {
            var record = items[index];
            Validation.ValidateVector(record.Vector, $"records[{index}].Vector");
            if (dimension is not null && record.Vector.Length != dimension)
            {
                throw new ArgumentException($"records[{index}] has a different vector dimension.", nameof(records));
            }
            dimension ??= record.Vector.Length;
            var item = new JsonObject
            {
                ["id"] = JsonValue.Create(record.Id),
                ["vector"] = FloatArray(record.Vector),
            };
            if (record.Metadata is not null)
            {
                Validation.ValidateMetadata(record.Metadata, $"records[{index}].Metadata");
                item["metadata"] = record.Metadata.DeepClone();
            }
            if (record.Text is not null)
            {
                item["text"] = JsonValue.Create(record.Text);
            }
            encoded.Add(item);
        }
        var body = new JsonObject { ["vectors"] = encoded };
        if (threads is not null)
        {
            body["threads"] = JsonValue.Create(threads.Value);
        }
        return SendJsonAsync(
            HttpMethod.Post,
            upsert ? "/api/vectors/upsert" : "/api/vectors",
            body,
            cancellationToken);
    }

    public Task<JsonNode?> GetAsync(
        ulong id,
        bool includeVector = true,
        bool includeMetadata = true,
        bool includeText = false,
        CancellationToken cancellationToken = default)
    {
        var path = $"/api/vectors/{Id(id)}?includeVector={Lower(includeVector)}" +
                   $"&includeMetadata={Lower(includeMetadata)}&includeText={Lower(includeText)}";
        return SendJsonAsync(HttpMethod.Get, path, null, cancellationToken);
    }

    public Task<JsonNode?> GetManyAsync(
        IEnumerable<ulong> ids,
        bool includeVectors = true,
        bool includeMetadata = true,
        bool includeText = false,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        Validation.ValidateBatch(values.Count, nameof(ids), 100_000);
        var body = new JsonObject
        {
            ["ids"] = UlongArray(values),
            ["includeVectors"] = JsonValue.Create(includeVectors),
            ["includeMetadata"] = JsonValue.Create(includeMetadata),
            ["includeText"] = JsonValue.Create(includeText),
        };
        return SendJsonAsync(HttpMethod.Post, "/api/vectors/get", body, cancellationToken);
    }

    public Task<JsonNode?> ExistsAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, $"/api/vectors/{Id(id)}/exists", null, cancellationToken);

    public Task<JsonNode?> ExistsManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "ExistsManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/exists",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    public Task<JsonNode?> DeleteAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Delete, $"/api/vectors/{Id(id)}", null, cancellationToken);

    public Task<JsonNode?> DeleteManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "DeleteManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/delete",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    public Task<JsonNode?> DeleteByFilterAsync(
        JsonNode filters,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateFilter(filters, "filters", allowEmpty: false);
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/delete",
            new JsonObject { ["filters"] = filters.DeepClone() },
            cancellationToken);
    }

    public Task<JsonNode?> CountAsync(
        JsonNode? filters = null,
        CancellationToken cancellationToken = default)
    {
        if (filters is null)
        {
            return SendJsonAsync(HttpMethod.Get, "/api/vectors/count", null, cancellationToken);
        }
        Validation.ValidateFilter(filters, "filters", allowEmpty: true);
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/count",
            new JsonObject { ["filters"] = filters.DeepClone() },
            cancellationToken);
    }

    // -- search ------------------------------------------------------------

    public Task<JsonNode?> SearchAsync(
        IReadOnlyList<float> query,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateVector(query, nameof(query));
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        body["query"] = FloatArray(query);
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search", body, cancellationToken);
    }

    public Task<JsonNode?> SearchMetadataAsync(
        JsonNode? filters = null,
        MetadataSearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        options ??= new MetadataSearchOptions();
        if (options.Limit is < 1 or > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(options), "Limit must be an integer in 1..10000.");
        }
        filters ??= new JsonObject();
        Validation.ValidateFilter(filters, "filters", allowEmpty: true);
        var body = new JsonObject
        {
            ["filters"] = filters.DeepClone(),
            ["offset"] = JsonValue.Create(options.Offset),
            ["limit"] = JsonValue.Create(options.Limit),
            ["includeVectors"] = JsonValue.Create(options.IncludeVectors),
            ["includeMetadata"] = JsonValue.Create(options.IncludeMetadata),
            ["includeText"] = JsonValue.Create(options.IncludeText),
        };
        return SendJsonAsync(HttpMethod.Post, "/api/search/metadata", body, cancellationToken);
    }

    public Task<JsonNode?> SearchBatchAsync(
        IEnumerable<IReadOnlyList<float>> queries,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = queries.ToList();
        Validation.ValidateBatch(values.Count, nameof(queries), 10_000);
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            Validation.ValidateVector(values[index], $"queries[{index}]");
            encoded.Add(FloatArray(values[index]));
        }
        var body = SearchBody(options);
        body["queries"] = encoded;
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/batch", body, cancellationToken);
    }

    public Task<JsonNode?> SearchSimilarAsync(
        IEnumerable<ulong> ids,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count is < 1 or > 1_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "SearchSimilarAsync requires 1 to 1,000 vector IDs.");
        }
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        body["ids"] = UlongArray(values);
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/similar", body, cancellationToken);
    }

    public Task<JsonNode?> SearchRadiusAsync(
        IReadOnlyList<float> query,
        float maxDistance,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateVector(query, nameof(query));
        Validation.ValidateMaxDistance(maxDistance, nameof(maxDistance));
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        body["query"] = FloatArray(query);
        body["maxDistance"] = JsonValue.Create(maxDistance);
        return SendJsonAsync(HttpMethod.Post, "/api/search/radius", body, cancellationToken);
    }

    public Task<JsonNode?> SearchRadiusBatchAsync(
        IEnumerable<IReadOnlyList<float>> queries,
        float maxDistance,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = queries.ToList();
        Validation.ValidateBatch(values.Count, nameof(queries), 10_000);
        Validation.ValidateMaxDistance(maxDistance, nameof(maxDistance));
        Validation.ValidateSearchOptions(options);
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            Validation.ValidateVector(values[index], $"queries[{index}]");
            encoded.Add(FloatArray(values[index]));
        }
        var body = SearchBody(options);
        body["queries"] = encoded;
        body["maxDistance"] = JsonValue.Create(maxDistance);
        return SendJsonAsync(HttpMethod.Post, "/api/search/radius/batch", body, cancellationToken);
    }

    public Task<JsonNode?> SearchTextAsync(
        string query,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(query);
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        body["query"] = JsonValue.Create(query);
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/text", body, cancellationToken);
    }

    public Task<JsonNode?> SearchTextBatchAsync(
        IEnumerable<string> queries,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = queries.ToList();
        Validation.ValidateBatch(values.Count, nameof(queries), 1_000);
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        body["queries"] = StringArray(values);
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/text/batch", body, cancellationToken);
    }

    public Task<JsonNode?> SearchHybridAsync(
        IReadOnlyList<float>? query,
        string? text,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        if (query is not null)
        {
            Validation.ValidateVector(query, nameof(query));
        }
        if (query is null && string.IsNullOrEmpty(text))
        {
            throw new ArgumentException("Provide a query vector or non-empty text.", nameof(text));
        }
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var body = SearchBody(options);
        if (query is not null)
        {
            body["query"] = FloatArray(query);
        }
        if (text is not null)
        {
            body["text"] = JsonValue.Create(text);
        }
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/hybrid", body, cancellationToken);
    }

    public Task<JsonNode?> SearchHybridBatchAsync(
        IEnumerable<HybridQuery> queries,
        int k = 10,
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = queries.ToList();
        Validation.ValidateBatch(values.Count, nameof(queries), 1_000);
        Validation.ValidateK(k);
        Validation.ValidateSearchOptions(options);
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            var query = values[index];
            if (query.Query is not null)
            {
                Validation.ValidateVector(query.Query, $"queries[{index}].Query");
            }
            if (query.Query is null && string.IsNullOrEmpty(query.Text))
            {
                throw new ArgumentException($"queries[{index}] needs a vector or non-empty text.", nameof(queries));
            }
            var item = new JsonObject();
            if (query.Query is not null)
            {
                item["query"] = FloatArray(query.Query);
            }
            if (query.Text is not null)
            {
                item["text"] = JsonValue.Create(query.Text);
            }
            encoded.Add(item);
        }
        var body = SearchBody(options);
        body["queries"] = encoded;
        body["k"] = JsonValue.Create(k);
        return SendJsonAsync(HttpMethod.Post, "/api/search/hybrid/batch", body, cancellationToken);
    }

    public Task<JsonNode?> SearchRelationshipsAsync(
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateSearchOptions(options);
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/search/relationships",
            SearchBody(options),
            cancellationToken);
    }

    public Task<JsonNode?> SearchCommunitiesAsync(
        SearchOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateSearchOptions(options);
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/search/communities",
            SearchBody(options),
            cancellationToken);
    }

    public Task<JsonNode?> DistanceAsync(
        IReadOnlyList<float> query,
        IEnumerable<IReadOnlyList<float>> vectors,
        string? metric = null,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateVector(query, nameof(query));
        var values = vectors.ToList();
        if (values.Count > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(vectors), "DistanceAsync accepts at most 10,000 vectors.");
        }
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            Validation.ValidateVector(values[index], $"vectors[{index}]");
            if (values[index].Count != query.Count)
            {
                throw new ArgumentException(
                    $"vectors[{index}] must match query dimension {query.Count}.",
                    nameof(vectors));
            }
            encoded.Add(FloatArray(values[index]));
        }
        Validation.ValidateMetric(metric);
        var body = new JsonObject
        {
            ["query"] = FloatArray(query),
            ["vectors"] = encoded,
        };
        if (metric is not null)
        {
            body["metric"] = JsonValue.Create(metric);
        }
        return SendJsonAsync(HttpMethod.Post, "/api/distance", body, cancellationToken);
    }

    public Task<JsonNode?> RerankAsync(
        IEnumerable<RerankCandidate> candidates,
        RerankOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var values = candidates.ToList();
        if (values.Count > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(candidates), "RerankAsync accepts at most 10,000 candidates.");
        }
        Validation.ValidateRerankOptions(options);
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            Validation.ValidateMaxDistance(values[index].Distance, $"candidates[{index}].Distance");
            encoded.Add(new JsonObject
            {
                ["id"] = JsonValue.Create(values[index].Id),
                ["distance"] = JsonValue.Create(values[index].Distance),
            });
        }
        var body = options?.ToJson() ?? new JsonObject();
        body["candidates"] = encoded;
        return SendJsonAsync(HttpMethod.Post, "/api/rerank", body, cancellationToken);
    }

    // -- administration ----------------------------------------------------

    public Task<JsonNode?> SaveAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Post, "/api/admin/save", new JsonObject(), cancellationToken);

    public Task<JsonNode?> CheckpointAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Post, "/api/admin/checkpoint", new JsonObject(), cancellationToken);

    public Task<JsonNode?> CompactAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Post, "/api/admin/compact", new JsonObject(), cancellationToken);

    public Task<JsonNode?> RebuildAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Post, "/api/admin/rebuild", new JsonObject(), cancellationToken);

    public Task<JsonNode?> ConfigureCacheAsync(
        uint? maxEntries = null,
        bool clear = false,
        CancellationToken cancellationToken = default)
    {
        var body = new JsonObject { ["clear"] = JsonValue.Create(clear) };
        if (maxEntries is not null)
        {
            body["max_entries"] = JsonValue.Create(maxEntries.Value);
        }
        return SendJsonAsync(HttpMethod.Post, "/api/admin/cache", body, cancellationToken);
    }

    public Task<JsonNode?> SetCacheCapacityAsync(
        uint maxEntries,
        CancellationToken cancellationToken = default) =>
        ConfigureCacheAsync(maxEntries, clear: false, cancellationToken);

    public Task<JsonNode?> ClearCacheAsync(CancellationToken cancellationToken = default) =>
        ConfigureCacheAsync(clear: true, cancellationToken: cancellationToken);

    // -- metadata ----------------------------------------------------------

    public Task<JsonNode?> SetMetadataAsync(
        ulong id,
        JsonObject metadata,
        bool update = false,
        CancellationToken cancellationToken = default)
    {
        Validation.ValidateMetadata(metadata, nameof(metadata));
        var body = new JsonObject
        {
            ["items"] = new JsonArray(new JsonObject
            {
                ["id"] = JsonValue.Create(id),
                ["metadata"] = metadata.DeepClone(),
            }),
        };
        return SendJsonAsync(
            update ? HttpMethod.Patch : HttpMethod.Post,
            "/api/vectors/metadata",
            body,
            cancellationToken);
    }

    public Task<JsonNode?> SetMetadataManyAsync(
        IEnumerable<MetadataItem> items,
        bool update = false,
        CancellationToken cancellationToken = default)
    {
        var values = items.ToList();
        Validation.ValidateBatch(values.Count, nameof(items), 100_000);
        var encoded = new JsonArray();
        for (var index = 0; index < values.Count; index++)
        {
            Validation.ValidateMetadata(values[index].Metadata, $"items[{index}].Metadata");
            encoded.Add(new JsonObject
            {
                ["id"] = JsonValue.Create(values[index].Id),
                ["metadata"] = values[index].Metadata.DeepClone(),
            });
        }
        return SendJsonAsync(
            update ? HttpMethod.Patch : HttpMethod.Post,
            "/api/vectors/metadata",
            new JsonObject { ["items"] = encoded },
            cancellationToken);
    }

    public Task<JsonNode?> GetMetadataManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "GetMetadataManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/metadata/get",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    public Task<JsonNode?> DeleteMetadataManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "DeleteMetadataManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/metadata/delete",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    public Task<JsonNode?> GetMetadataAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, $"/api/vectors/{Id(id)}/metadata", null, cancellationToken);

    public Task<JsonNode?> DeleteMetadataAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Delete, $"/api/vectors/{Id(id)}/metadata", null, cancellationToken);

    // -- text --------------------------------------------------------------

    public Task<JsonNode?> GetTextAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, $"/api/vectors/{Id(id)}/text", null, cancellationToken);

    public Task<JsonNode?> SetTextAsync(
        ulong id,
        string text,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(text);
        var body = new JsonObject
        {
            ["items"] = new JsonArray(new JsonObject
            {
                ["id"] = JsonValue.Create(id),
                ["text"] = JsonValue.Create(text),
            }),
        };
        return SendJsonAsync(HttpMethod.Post, "/api/vectors/text", body, cancellationToken);
    }

    public Task<JsonNode?> DeleteTextAsync(ulong id, CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Delete, $"/api/vectors/{Id(id)}/text", null, cancellationToken);

    public Task<JsonNode?> SetTextManyAsync(
        IEnumerable<TextItem> items,
        CancellationToken cancellationToken = default)
    {
        var values = items.ToList();
        Validation.ValidateBatch(values.Count, nameof(items), 100_000);
        var encoded = new JsonArray(values
            .Select(item => (JsonNode?)new JsonObject
            {
                ["id"] = JsonValue.Create(item.Id),
                ["text"] = JsonValue.Create(item.Text),
            })
            .ToArray());
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/text",
            new JsonObject { ["items"] = encoded },
            cancellationToken);
    }

    public Task<JsonNode?> GetTextManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "GetTextManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/text/get",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    public Task<JsonNode?> DeleteTextManyAsync(
        IEnumerable<ulong> ids,
        CancellationToken cancellationToken = default)
    {
        var values = ids.ToList();
        if (values.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ids), "DeleteTextManyAsync accepts at most 100,000 IDs.");
        }
        return SendJsonAsync(
            HttpMethod.Post,
            "/api/vectors/text/delete",
            new JsonObject { ["ids"] = UlongArray(values) },
            cancellationToken);
    }

    // -- NDJSON ------------------------------------------------------------

    public Task<string> ExportNdjsonAsync(
        ExportOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        options ??= new ExportOptions();
        if (options.Filters is not null)
        {
            Validation.ValidateFilter(options.Filters, "filters", allowEmpty: true);
        }
        var ids = options.Ids?.ToList();
        if (ids is not null && ids.Count > 100_000)
        {
            throw new ArgumentOutOfRangeException(nameof(options), "Export accepts at most 100,000 IDs.");
        }
        var body = new JsonObject
        {
            ["includeVectors"] = JsonValue.Create(options.IncludeVectors),
            ["includeMetadata"] = JsonValue.Create(options.IncludeMetadata),
            ["includeText"] = JsonValue.Create(options.IncludeText),
        };
        if (ids is not null)
        {
            body["ids"] = UlongArray(ids);
        }
        if (options.Filters is not null)
        {
            body["filters"] = options.Filters.DeepClone();
        }
        return SendTextAsync(HttpMethod.Post, "/api/vectors/export", body, cancellationToken);
    }

    public async Task<List<JsonNode>> ExportVectorsAsync(
        ExportOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        var raw = await ExportNdjsonAsync(options, cancellationToken).ConfigureAwait(false);
        var records = new List<JsonNode>();
        foreach (var line in raw.Split('\n'))
        {
            if (line.Length == 0)
            {
                continue;
            }
            try
            {
                var record = JsonNode.Parse(line);
                if (record is not null)
                {
                    records.Add(record);
                }
            }
            catch (JsonException error)
            {
                throw new NBaseException("Server returned invalid NDJSON", null, null, error);
            }
        }
        return records;
    }

    public async Task<JsonNode?> ImportNdjsonAsync(
        string ndjson,
        bool upsert = false,
        int? threads = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(ndjson);
        Validation.ValidateThreads(threads);
        var count = ndjson
            .Split('\n')
            .Count(line => line.Trim().Length > 0);
        if (count > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(ndjson), "ImportNdjsonAsync accepts at most 10,000 records per request.");
        }
        var query = new List<string>();
        if (upsert)
        {
            query.Add("upsert=true");
        }
        if (threads is not null)
        {
            query.Add($"threads={threads.Value.ToString(CultureInfo.InvariantCulture)}");
        }
        var path = "/api/vectors/import" + (query.Count > 0 ? "?" + string.Join("&", query) : "");
        var result = ParseJson(await SendNdjsonAsync(path, ndjson, cancellationToken).ConfigureAwait(false));
        var success = result is JsonObject body &&
                      body["success"] is JsonValue value &&
                      value.TryGetValue<bool>(out var ok) && ok;
        var imported = result?["imported"] is { } importedNode ? UlongValue(importedNode) : null;
        if (!success || imported != (ulong)count)
        {
            throw new NBaseException(
                $"Server imported {imported ?? 0} of {count} NDJSON records.",
                null,
                result);
        }
        return result;
    }

    public Task<JsonNode?> ImportVectorsAsync(
        IEnumerable<VectorRecord> records,
        bool upsert = false,
        int? threads = null,
        CancellationToken cancellationToken = default)
    {
        var values = records.ToList();
        if (values.Count > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(records), "ImportVectorsAsync accepts at most 10,000 records per request.");
        }
        int? dimension = null;
        var lines = new List<string>(values.Count);
        for (var index = 0; index < values.Count; index++)
        {
            var record = values[index];
            Validation.ValidateVector(record.Vector, $"records[{index}].Vector");
            if (dimension is not null && record.Vector.Length != dimension)
            {
                throw new ArgumentException($"records[{index}] has a different vector dimension.", nameof(records));
            }
            dimension ??= record.Vector.Length;
            var line = new JsonObject
            {
                ["id"] = JsonValue.Create(record.Id),
                ["vector"] = FloatArray(record.Vector),
            };
            if (record.Metadata is not null)
            {
                Validation.ValidateMetadata(record.Metadata, $"records[{index}].Metadata");
                line["metadata"] = record.Metadata.DeepClone();
            }
            if (record.Text is not null)
            {
                line["text"] = JsonValue.Create(record.Text);
            }
            lines.Add(line.ToJsonString());
        }
        return ImportNdjsonAsync(string.Join("\n", lines), upsert, threads, cancellationToken);
    }

    public Task<JsonNode?> ListCollectionsAsync(CancellationToken cancellationToken = default) =>
        SendJsonAsync(HttpMethod.Get, "/api/collections", null, cancellationToken);

    public Task<JsonNode?> GetCollectionAsync(string name, CancellationToken cancellationToken = default)
    {
        ValidateCollectionName(name);
        return SendJsonAsync(HttpMethod.Get, $"/api/collections/{Uri.EscapeDataString(name)}", null, cancellationToken);
    }

    public Task<JsonNode?> CreateCollectionWithKindAsync(
        string name,
        int dim,
        string? kind = null,
        string metric = "cosine",
        long? cacheSize = null,
        CancellationToken cancellationToken = default)
    {
        ValidateCollectionName(name);
        bool isTable;
        if (kind is null || kind == "vector")
        {
            if (dim < 1 || dim > 65536)
            {
                throw new ArgumentOutOfRangeException(nameof(dim), "Dimension must be in 1..65536.");
            }
            if (!ValidMetrics.Contains(metric))
            {
                throw new ArgumentException($"Unsupported metric: {metric}", nameof(metric));
            }
            isTable = false;
        }
        else if (kind == "table")
        {
            if (dim != 0)
            {
                throw new ArgumentOutOfRangeException(nameof(dim), "Table collections must use dim = 0.");
            }
            isTable = true;
        }
        else
        {
            throw new ArgumentException($"Unsupported collection kind: {kind}", nameof(kind));
        }

        var body = new JsonObject
        {
            ["name"] = name,
            ["dim"] = dim,
        };
        if (kind is not null)
        {
            body["kind"] = kind;
        }
        if (!isTable)
        {
            body["metric"] = metric;
        }
        if (cacheSize is not null)
        {
            if (cacheSize.Value < 0)
            {
                throw new ArgumentOutOfRangeException(nameof(cacheSize), "cacheSize must be non-negative.");
            }
            body["cacheSize"] = cacheSize.Value;
        }
        return SendJsonAsync(HttpMethod.Post, "/api/collections", body, cancellationToken);
    }

    public Task<JsonNode?> CreateCollectionAsync(
        string name,
        int dim,
        string metric = "cosine",
        long? cacheSize = null,
        CancellationToken cancellationToken = default) =>
        CreateCollectionWithKindAsync(name, dim, null, metric, cacheSize, cancellationToken);

    public Task<JsonNode?> CreateTableAsync(string name, CancellationToken cancellationToken = default) =>
        CreateCollectionWithKindAsync(name, 0, "table", "cosine", null, cancellationToken);

    public Task<JsonNode?> DeleteCollectionAsync(string name, CancellationToken cancellationToken = default)
    {
        ValidateCollectionName(name);
        if (name == "default")
        {
            throw new ArgumentException("Cannot delete the default collection.", nameof(name));
        }
        return SendJsonAsync(HttpMethod.Delete, $"/api/collections/{Uri.EscapeDataString(name)}", null, cancellationToken);
    }

    public async Task<bool> CollectionExistsAsync(string name, CancellationToken cancellationToken = default)
    {
        try
        {
            await GetCollectionAsync(name, cancellationToken).ConfigureAwait(false);
            return true;
        }
        catch (NBaseException ex) when (ex.Status == 404)
        {
            return false;
        }
    }

    public async Task<JsonNode?> EnsureCollectionAsync(
        string name,
        int dim,
        string metric = "cosine",
        long? cacheSize = null,
        CancellationToken cancellationToken = default)
    {
        try
        {
            return await GetCollectionAsync(name, cancellationToken).ConfigureAwait(false);
        }
        catch (NBaseException ex) when (ex.Status == 404)
        {
            return await CreateCollectionAsync(name, dim, metric, cacheSize, cancellationToken).ConfigureAwait(false);
        }
    }

    public async Task<JsonNode?> EnsureTableAsync(string name, CancellationToken cancellationToken = default)
    {
        try
        {
            return await GetCollectionAsync(name, cancellationToken).ConfigureAwait(false);
        }
        catch (NBaseException ex) when (ex.Status == 404)
        {
            return await CreateTableAsync(name, cancellationToken).ConfigureAwait(false);
        }
    }

    private void RequireNamedCollection()
    {
        if (string.IsNullOrEmpty(_collection) || _collection == "default")
        {
            throw new InvalidOperationException("Table rows API requires selecting a named table collection via WithCollection(name).");
        }
    }

    /// <summary>Insert or update a row in the selected <c>dim = 0</c> table collection.</summary>
    public Task<JsonNode?> UpsertRowAsync(
        string pk,
        JsonObject? fields = null,
        UpsertRowOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        Validation.ValidateRowPk(pk);
        var body = new JsonObject { ["pk"] = pk };
        if (fields is not null)
        {
            Validation.ValidateMetadata(fields, "fields");
            body["fields"] = fields.DeepClone();
        }
        if (options is not null)
        {
            if (options.TtlSec is not null)
            {
                if (options.TtlSec.Value < -1)
                {
                    throw new ArgumentOutOfRangeException(nameof(options), "TtlSec must be >= -1.");
                }
                body["ttl_sec"] = options.TtlSec.Value;
            }
            if (options.IfAbsent is not null)
            {
                body["if_absent"] = options.IfAbsent.Value;
            }
            if (options.IfMatch is not null)
            {
                Validation.ValidateRowIfMatch(options.IfMatch);
                body["if_match"] = new JsonObject
                {
                    ["key"] = options.IfMatch.Key,
                    ["value"] = options.IfMatch.Value.DeepClone(),
                };
            }
            if (options.AtomicInc is not null)
            {
                Validation.ValidateRowAtomicInc(options.AtomicInc);
                body["atomic_inc"] = options.AtomicInc.DeepClone();
            }
            if (options.ReplaceAll is not null)
            {
                body["replace_all"] = options.ReplaceAll.Value;
            }
        }
        return SendJsonAsync(HttpMethod.Post, "/api/rows/upsert", body, cancellationToken);
    }

    /// <summary>Fetch a single row by primary key from the selected table collection.</summary>
    public Task<JsonNode?> GetRowAsync(string pk, CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        Validation.ValidateRowPk(pk);
        return SendJsonAsync(HttpMethod.Get, $"/api/rows/{Uri.EscapeDataString(pk)}", null, cancellationToken);
    }

    /// <summary>Delete a single row by primary key from the selected table collection.</summary>
    public Task<JsonNode?> DeleteRowAsync(string pk, CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        Validation.ValidateRowPk(pk);
        return SendJsonAsync(HttpMethod.Delete, $"/api/rows/{Uri.EscapeDataString(pk)}", null, cancellationToken);
    }

    /// <summary>List and paginate rows in the selected table collection.</summary>
    public Task<JsonNode?> ListRowsAsync(
        ListRowsOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        var query = new List<string>();
        if (options is not null)
        {
            Validation.ValidateRowPagination(options.Limit, options.Offset, options.SortBy);
            if (options.Limit is not null) query.Add($"limit={options.Limit.Value}");
            if (options.Offset is not null) query.Add($"offset={options.Offset.Value}");
            if (options.SortBy is not null) query.Add($"sort_by={Uri.EscapeDataString(options.SortBy)}");
            if (options.SortDesc is not null) query.Add($"sort_desc={(options.SortDesc.Value ? "true" : "false")}");
        }
        var path = query.Count == 0 ? "/api/rows" : $"/api/rows?{string.Join("&", query)}";
        return SendJsonAsync(HttpMethod.Get, path, null, cancellationToken);
    }

    /// <summary>Query rows with metadata filters, sorting, and pagination.</summary>
    public Task<JsonNode?> QueryRowsAsync(
        QueryRowsOptions? options = null,
        CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        var body = new JsonObject();
        if (options is not null)
        {
            Validation.ValidateRowPagination(options.Limit, options.Offset, options.SortBy);
            if (options.Filter is not null)
            {
                Validation.ValidateFilter(options.Filter, "filter", allowEmpty: true);
                body["filter"] = options.Filter.DeepClone();
            }
            if (options.SortBy is not null) body["sort_by"] = options.SortBy;
            if (options.SortDesc is not null) body["sort_desc"] = options.SortDesc.Value;
            if (options.Limit is not null) body["limit"] = options.Limit.Value;
            if (options.Offset is not null) body["offset"] = options.Offset.Value;
        }
        return SendJsonAsync(HttpMethod.Post, "/api/rows/query", body, cancellationToken);
    }

    /// <summary>Sweep expired TTL rows on the selected table collection.</summary>
    public Task<JsonNode?> SweepExpiredAsync(CancellationToken cancellationToken = default)
    {
        RequireNamedCollection();
        return SendJsonAsync(HttpMethod.Post, "/api/admin/sweep", new JsonObject(), cancellationToken);
    }

    // -- agent memory & MCP ------------------------------------------------

    private static JsonObject BuildMemoryFilter(string? category, string? agentId)
    {
        var filters = new JsonObject { ["kind"] = "agent_memory" };
        if (!string.IsNullOrEmpty(category)) filters["category"] = category;
        if (!string.IsNullOrEmpty(agentId)) filters["agent_id"] = agentId;
        return filters;
    }

    /// <summary>Store or update an agent memory record (<c>kind = "agent_memory"</c>).</summary>
    public Task<JsonNode?> RememberAsync(
        ulong id,
        string text,
        IReadOnlyList<float>? vector = null,
        string? category = null,
        string? agentId = null,
        CancellationToken cancellationToken = default)
    {
        if (string.IsNullOrEmpty(text))
        {
            throw new ArgumentException("text must be a non-empty string.", nameof(text));
        }
        if (vector is not null)
        {
            var metadata = BuildMemoryFilter(category, agentId);
            return UpsertAsync(id, vector, metadata, text, cancellationToken);
        }
        return SetTextAsync(id, text, cancellationToken);
    }

    /// <summary>Recall agent memories via Hybrid RRF (when <paramref name="vector"/> is provided) or BM25 text search.</summary>
    public Task<JsonNode?> RecallAsync(
        string query,
        IReadOnlyList<float>? vector = null,
        int k = 5,
        string? category = null,
        string? agentId = null,
        CancellationToken cancellationToken = default)
    {
        if (string.IsNullOrEmpty(query))
        {
            throw new ArgumentException("query must be a non-empty string.", nameof(query));
        }
        var options = new SearchOptions
        {
            Filters = BuildMemoryFilter(category, agentId),
            IncludeMetadata = true,
            IncludeText = true,
        };
        if (vector is not null)
        {
            options.Alpha = 0.5f;
            options.RrfK = 60;
            return SearchHybridAsync(vector, query, k, options, cancellationToken);
        }
        return SearchTextAsync(query, k, options, cancellationToken);
    }

    /// <summary>List stored agent memories (<c>kind = "agent_memory"</c>) with pagination.</summary>
    public Task<JsonNode?> ListMemoriesAsync(
        int limit = 20,
        ulong offset = 0,
        string? category = null,
        string? agentId = null,
        CancellationToken cancellationToken = default) =>
        SearchMetadataAsync(
            BuildMemoryFilter(category, agentId),
            new MetadataSearchOptions
            {
                Limit = limit,
                Offset = offset,
                IncludeVectors = false,
                IncludeMetadata = true,
                IncludeText = true,
            },
            cancellationToken);

    /// <summary>Delete an agent memory record by ID.</summary>
    public Task<JsonNode?> ForgetAsync(ulong id, CancellationToken cancellationToken = default) =>
        DeleteAsync(id, cancellationToken);

    /// <summary>Return a ready-to-paste <c>mcpServers</c> JSON configuration for coding agents.</summary>
    public JsonObject GetMcpConfig(string command = "nbase-mcp", string serverName = "nbase")
    {
        var args = new JsonArray { "--url", _baseUrl };
        if (!string.IsNullOrEmpty(_apiKey))
        {
            args.Add("--api-key");
            args.Add(_apiKey);
        }
        return new JsonObject
        {
            ["mcpServers"] = new JsonObject
            {
                [serverName] = new JsonObject
                {
                    ["command"] = command,
                    ["args"] = args,
                },
            },
        };
    }

    private static string Lower(bool value) => value ? "true" : "false";
}
