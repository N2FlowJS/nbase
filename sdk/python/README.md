# nbase Python SDK

Dependency-free Python client for an nbase `nbased` server (Python 3.8+).

```bash
pip install .
```

```python
from nbase import NBaseClient

db = NBaseClient("http://localhost:1307", api_key="secret")
db.add(1, [0.1, 0.2, 0.3], metadata={"kind": "example"}, text="hello world")
hits = db.search([0.1, 0.2, 0.3], k=5, includeMetadata=True)
print(hits)
```

Methods return the decoded response JSON. Non-2xx and network failures raise `NBaseError` (`status` and `payload` are available for HTTP errors). Search accepts server options such as `filters`, `metric`, `mode`, `maxDistance`, and `includeMetadata`.

Search helpers validate vector values, `k` in `1..10000`, batch sizes, text query types, metadata filters, and float32 radius limits before sending a request. Vector dimensions must still match the connected database and are checked by the server.

The `distance` helper validates query/vector dimensions and supported metrics; `rerank` validates candidate distances, reranking method, `k`, lambda, and weights before sending a request.

Metadata validation rejects empty keys and the reserved keys `__proto__`, `constructor`, and `prototype` across CRUD, bulk updates, and `import_vectors`.

`NBaseError` exposes the HTTP `status` and parsed `payload`; check `error.payload.get("partial")` and `error.payload.get("vectors_written")` before retrying a write that reports a partial result.
The client rejects HTTP redirects so requests carrying an API key are sent only to the configured server URL.

The client includes `patch` and `patch_many` for partial vector, metadata, and text updates (`metadata=None` and `text=None` clear those fields). Metadata is merged by default; pass `replace_metadata=True` to replace the complete metadata object. The same options work for `patch_many` items. CRUD helpers also include `exists`, `exists_many`, `delete_many`, `delete_by_filter`, `get_metadata`, `set_metadata`, `delete_metadata`, `get_text`, `set_text`, and `delete_text`.

Batch attribute helpers are `get_metadata_many`, `set_metadata_many`, `delete_metadata_many`, `get_text_many`, `set_text_many`, and `delete_text_many`; they follow the server's 100,000-item batch limit.

Search helpers also cover metadata scans, similar-by-ID, vector radius (single and batch), text batch, hybrid search (single and batch), relationships, and communities through `search_metadata`, `search_similar`, `search_radius`, `search_radius_batch`, `search_text_batch`, `search_hybrid`, `search_hybrid_batch`, `search_relationships`, and `search_communities`.

`search_metadata({"category": "books"}, limit=100, include_text=True)` runs a metadata scan; condition filters such as `[ {"key": "title", "op": "contains", "value": "guide"} ]` are also supported. `delete_by_filter` accepts the same filter forms and requires at least one condition. The `exists` operator may omit `value`.

Hybrid search accepts a vector, text, or both. Pass `None` for the vector in text-only searches or for the text in vector-only searches; hybrid batch entries use the same combinations.

`distance(query, vectors, metric=None)` computes one-to-many distances. `rerank(candidates, method=..., k=..., lambda=..., weights=...)` reranks existing vector IDs using the server's standard, diversity, or weighted method.

Administrative helpers include `save`, `checkpoint`, `compact`, `rebuild`, `configure_cache`, `set_cache_capacity`, and `clear_cache`. `save` requires the server to have a configured save directory.

`export_ndjson` returns the server's raw NDJSON, while `export_vectors` decodes it into Python records. Both accept optional ID or metadata filters and include flags.

`import_ndjson` sends raw NDJSON with the correct content type and verifies the server's imported count. `import_vectors` validates IDs, float32 vectors, scalar metadata, dimensions, and text locally before sending a batch of up to 10,000 records. Pass `upsert=True` to replace existing IDs.

Vector IDs accept Python integers or decimal strings across the full unsigned 64-bit range. Python's JSON decoder preserves those integers exactly in responses, and all ID inputs are range-checked before requests are sent. Metadata integers use Python's exact integer representation; the server accepts metadata values in the signed 64-bit range.

## Multi-Collection API

```python
cols = client.list_collections()
client.create_collection("qwen3", dim=1024, metric="cosine", cache_size=128)
info = client.get_collection("qwen3")

qwen = client.collection("qwen3")
qwen.add(1, vec_1024, text="hello", metadata={"source": "docs"})
hits = qwen.search(vec_1024, k=5)
client.delete_collection("qwen3")
```
