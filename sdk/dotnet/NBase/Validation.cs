using System.Text;
using System.Text.Json.Nodes;

namespace NBase;

internal static class Validation
{
    private static readonly HashSet<string> ReservedKeys = new(StringComparer.Ordinal)
    {
        "__proto__",
        "constructor",
        "prototype",
    };

    private static readonly HashSet<string> ValidFilterOps = new(StringComparer.Ordinal)
    {
        "eq", "ne", "gt", "gte", "lt", "lte", "exists", "contains", "prefix", "startsWith",
        "starts_with", "suffix", "endsWith", "ends_with",
    };

    private static readonly HashSet<string> StringFilterOps = new(StringComparer.Ordinal)
    {
        "contains", "prefix", "startsWith", "starts_with", "suffix", "endsWith", "ends_with",
    };

    internal static readonly HashSet<string> ValidMetrics = new(StringComparer.Ordinal)
    {
        "euclidean", "squared_euclidean", "cosine", "inner_product", "dot", "manhattan",
        "chebyshev", "hamming",
    };

    internal static void ValidateVector(IReadOnlyList<float> vector, string path)
    {
        if (vector.Count == 0)
        {
            throw new ArgumentException($"{path} must be a non-empty vector.", path);
        }
        for (var index = 0; index < vector.Count; index++)
        {
            if (!float.IsFinite(vector[index]))
            {
                throw new ArgumentException($"{path}[{index}] must be a finite float32 value.", path);
            }
        }
    }

    internal static void ValidateMetadata(JsonObject metadata, string path)
    {
        foreach (var pair in metadata)
        {
            if (pair.Key.Length == 0)
            {
                throw new ArgumentException($"{path} keys must not be empty.", path);
            }
            if (ReservedKeys.Contains(pair.Key))
            {
                throw new ArgumentException($"{path}.{pair.Key} is a reserved key.", path);
            }
            ValidateScalar(pair.Value, $"{path}.{pair.Key}");
        }
    }

    private static void ValidateScalar(JsonNode? node, string path)
    {
        if (node is null || node is JsonObject || node is JsonArray)
        {
            throw new ArgumentException($"{path} must be a scalar value.", path);
        }
        if (node is not JsonValue value)
        {
            throw new ArgumentException($"{path} must be a scalar value.", path);
        }
        if (value.TryGetValue<string>(out _) || value.TryGetValue<bool>(out _))
        {
            return;
        }
        if (value.TryGetValue<int>(out _) || value.TryGetValue<long>(out _))
        {
            return;
        }
        if (value.TryGetValue<ulong>(out _))
        {
            throw new ArgumentOutOfRangeException(path, $"{path} must fit signed 64-bit integers.");
        }
        if (value.TryGetValue<double>(out var number))
        {
            if (!double.IsFinite(number))
            {
                throw new ArgumentException($"{path} must be finite.", path);
            }
            return;
        }
        if (value.TryGetValue<decimal>(out _))
        {
            return;
        }
        throw new ArgumentException($"{path} must be a scalar value.", path);
    }

    internal static void ValidateFilter(JsonNode? filters, string path, bool allowEmpty)
    {
        switch (filters)
        {
            case JsonObject metadata:
                if (!allowEmpty && metadata.Count == 0)
                {
                    throw new ArgumentException($"{path} must not be empty.", path);
                }
                ValidateMetadata(metadata, path);
                return;
            case JsonArray conditions:
                if (!allowEmpty && conditions.Count == 0)
                {
                    throw new ArgumentException($"{path} must not be empty.", path);
                }
                for (var index = 0; index < conditions.Count; index++)
                {
                    ValidateCondition(conditions[index], $"{path}[{index}]");
                }
                return;
            case null when allowEmpty:
                return;
            default:
                throw new ArgumentException($"{path} must be an object or an array of conditions.", path);
        }
    }

    private static void ValidateCondition(JsonNode? node, string path)
    {
        if (node is not JsonObject condition)
        {
            throw new ArgumentException($"{path} must be a metadata condition object.", path);
        }
        var key = StringValue(condition["key"]);
        if (string.IsNullOrEmpty(key))
        {
            throw new ArgumentException($"{path} must include a non-empty string key.", path);
        }
        if (ReservedKeys.Contains(key))
        {
            throw new ArgumentException($"{path}.key is reserved.", path);
        }
        var op = StringValue(condition["op"]);
        if (op is null || !ValidFilterOps.Contains(op))
        {
            throw new ArgumentException($"{path}.op is invalid.", path);
        }
        var hasValue = condition.ContainsKey("value");
        var value = condition["value"];
        if (op == "exists")
        {
            if (hasValue && !(value is JsonValue boolean && boolean.TryGetValue<bool>(out _)))
            {
                throw new ArgumentException($"{path}.value must be a boolean when op is exists.", path);
            }
            return;
        }
        if (!hasValue)
        {
            throw new ArgumentException($"{path} must include a value.", path);
        }
        if (StringFilterOps.Contains(op) && StringValue(value) is null)
        {
            throw new ArgumentException($"{path}.value must be a string when op is {op}.", path);
        }
        ValidateScalar(value, $"{path}.value");
    }

    internal static string? StringValue(JsonNode? node)
    {
        return node is JsonValue value && value.TryGetValue<string>(out var text) ? text : null;
    }

    internal static void ValidateK(int k)
    {
        if (k is < 1 or > 10_000)
        {
            throw new ArgumentOutOfRangeException(nameof(k), "k must be an integer in 1..10000.");
        }
    }

    internal static void ValidateMaxDistance(float? value, string path)
    {
        if (value is not null && !float.IsFinite(value.Value))
        {
            throw new ArgumentException($"{path} must be a finite float32 value.", path);
        }
    }

    internal static void ValidateBatch(int count, string name, int maximum)
    {
        if (count < 1 || count > maximum)
        {
            throw new ArgumentOutOfRangeException(name, $"{name} requires 1 to {maximum} items.");
        }
    }

    internal static void ValidateThreads(int? threads)
    {
        if (threads is not null && threads is < 0 or > 64)
        {
            throw new ArgumentOutOfRangeException(nameof(threads), "threads must be an integer in 0..64.");
        }
    }

    internal static void ValidateMetric(string? metric)
    {
        if (metric is not null && !ValidMetrics.Contains(metric))
        {
            throw new ArgumentException("metric is not supported.", nameof(metric));
        }
    }

    internal static void ValidateSearchOptions(SearchOptions? options)
    {
        if (options is null)
        {
            return;
        }
        ValidateFilter(options.Filters, "filters", allowEmpty: true);
        ValidateMaxDistance(options.MaxDistance, "maxDistance");
        if (options.RerankLambda is not null &&
            (!float.IsFinite(options.RerankLambda.Value) || options.RerankLambda.Value is < 0 or > 1))
        {
            throw new ArgumentOutOfRangeException(nameof(options.RerankLambda), "rerankLambda must be a finite number in [0, 1].");
        }
        ValidateThreads(options.Threads);
    }

    internal static void ValidateRerankOptions(RerankOptions? options)
    {
        if (options is null)
        {
            return;
        }
        if (options.Method is not null && options.Method is not ("standard" or "diversity" or "weighted"))
        {
            throw new ArgumentException("method must be standard, diversity, or weighted.", nameof(options.Method));
        }
        if (options.Lambda is not null &&
            (!float.IsFinite(options.Lambda.Value) || options.Lambda.Value is < 0 or > 1))
        {
            throw new ArgumentOutOfRangeException(nameof(options.Lambda), "lambda must be a finite number in [0, 1].");
        }
        if (options.K is not null)
        {
            ValidateK(options.K.Value);
        }
        if (options.Weights is not null)
        {
            if (options.Weights.Count > 1024)
            {
                throw new ArgumentException("weights must have at most 1,024 entries.", nameof(options.Weights));
            }
            foreach (var pair in options.Weights)
            {
                if (pair.Key.Length == 0 || !TryNumber(pair.Value, out var weight) || !double.IsFinite(weight))
                {
                    throw new ArgumentException(
                        $"weights.{pair.Key} must be a finite float32 value with a non-empty key.",
                        nameof(options.Weights));
                }
            }
        }
    }

    private static bool TryNumber(JsonNode? node, out double value)
    {
        value = 0;
        if (node is not JsonValue jsonValue)
        {
            return false;
        }
        if (jsonValue.TryGetValue<double>(out value) && double.IsFinite(value))
        {
            return true;
        }
        if (jsonValue.TryGetValue<float>(out var f32) && float.IsFinite(f32))
        {
            value = f32;
            return true;
        }
        if (jsonValue.TryGetValue<int>(out var i32))
        {
            value = i32;
            return true;
        }
        if (jsonValue.TryGetValue<long>(out var integer))
        {
            value = integer;
            return true;
        }
        if (jsonValue.TryGetValue<decimal>(out var decimalValue))
        {
            value = (double)decimalValue;
            return double.IsFinite(value);
        }
        return false;
    }

    internal static void ValidateRowPk(string pk)
    {
        if (string.IsNullOrEmpty(pk) || Encoding.UTF8.GetByteCount(pk) >= 256)
        {
            throw new ArgumentException("Row primary key must be 1..=255 UTF-8 bytes.", nameof(pk));
        }
        foreach (var ch in pk)
        {
            if (ch == '\0' || ch == '\r' || ch == '\n')
            {
                throw new ArgumentException("Row primary key must not contain NUL, CR, or LF.", nameof(pk));
            }
        }
    }

    internal static void ValidateRowAtomicInc(JsonObject atomicInc)
    {
        ValidateMetadata(atomicInc, "atomic_inc");
        foreach (var pair in atomicInc)
        {
            if (!TryNumber(pair.Value, out _))
            {
                throw new ArgumentException($"atomic_inc.{pair.Key} must be numeric.", nameof(atomicInc));
            }
        }
    }

    internal static void ValidateRowIfMatch(RowIfMatch cond)
    {
        if (string.IsNullOrEmpty(cond.Key))
        {
            throw new ArgumentException("if_match.key must not be empty.", nameof(cond));
        }
        var probe = new JsonObject { [cond.Key] = cond.Value?.DeepClone() };
        ValidateMetadata(probe, "if_match");
    }

    internal static void ValidateRowPagination(int? limit, int? offset, string? sortBy)
    {
        if (limit is not null && (limit.Value < 0 || limit.Value > 1000))
        {
            throw new ArgumentOutOfRangeException(nameof(limit), "limit must be an integer in 0..=1000.");
        }
        if (offset is not null && offset.Value < 0)
        {
            throw new ArgumentOutOfRangeException(nameof(offset), "offset must be a non-negative integer.");
        }
        if (sortBy is not null && (sortBy.Length == 0 || Encoding.UTF8.GetByteCount(sortBy) >= 64))
        {
            throw new ArgumentException("sort_by must be a non-empty string (< 64 UTF-8 bytes).", nameof(sortBy));
        }
    }
}
