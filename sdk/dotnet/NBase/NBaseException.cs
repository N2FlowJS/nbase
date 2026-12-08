using System.Text.Json.Nodes;

namespace NBase;

/// <summary>
/// An HTTP or transport error returned by nbase.
/// </summary>
public sealed class NBaseException : Exception
{
    /// <summary>HTTP status code, or <c>null</c> for transport failures.</summary>
    public int? Status { get; }

    /// <summary>Parsed JSON payload returned by the server, when available.</summary>
    public JsonNode? Payload { get; }

    public NBaseException(string message, int? status = null, JsonNode? payload = null, Exception? inner = null)
        : base(message, inner)
    {
        Status = status;
        Payload = payload;
    }
}
