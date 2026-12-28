using System.Text.Json.Nodes;

namespace NBase;

/// <summary>Options forwarded with search requests.</summary>
public sealed class SearchOptions
{
    public JsonNode? Filters { get; set; }
    public string? Metric { get; set; }
    public string? Mode { get; set; }
    public int? EfSearch { get; set; }
    public float? MaxDistance { get; set; }
    public bool? SkipCache { get; set; }
    public bool? IncludeMetadata { get; set; }
    public bool? IncludeVectors { get; set; }
    public bool? IncludeText { get; set; }
    public float? Alpha { get; set; }
    public int? RrfK { get; set; }
    public bool? Rerank { get; set; }
    public string? RerankingMethod { get; set; }
    public float? RerankLambda { get; set; }
    public JsonObject? RerankWeights { get; set; }
    public int? Threads { get; set; }

    /// <summary>Extra server options without a dedicated property.</summary>
    public IDictionary<string, JsonNode?> Extra { get; } = new Dictionary<string, JsonNode?>();

    internal JsonObject ToJson()
    {
        var body = new JsonObject();
        if (Filters is not null) body["filters"] = Filters.DeepClone();
        if (Metric is not null) body["metric"] = JsonValue.Create(Metric);
        if (Mode is not null) body["mode"] = JsonValue.Create(Mode);
        if (EfSearch is not null) body["efSearch"] = JsonValue.Create(EfSearch.Value);
        if (MaxDistance is not null) body["maxDistance"] = JsonValue.Create(MaxDistance.Value);
        if (SkipCache is not null) body["skipCache"] = JsonValue.Create(SkipCache.Value);
        if (IncludeMetadata is not null) body["includeMetadata"] = JsonValue.Create(IncludeMetadata.Value);
        if (IncludeVectors is not null) body["includeVectors"] = JsonValue.Create(IncludeVectors.Value);
        if (IncludeText is not null) body["includeText"] = JsonValue.Create(IncludeText.Value);
        if (Alpha is not null) body["alpha"] = JsonValue.Create(Alpha.Value);
        if (RrfK is not null) body["rrfK"] = JsonValue.Create(RrfK.Value);
        if (Rerank is not null) body["rerank"] = JsonValue.Create(Rerank.Value);
        if (RerankingMethod is not null) body["rerankingMethod"] = JsonValue.Create(RerankingMethod);
        if (RerankLambda is not null) body["rerankLambda"] = JsonValue.Create(RerankLambda.Value);
        if (RerankWeights is not null) body["rerankWeights"] = RerankWeights.DeepClone();
        if (Threads is not null) body["threads"] = JsonValue.Create(Threads.Value);
        foreach (var pair in Extra)
        {
            body[pair.Key] = pair.Value?.DeepClone();
        }
        return body;
    }
}

/// <summary>Options for a metadata scan.</summary>
public sealed class MetadataSearchOptions
{
    public ulong Offset { get; set; }
    public int Limit { get; set; } = 100;
    public bool IncludeVectors { get; set; }
    public bool IncludeMetadata { get; set; } = true;
    public bool IncludeText { get; set; }
}

/// <summary>A vector supplied to batch add or import helpers.</summary>
public sealed class VectorRecord
{
    public required ulong Id { get; init; }
    public required float[] Vector { get; init; }
    public JsonObject? Metadata { get; init; }
    public string? Text { get; init; }
}

/// <summary>A partial update for one vector.</summary>
public sealed class VectorPatch
{
    public required ulong Id { get; init; }
    public float[]? Vector { get; init; }
    public JsonObject? Metadata { get; init; }
    public string? Text { get; init; }
    public bool ReplaceMetadata { get; init; }

    /// <summary>Send <c>metadata: null</c> to clear the stored object.</summary>
    public bool ClearMetadata { get; init; }

    /// <summary>Send <c>text: null</c> to clear the stored text.</summary>
    public bool ClearText { get; init; }
}

/// <summary>A hybrid batch query: vector, text, or both.</summary>
public sealed class HybridQuery
{
    public float[]? Query { get; init; }
    public string? Text { get; init; }

    public static HybridQuery FromText(string text) => new() { Text = text };
    public static HybridQuery FromVector(float[] vector) => new() { Query = vector };
    public static HybridQuery FromVectorAndText(float[] vector, string text) => new() { Query = vector, Text = text };
}

/// <summary>A candidate passed to <see cref="NBaseClient.RerankAsync"/>.</summary>
public sealed class RerankCandidate
{
    public required ulong Id { get; init; }
    public required float Distance { get; init; }
}

/// <summary>Options for <see cref="NBaseClient.RerankAsync"/>.</summary>
public sealed class RerankOptions
{
    public string? Method { get; set; }
    public float? Lambda { get; set; }
    public JsonObject? Weights { get; set; }
    public int? K { get; set; }
    public bool? IncludeMetadata { get; set; }
    public bool? IncludeVectors { get; set; }
    public bool? IncludeText { get; set; }

    /// <summary>Extra server options without a dedicated property.</summary>
    public IDictionary<string, JsonNode?> Extra { get; } = new Dictionary<string, JsonNode?>();

    internal JsonObject ToJson()
    {
        var body = new JsonObject();
        if (Method is not null) body["method"] = JsonValue.Create(Method);
        if (Lambda is not null) body["lambda"] = JsonValue.Create(Lambda.Value);
        if (Weights is not null) body["weights"] = Weights.DeepClone();
        if (K is not null) body["k"] = JsonValue.Create(K.Value);
        if (IncludeMetadata is not null) body["includeMetadata"] = JsonValue.Create(IncludeMetadata.Value);
        if (IncludeVectors is not null) body["includeVectors"] = JsonValue.Create(IncludeVectors.Value);
        if (IncludeText is not null) body["includeText"] = JsonValue.Create(IncludeText.Value);
        foreach (var pair in Extra)
        {
            body[pair.Key] = pair.Value?.DeepClone();
        }
        return body;
    }
}

/// <summary>Options for NDJSON export.</summary>
public sealed class ExportOptions
{
    public IEnumerable<ulong>? Ids { get; set; }
    public JsonNode? Filters { get; set; }
    public bool IncludeVectors { get; set; } = true;
    public bool IncludeMetadata { get; set; } = true;
    public bool IncludeText { get; set; } = true;
}

/// <summary>A metadata update item.</summary>
public sealed class MetadataItem
{
    public required ulong Id { get; init; }
    public required JsonObject Metadata { get; init; }
}

/// <summary>A searchable-text update item.</summary>
public sealed class TextItem
{
    public required ulong Id { get; init; }
    public required string Text { get; init; }
}

/// <summary>Compare-and-swap precondition checking <c>Key == Value</c> on a row field.</summary>
public sealed class RowIfMatch
{
    public required string Key { get; init; }
    public required JsonNode Value { get; init; }
}

/// <summary>Options for <see cref="NBaseClient.UpsertRowAsync"/>.</summary>
public sealed class UpsertRowOptions
{
    public long? TtlSec { get; set; }
    public bool? IfAbsent { get; set; }
    public RowIfMatch? IfMatch { get; set; }
    public JsonObject? AtomicInc { get; set; }
    public bool? ReplaceAll { get; set; }
}

/// <summary>Options for <see cref="NBaseClient.ListRowsAsync"/>.</summary>
public sealed class ListRowsOptions
{
    public int? Limit { get; set; }
    public int? Offset { get; set; }
    public string? SortBy { get; set; }
    public bool? SortDesc { get; set; }
}

/// <summary>Options for <see cref="NBaseClient.QueryRowsAsync"/>.</summary>
public sealed class QueryRowsOptions
{
    public JsonNode? Filter { get; set; }
    public string? SortBy { get; set; }
    public bool? SortDesc { get; set; }
    public int? Limit { get; set; }
    public int? Offset { get; set; }
}
