"""Small, dependency-free client for an nbase REST server."""

import json
import math
import re
from urllib.parse import quote, urlencode
from urllib.error import HTTPError, URLError
from urllib.request import HTTPRedirectHandler, Request, build_opener

_UNSET = object()
_COLLECTION_NAME_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
_VALID_METRICS = {"euclidean", "squared_euclidean", "cosine", "inner_product", "dot", "manhattan", "chebyshev", "hamming"}


def _validate_collection_name(name):
    if not isinstance(name, str) or not _COLLECTION_NAME_RE.match(name):
        raise ValueError("Collection name must match [A-Za-z0-9_-]{1,64}.")


class _NoRedirectHandler(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


_HTTP_OPENER = build_opener(_NoRedirectHandler)


class NBaseError(Exception):
    """An HTTP or transport error returned by nbase."""

    def __init__(self, message, status=None, payload=None):
        super().__init__(message)
        self.status = status
        self.payload = payload


def _scope_collection_path(path, collection):
    if not collection or collection == "default":
        return path
    encoded = quote(collection, safe="")
    if path == "/stats" or path.startswith("/stats?"):
        return f"/api/collections/{encoded}/{path[1:]}"
    if (
        path.startswith("/api/")
        and not path.startswith("/api/collections")
        and not path.startswith("/api/admin/update")
    ):
        return f"/api/collections/{encoded}/{path[5:]}"
    return path


class NBaseClient:
    """Connect to ``nbased`` and access vectors, metadata, collections, and search."""

    def __init__(self, url="http://127.0.0.1:3000", api_key=None, timeout=30, collection=None):
        self.url = url.rstrip("/")
        self.api_key = api_key
        self.timeout = timeout
        self.collection_name = collection if collection and collection != "default" else None

    def collection(self, name):
        """Return a new client scoped to the specified collection name."""
        _validate_collection_name(name)
        return NBaseClient(self.url, api_key=self.api_key, timeout=self.timeout, collection=name)

    def _request(self, method, path, body=None, raw_response=False, raw_body=False):
        path = _scope_collection_path(path, self.collection_name)
        if raw_body:
            if not isinstance(body, str):
                raise TypeError("raw request body must be a string.")
            data = body.encode()
        else:
            data = None if body is None else json.dumps(body, separators=(",", ":"), allow_nan=False).encode()
        headers = {"Accept": "application/x-ndjson, text/plain" if raw_response else "application/json"}
        if data is not None:
            headers["Content-Type"] = "application/x-ndjson" if raw_body else "application/json"
        if self.api_key:
            headers["Authorization"] = "Bearer " + self.api_key
        req = Request(self.url + path, data=data, headers=headers, method=method)
        try:
            with _HTTP_OPENER.open(req, timeout=self.timeout) as response:
                raw = response.read()
        except HTTPError as exc:
            raw = exc.read()
            try:
                payload = json.loads(raw) if raw else {}
            except (ValueError, UnicodeDecodeError):
                payload = {"error": raw.decode(errors="replace")}
            message = payload.get("error", payload.get("message", str(exc))) if isinstance(payload, dict) else str(exc)
            raise NBaseError(message, exc.code, payload) from exc
        except (URLError, TimeoutError) as exc:
            raise NBaseError(str(exc)) from exc
        if not raw:
            return "" if raw_response else None
        if raw_response:
            try:
                return raw.decode("utf-8")
            except UnicodeDecodeError as exc:
                raise NBaseError("Server returned invalid UTF-8 text") from exc
        try:
            return json.loads(raw)
        except (ValueError, UnicodeDecodeError) as exc:
            raise NBaseError("Server returned invalid JSON") from exc

    @staticmethod
    def _normalize_id(value):
        if isinstance(value, bool):
            raise TypeError("Vector IDs must be unsigned 64-bit integers.")
        if isinstance(value, int):
            vector_id = value
        elif isinstance(value, str) and value.isascii() and value.isdigit():
            vector_id = int(value)
        else:
            raise TypeError("Vector IDs must be integers or decimal strings.")
        if not 0 <= vector_id <= (1 << 64) - 1:
            raise ValueError("Vector IDs must fit the unsigned 64-bit range.")
        return vector_id

    @staticmethod
    def _validate_metadata(metadata, context="metadata"):
        if not isinstance(metadata, dict):
            raise TypeError(f"{context} must be a dictionary.")
        for key, value in metadata.items():
            if not isinstance(key, str):
                raise TypeError(f"{context} keys must be strings.")
            if not key:
                raise ValueError(f"{context} keys must not be empty.")
            if key in {"__proto__", "constructor", "prototype"}:
                raise ValueError(f"{context} key {key!r} is reserved.")
            if value is None or isinstance(value, (dict, list, tuple)):
                raise TypeError(f"{context} field {key!r} must be scalar.")
            if isinstance(value, bool):
                continue
            if isinstance(value, int):
                if not -(1 << 63) <= value <= (1 << 63) - 1:
                    raise ValueError(f"{context} integer {key!r} must fit signed 64-bit values.")
            elif isinstance(value, float):
                if not math.isfinite(value):
                    raise ValueError(f"{context} number {key!r} must be finite.")
            elif not isinstance(value, str):
                raise TypeError(f"{context} field {key!r} must be scalar.")

    @staticmethod
    def _validate_vector(vector, context="vector"):
        if not isinstance(vector, (list, tuple)) or not vector:
            raise ValueError(f"{context} must be a non-empty vector.")
        float32_max = 3.4028234663852886e38
        for index, value in enumerate(vector):
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                raise ValueError(f"{context}[{index}] must be a finite float32 value.")
            if isinstance(value, float) and not math.isfinite(value):
                raise ValueError(f"{context}[{index}] must be a finite float32 value.")
            if abs(value) > float32_max:
                raise ValueError(f"{context}[{index}] must fit float32.")

    @staticmethod
    def _validate_batch(items, context, maximum):
        try:
            values = list(items)
        except TypeError as exc:
            raise TypeError(f"{context} must be an iterable with 1 to {maximum} items.") from exc
        if not 1 <= len(values) <= maximum:
            raise ValueError(f"{context} must contain 1 to {maximum} items.")
        return values

    @staticmethod
    def _validate_k(value, context="k"):
        if isinstance(value, bool) or not isinstance(value, int) or not 1 <= value <= 10_000:
            raise ValueError(f"{context} must be an integer in 1..10000.")

    @staticmethod
    def _validate_max_distance(value, context="max_distance"):
        if isinstance(value, bool) or not isinstance(value, (int, float)) or abs(value) > 3.4028234663852886e38 or (isinstance(value, float) and not math.isfinite(value)):
            raise ValueError(f"{context} must be a finite float32 value.")

    @classmethod
    def _validate_filter(cls, filters, context="filters", allow_empty=True):
        if filters is None:
            if allow_empty:
                return
            raise ValueError(f"{context} are required.")
        if isinstance(filters, list):
            if not allow_empty and not filters:
                raise ValueError(f"{context} must not be empty.")
            for index, condition in enumerate(filters):
                label = f"{context}[{index}]"
                if not isinstance(condition, dict) or not isinstance(condition.get("key"), str) or not condition["key"]:
                    raise TypeError(f"{label} must include a non-empty string key.")
                if condition["key"] in {"__proto__", "constructor", "prototype"}:
                    raise ValueError(f"{label}.key is reserved.")
                op = condition.get("op")
                string_ops = {"contains", "prefix", "startsWith", "starts_with", "suffix", "endsWith", "ends_with"}
                if op not in ({"eq", "ne", "gt", "gte", "lt", "lte", "exists"} | string_ops):
                    raise ValueError(f"{label}.op is invalid.")
                if op != "exists" and "value" not in condition:
                    raise TypeError(f"{label} must include a value.")
                if op == "exists" and "value" in condition and not isinstance(condition["value"], bool):
                    raise TypeError(f"{label}.value must be a boolean when op is exists.")
                if op in string_ops and not isinstance(condition.get("value"), str):
                    raise TypeError(f"{label}.value must be a string when op is {op}.")
                if "value" in condition:
                    cls._validate_metadata({condition["key"]: condition["value"]}, label)
            return
        cls._validate_metadata(filters, context)
        if not allow_empty and not filters:
            raise ValueError(f"{context} must not be empty.")

    @classmethod
    def _validate_search_options(cls, options):
        if "filters" in options:
            cls._validate_filter(options["filters"])
        for key in ("includeVectors", "includeMetadata", "includeText", "skipCache"):
            if key in options and not isinstance(options[key], bool):
                raise TypeError(f"{key} must be a boolean.")

    def health(self):
        return self._request("GET", "/health")

    def stats(self):
        return self._request("GET", "/stats")

    def add(self, id, vector, metadata=None, text=None):
        self._validate_vector(vector)
        body = {"id": self._normalize_id(id), "vector": vector}
        if metadata is not None:
            self._validate_metadata(metadata)
            body["metadata"] = metadata
        if text is not None:
            if not isinstance(text, str):
                raise TypeError("text must be a string or None.")
            body["text"] = text
        return self._request("POST", "/api/vectors", body)

    def upsert(self, id, vector, metadata=None, text=None):
        self._validate_vector(vector)
        body = {"id": self._normalize_id(id), "vector": vector}
        if metadata is not None:
            self._validate_metadata(metadata)
            body["metadata"] = metadata
        if text is not None:
            if not isinstance(text, str):
                raise TypeError("text must be a string or None.")
            body["text"] = text
        return self._request("POST", "/api/vectors/upsert", body)

    def patch(self, id, *, vector=_UNSET, metadata=_UNSET, text=_UNSET, replace_metadata=_UNSET):
        item = {"id": self._normalize_id(id)}
        if vector is _UNSET and metadata is _UNSET and text is _UNSET:
            raise ValueError("At least one of vector, metadata, or text must be provided.")
        if vector is not _UNSET:
            self._validate_vector(vector)
            item["vector"] = vector
        if metadata is not _UNSET:
            if metadata is not None:
                self._validate_metadata(metadata)
            item["metadata"] = metadata
        if text is not _UNSET:
            if text is not None and not isinstance(text, str):
                raise TypeError("text must be a string or None.")
            item["text"] = text
        if replace_metadata is not _UNSET:
            if not isinstance(replace_metadata, bool):
                raise TypeError("replace_metadata must be a boolean.")
            if replace_metadata and metadata is _UNSET:
                raise ValueError("replace_metadata requires metadata.")
            item["replaceMetadata"] = replace_metadata
        return self._request("PATCH", "/api/vectors/patch", {"items": [item]})

    def patch_many(self, items):
        if not isinstance(items, (list, tuple)) or not items:
            raise ValueError("patch_many requires a non-empty sequence of patch items.")
        if len(items) > 100_000:
            raise ValueError("patch_many accepts at most 100,000 items.")
        normalized = []
        for index, record in enumerate(items):
            if not isinstance(record, dict):
                raise TypeError(f"patch_many item {index} must be a dictionary.")
            if not any(key in record for key in ("vector", "metadata", "text")):
                raise ValueError(f"patch_many item {index} must include vector, metadata, or text.")
            item = {"id": self._normalize_id(record.get("id"))}
            for key in ("vector", "metadata", "text"):
                if key in record:
                    if key == "vector":
                        self._validate_vector(record[key], f"patch_many item {index} vector")
                    if key == "metadata" and record[key] is not None:
                        self._validate_metadata(record[key], f"patch_many item {index} metadata")
                    if key == "text" and record[key] is not None and not isinstance(record[key], str):
                        raise TypeError(f"patch_many item {index} text must be a string or None.")
                    item[key] = record[key]
            if "replace_metadata" in record:
                replace = record["replace_metadata"]
                if not isinstance(replace, bool):
                    raise TypeError(f"patch_many item {index} replace_metadata must be a boolean.")
                if replace and "metadata" not in record:
                    raise ValueError(f"patch_many item {index} replace_metadata requires metadata.")
                item["replaceMetadata"] = replace
            normalized.append(item)
        return self._request("PATCH", "/api/vectors/patch", {"items": normalized})

    def add_many(self, vectors, upsert=False, threads=None):
        if not isinstance(upsert, bool):
            raise TypeError("upsert must be a boolean.")
        if threads is not None and (isinstance(threads, bool) or not isinstance(threads, int) or not 0 <= threads <= 64):
            raise ValueError("threads must be an integer in 0..64.")
        try:
            vectors = list(vectors)
        except TypeError as exc:
            raise TypeError("add_many expects an iterable of vector records.") from exc
        if not vectors or len(vectors) > 100_000:
            raise ValueError("add_many requires 1 to 100,000 vector records.")
        normalized = []
        expected_dim = None
        for index, record in enumerate(vectors):
            if not isinstance(record, dict):
                raise TypeError(f"vectors[{index}] must be a dictionary.")
            vector = record.get("vector")
            self._validate_vector(vector, f"vectors[{index}].vector")
            if expected_dim is None:
                expected_dim = len(vector)
            elif len(vector) != expected_dim:
                raise ValueError(f"vectors[{index}] has a different vector dimension.")
            if record.get("metadata") is not None:
                self._validate_metadata(record["metadata"], f"vectors[{index}].metadata")
            if record.get("text") is not None and not isinstance(record["text"], str):
                raise TypeError(f"vectors[{index}].text must be a string or None.")
            normalized.append({**record, "id": self._normalize_id(record.get("id"))})
        body = {"vectors": normalized}
        if threads is not None:
            body["threads"] = threads
        path = "/api/vectors/upsert" if upsert else "/api/vectors"
        return self._request("POST", path, body)

    def get(self, id, include_vector=True, include_metadata=True, include_text=False):
        for name, value in (("include_vector", include_vector), ("include_metadata", include_metadata), ("include_text", include_text)):
            if not isinstance(value, bool):
                raise TypeError(f"{name} must be a boolean.")
        vector_id = self._normalize_id(id)
        query = urlencode({"includeVector": str(include_vector).lower(), "includeMetadata": str(include_metadata).lower(), "includeText": str(include_text).lower()})
        return self._request("GET", f"/api/vectors/{quote(str(vector_id), safe='')}?{query}")

    def get_many(self, ids, include_vectors=True, include_metadata=True, include_text=False):
        ids = self._validate_batch(ids, "get_many IDs", 100_000)
        self._validate_search_options({"includeVectors": include_vectors, "includeMetadata": include_metadata, "includeText": include_text})
        return self._request("POST", "/api/vectors/get", {"ids": [self._normalize_id(id) for id in ids], "includeVectors": include_vectors, "includeMetadata": include_metadata, "includeText": include_text})

    def exists(self, id):
        vector_id = self._normalize_id(id)
        return self._request("GET", f"/api/vectors/{quote(str(vector_id), safe='')}/exists")

    def exists_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("exists_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/exists", {"ids": [self._normalize_id(id) for id in ids]})

    def delete(self, id):
        return self._request("DELETE", f"/api/vectors/{quote(str(self._normalize_id(id)), safe='')}")

    def delete_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("delete_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/delete", {"ids": [self._normalize_id(id) for id in ids]})

    def delete_by_filter(self, filters):
        self._validate_filter(filters, allow_empty=False)
        return self._request("POST", "/api/vectors/delete", {"filters": filters})

    def count(self, filters=None):
        if filters is None:
            return self._request("GET", "/api/vectors/count")
        self._validate_filter(filters)
        return self._request("POST", "/api/vectors/count", {"filters": filters})

    def search(self, query, k=10, **options):
        self._validate_vector(query, "query")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search", {"query": query, "k": k, **options})

    def search_metadata(self, filters=None, limit=100, include_vectors=False, include_metadata=True, include_text=False, offset=0):
        if isinstance(offset, bool) or not isinstance(offset, int) or not 0 <= offset <= (1 << 64) - 1:
            raise ValueError("search_metadata offset must be an unsigned 64-bit integer.")
        if isinstance(limit, bool) or not isinstance(limit, int) or not 1 <= limit <= 10_000:
            raise ValueError("search_metadata limit must be an integer in 1..10000.")
        if filters is None:
            filters = {}
        self._validate_filter(filters)
        self._validate_search_options({"includeVectors": include_vectors, "includeMetadata": include_metadata, "includeText": include_text})
        body = {"filters": filters, "offset": offset, "limit": limit, "includeVectors": include_vectors,
                "includeMetadata": include_metadata, "includeText": include_text}
        return self._request("POST", "/api/search/metadata", body)

    def search_batch(self, queries, k=10, **options):
        queries = self._validate_batch(queries, "search_batch queries", 10_000)
        self._validate_k(k)
        self._validate_search_options(options)
        for index, query in enumerate(queries):
            self._validate_vector(query, f"queries[{index}]")
        return self._request("POST", "/api/search/batch", {"queries": queries, "k": k, **options})

    def search_similar(self, ids, k=10, **options):
        ids = [self._normalize_id(value) for value in ids]
        if not 1 <= len(ids) <= 1_000:
            raise ValueError("search_similar requires 1 to 1,000 vector IDs.")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/similar", {**options, "ids": ids, "k": k})

    def search_radius(self, query, max_distance, **options):
        self._validate_vector(query, "query")
        self._validate_max_distance(max_distance)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/radius", {**options, "query": query, "maxDistance": max_distance})

    def search_radius_batch(self, queries, max_distance, **options):
        queries = self._validate_batch(queries, "search_radius_batch queries", 10_000)
        for index, query in enumerate(queries):
            self._validate_vector(query, f"queries[{index}]")
        self._validate_max_distance(max_distance)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/radius/batch", {**options, "queries": queries, "maxDistance": max_distance})

    def search_text(self, query, k=10, **options):
        if not isinstance(query, str):
            raise TypeError("query must be a string.")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/text", {"query": query, "k": k, **options})

    def search_text_batch(self, queries, k=10, **options):
        queries = self._validate_batch(queries, "search_text_batch queries", 1_000)
        if any(not isinstance(query, str) for query in queries):
            raise TypeError("search_text_batch queries must be strings.")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/text/batch", {**options, "queries": queries, "k": k})

    def search_hybrid(self, query, text, k=10, **options):
        if query is not None:
            self._validate_vector(query, "query")
        if text is not None and not isinstance(text, str):
            raise TypeError("text must be a string or None.")
        if query is None and not text:
            raise ValueError("Provide a query vector or non-empty text.")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/hybrid", {"query": query, "text": text, "k": k, **options})

    def search_hybrid_batch(self, queries, k=10, **options):
        queries = self._validate_batch(queries, "search_hybrid_batch queries", 1_000)
        if any(not isinstance(query, dict) for query in queries):
            raise TypeError("search_hybrid_batch queries must be dictionaries.")
        for index, query in enumerate(queries):
            vector = query.get("query")
            text = query.get("text")
            if vector is not None:
                self._validate_vector(vector, f"queries[{index}].query")
            if text is not None and not isinstance(text, str):
                raise TypeError(f"queries[{index}].text must be a string or None.")
            if vector is None and not text:
                raise ValueError(f"queries[{index}] needs a vector or non-empty text.")
        self._validate_k(k)
        self._validate_search_options(options)
        return self._request("POST", "/api/search/hybrid/batch", {**options, "queries": queries, "k": k})

    def search_relationships(self, **options):
        self._validate_search_options(options)
        return self._request("POST", "/api/search/relationships", options)

    def search_communities(self, **options):
        self._validate_search_options(options)
        return self._request("POST", "/api/search/communities", options)

    def distance(self, query, vectors, metric=None):
        self._validate_vector(query, "query")
        vectors = list(vectors)
        if len(vectors) > 10_000:
            raise ValueError("distance accepts at most 10,000 vectors.")
        for index, vector in enumerate(vectors):
            self._validate_vector(vector, f"vectors[{index}]")
            if len(vector) != len(query):
                raise ValueError(f"vectors[{index}] must match query dimension {len(query)}.")
        if metric is not None and (not isinstance(metric, str) or metric not in _VALID_METRICS):
            raise ValueError("metric is not supported.")
        body = {"query": query, "vectors": vectors}
        if metric is not None:
            body["metric"] = metric
        return self._request("POST", "/api/distance", body)

    def rerank(self, candidates, **options):
        candidates = list(candidates)
        if len(candidates) > 10_000:
            raise ValueError("rerank accepts at most 10,000 candidates.")
        method = options.get("method", options.get("rerankingMethod", options.get("rerankMethod")))
        lambda_value = options.get("lambda", options.get("rerankLambda"))
        weights = options.get("weights", options.get("rerankWeights"))
        k = options.get("k")
        if method is not None and method not in {"standard", "diversity", "weighted"}:
            raise ValueError("method must be standard, diversity, or weighted.")
        if lambda_value is not None and (isinstance(lambda_value, bool) or not isinstance(lambda_value, (int, float)) or not 0 <= lambda_value <= 1 or (isinstance(lambda_value, float) and not math.isfinite(lambda_value))):
            raise ValueError("lambda must be a finite number in [0, 1].")
        if k is not None:
            self._validate_k(k)
        if weights is not None:
            if not isinstance(weights, dict) or len(weights) > 1024:
                raise TypeError("weights must be a dictionary with at most 1,024 entries.")
            for key, value in weights.items():
                if not isinstance(key, str) or not key or isinstance(value, bool) or not isinstance(value, (int, float)) or abs(value) > 3.4028234663852886e38 or (isinstance(value, float) and not math.isfinite(value)):
                    raise ValueError("weights must have non-empty string keys and finite float32 values.")
        normalized = []
        for index, candidate in enumerate(candidates):
            if not isinstance(candidate, dict):
                raise TypeError(f"rerank candidate {index} must be a dictionary.")
            self._validate_max_distance(candidate.get("distance"), f"candidates[{index}].distance")
            normalized.append({**candidate, "id": self._normalize_id(candidate.get("id"))})
        return self._request("POST", "/api/rerank", {**options, "candidates": normalized})

    def save(self):
        return self._request("POST", "/api/admin/save", {})

    def checkpoint(self):
        return self._request("POST", "/api/admin/checkpoint", {})

    def compact(self):
        return self._request("POST", "/api/admin/compact", {})

    def rebuild(self):
        return self._request("POST", "/api/admin/rebuild", {})

    def configure_cache(self, max_entries=None, clear=False):
        if max_entries is not None:
            if isinstance(max_entries, bool) or not isinstance(max_entries, int) or not 0 <= max_entries <= 0xFFFFFFFF:
                raise ValueError("max_entries must be an integer in 0..4294967295.")
        if not isinstance(clear, bool):
            raise TypeError("clear must be a boolean.")
        body = {"clear": clear}
        if max_entries is not None:
            body["max_entries"] = max_entries
        return self._request("POST", "/api/admin/cache", body)

    def set_cache_capacity(self, max_entries):
        return self.configure_cache(max_entries=max_entries)

    def clear_cache(self):
        return self.configure_cache(clear=True)

    def set_metadata(self, id, metadata, update=False):
        if not isinstance(update, bool):
            raise TypeError("update must be a boolean.")
        self._validate_metadata(metadata)
        method = "PATCH" if update else "POST"
        return self._request(method, "/api/vectors/metadata", {"items": [{"id": self._normalize_id(id), "metadata": metadata}]})

    def set_metadata_many(self, items, update=False):
        if not isinstance(update, bool):
            raise TypeError("update must be a boolean.")
        if not isinstance(items, (list, tuple)) or not 1 <= len(items) <= 100_000:
            raise ValueError("set_metadata_many requires 1 to 100,000 items.")
        normalized = []
        for index, item in enumerate(items):
            if not isinstance(item, dict):
                raise TypeError(f"Metadata item {index} must be a dictionary.")
            self._validate_metadata(item.get("metadata"), f"items[{index}].metadata")
            normalized.append({"id": self._normalize_id(item.get("id")), "metadata": item["metadata"]})
        method = "PATCH" if update else "POST"
        return self._request(method, "/api/vectors/metadata", {"items": normalized})

    def get_metadata_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("get_metadata_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/metadata/get", {"ids": [self._normalize_id(value) for value in ids]})

    def delete_metadata_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("delete_metadata_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/metadata/delete", {"ids": [self._normalize_id(value) for value in ids]})

    def get_metadata(self, id):
        vector_id = self._normalize_id(id)
        return self._request("GET", f"/api/vectors/{quote(str(vector_id), safe='')}/metadata")

    def delete_metadata(self, id):
        vector_id = self._normalize_id(id)
        return self._request("DELETE", f"/api/vectors/{quote(str(vector_id), safe='')}/metadata")

    def get_text(self, id):
        vector_id = self._normalize_id(id)
        return self._request("GET", f"/api/vectors/{quote(str(vector_id), safe='')}/text")

    def set_text(self, id, text):
        if not isinstance(text, str):
            raise TypeError("text must be a string.")
        return self._request("POST", "/api/vectors/text", {"items": [{"id": self._normalize_id(id), "text": text}]})

    def set_text_many(self, items):
        if not isinstance(items, (list, tuple)) or not 1 <= len(items) <= 100_000:
            raise ValueError("set_text_many requires 1 to 100,000 items.")
        normalized = []
        for index, item in enumerate(items):
            if not isinstance(item, dict) or not isinstance(item.get("text"), str):
                raise TypeError(f"Text item {index} must contain a string text field.")
            normalized.append({"id": self._normalize_id(item.get("id")), "text": item["text"]})
        return self._request("POST", "/api/vectors/text", {"items": normalized})

    def get_text_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("get_text_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/text/get", {"ids": [self._normalize_id(value) for value in ids]})

    def delete_text_many(self, ids):
        ids = list(ids)
        if len(ids) > 100_000:
            raise ValueError("delete_text_many accepts at most 100,000 IDs.")
        return self._request("POST", "/api/vectors/text/delete", {"ids": [self._normalize_id(value) for value in ids]})

    def delete_text(self, id):
        vector_id = self._normalize_id(id)
        return self._request("DELETE", f"/api/vectors/{quote(str(vector_id), safe='')}/text")

    def export_ndjson(self, ids=None, filters=None, include_vectors=True, include_metadata=True, include_text=True):
        self._validate_search_options({"includeVectors": include_vectors, "includeMetadata": include_metadata, "includeText": include_text, **({"filters": filters} if filters is not None else {})})
        body = {"includeVectors": include_vectors, "includeMetadata": include_metadata, "includeText": include_text}
        if ids is not None:
            ids = [self._normalize_id(value) for value in ids]
            if len(ids) > 100_000:
                raise ValueError("export_ndjson accepts at most 100,000 IDs.")
            body["ids"] = ids
        if filters is not None:
            body["filters"] = filters
        return self._request("POST", "/api/vectors/export", body, raw_response=True)

    def export_vectors(self, ids=None, filters=None, include_vectors=True, include_metadata=True, include_text=True):
        ndjson = self.export_ndjson(ids, filters, include_vectors, include_metadata, include_text)
        return [json.loads(line) for line in ndjson.splitlines() if line.strip()]

    def import_ndjson(self, ndjson, upsert=False, threads=None):
        if not isinstance(ndjson, str):
            raise TypeError("import_ndjson expects an NDJSON string.")
        if not isinstance(upsert, bool):
            raise TypeError("upsert must be a boolean.")
        if threads is not None and (isinstance(threads, bool) or not isinstance(threads, int) or not 0 <= threads <= 64):
            raise ValueError("threads must be an integer in 0..64.")
        count = sum(bool(line.strip(" \t\r")) for line in ndjson.split("\n"))
        if count > 10_000:
            raise ValueError("import_ndjson accepts at most 10,000 records per request.")
        params = []
        if upsert:
            params.append("upsert=true")
        if threads is not None:
            params.append(f"threads={threads}")
        path = "/api/vectors/import" + ("?" + "&".join(params) if params else "")
        result = self._request("POST", path, ndjson, raw_body=True)
        if not isinstance(result, dict) or result.get("success") is not True or result.get("imported") != count:
            imported = result.get("imported", 0) if isinstance(result, dict) else 0
            raise NBaseError(f"Server imported {imported} of {count} NDJSON records.", payload=result)
        return result

    def import_vectors(self, records, upsert=False, threads=None):
        if not isinstance(records, (list, tuple)) or len(records) > 10_000:
            raise ValueError("import_vectors accepts at most 10,000 records.")
        lines = []
        expected_dim = None
        float32_max = 3.4028234663852886e38
        for index, record in enumerate(records):
            if not isinstance(record, dict):
                raise TypeError(f"import_vectors record {index} must be a dictionary.")
            item = {"id": self._normalize_id(record.get("id"))}
            vector = record.get("vector")
            if not isinstance(vector, (list, tuple)) or not vector:
                raise ValueError(f"import_vectors record {index} needs a non-empty vector.")
            for value in vector:
                if isinstance(value, bool) or not isinstance(value, (int, float)):
                    raise ValueError(f"import_vectors record {index} needs finite float32 vector values.")
                if isinstance(value, float) and not math.isfinite(value):
                    raise ValueError(f"import_vectors record {index} needs finite float32 vector values.")
                if abs(value) > float32_max:
                    raise ValueError(f"import_vectors record {index} needs finite float32 vector values.")
            if expected_dim is None:
                expected_dim = len(vector)
            elif len(vector) != expected_dim:
                raise ValueError(f"import_vectors record {index} has a different vector dimension.")
            item["vector"] = vector
            if "metadata" in record:
                metadata = record["metadata"]
                if not isinstance(metadata, dict):
                    raise TypeError(f"import_vectors record {index} metadata must be a dictionary.")
                for key, value in metadata.items():
                    if not isinstance(key, str):
                        raise TypeError(f"import_vectors record {index} metadata keys must be strings.")
                self._validate_metadata(metadata, f"import_vectors record {index} metadata")
                item["metadata"] = metadata
            if "text" in record:
                text = record["text"]
                if text is not None and not isinstance(text, str):
                    raise TypeError(f"import_vectors record {index} text must be a string or None.")
                item["text"] = text
            lines.append(json.dumps(item, separators=(",", ":"), ensure_ascii=False, allow_nan=False))
        return self.import_ndjson("\n".join(lines), upsert=upsert, threads=threads)

    def list_collections(self):
        return self._request("GET", "/api/collections")

    def get_collection(self, name):
        _validate_collection_name(name)
        return self._request("GET", f"/api/collections/{quote(name, safe='')}")

    def create_collection(self, name, dim=None, metric="cosine", cache_size=None, kind=None):
        _validate_collection_name(name)
        if kind is not None and kind not in {"vector", "table"}:
            raise ValueError(f"Unsupported kind: {kind!r}")
        effective_dim = 0 if (dim is None and kind == "table") else dim
        if isinstance(effective_dim, bool) or not isinstance(effective_dim, int) or not 0 <= effective_dim <= 65536:
            raise ValueError("dim must be an integer in 0..65536.")
        if kind == "table" and effective_dim != 0:
            raise ValueError("Table collections require dim == 0.")
        if kind == "vector" and effective_dim == 0:
            raise ValueError("Vector collections require dim >= 1.")
        if effective_dim > 0 and metric not in _VALID_METRICS:
            raise ValueError(f"Unsupported metric: {metric!r}")
        body = {"name": name, "dim": effective_dim}
        if kind is not None:
            body["kind"] = kind
        if effective_dim > 0:
            body["metric"] = metric
        if cache_size is not None:
            if isinstance(cache_size, bool) or not isinstance(cache_size, int) or cache_size < 0:
                raise ValueError("cache_size must be a non-negative integer.")
            body["cacheSize"] = cache_size
        return self._request("POST", "/api/collections", body)

    def create_table(self, name):
        """Create a vectorless relational/state table collection (dim=0)."""
        return self.create_collection(name, dim=0, kind="table")

    def delete_collection(self, name):
        _validate_collection_name(name)
        if name == "default":
            raise ValueError("Cannot delete the default collection.")
        return self._request("DELETE", f"/api/collections/{quote(name, safe='')}")

    def collection_exists(self, name):
        try:
            self.get_collection(name)
            return True
        except NBaseError as exc:
            if exc.status == 404:
                return False
            raise

    def ensure_collection(self, name, dim=None, metric="cosine", cache_size=None, kind=None):
        try:
            return self.get_collection(name)
        except NBaseError as exc:
            if exc.status == 404:
                return self.create_collection(name, dim=dim, metric=metric, cache_size=cache_size, kind=kind)
            raise

    def ensure_table(self, name):
        """Return existing table collection or create it with dim=0."""
        return self.ensure_collection(name, dim=0, kind="table")

    @staticmethod
    def _validate_row_pk(pk):
        if not isinstance(pk, str) or not pk or len(pk.encode("utf-8")) >= 256:
            raise ValueError("pk must be a non-empty string under 256 UTF-8 bytes.")

    def _require_named_collection(self):
        if not self.collection_name or self.collection_name == "default":
            raise ValueError("Table rows API requires selecting a named collection via client.collection(name).")

    def upsert_row(self, pk, fields=None, ttl_sec=None, if_absent=None, if_match=None, atomic_inc=None, replace_all=None):
        """Insert or update a row in a dim=0 table collection with optional CAS/TTL/atomic_inc."""
        self._require_named_collection()
        self._validate_row_pk(pk)
        body = {"pk": pk}
        if fields is not None:
            self._validate_metadata(fields, "fields")
            body["fields"] = fields
        if ttl_sec is not None:
            if isinstance(ttl_sec, bool) or not isinstance(ttl_sec, int) or ttl_sec < -1:
                raise ValueError("ttl_sec must be an integer >= -1.")
            body["ttl_sec"] = ttl_sec
        if if_absent is not None:
            if not isinstance(if_absent, bool):
                raise TypeError("if_absent must be a bool.")
            body["if_absent"] = if_absent
        if if_match is not None:
            if not isinstance(if_match, dict) or not isinstance(if_match.get("key"), str) or not if_match["key"] or "value" not in if_match:
                raise ValueError("if_match must be a dict with non-empty 'key' and 'value'.")
            self._validate_metadata({if_match["key"]: if_match["value"]}, "if_match")
            body["if_match"] = {"key": if_match["key"], "value": if_match["value"]}
        if atomic_inc is not None:
            self._validate_metadata(atomic_inc, "atomic_inc")
            for k, v in atomic_inc.items():
                if isinstance(v, bool) or not isinstance(v, (int, float)):
                    raise TypeError(f"atomic_inc.{k} must be numeric.")
            body["atomic_inc"] = atomic_inc
        if replace_all is not None:
            if not isinstance(replace_all, bool):
                raise TypeError("replace_all must be a bool.")
            body["replace_all"] = replace_all
        return self._request("POST", "/api/rows/upsert", body)

    def get_row(self, pk):
        self._require_named_collection()
        self._validate_row_pk(pk)
        return self._request("GET", f"/api/rows/{quote(pk, safe='')}")

    def delete_row(self, pk):
        self._require_named_collection()
        self._validate_row_pk(pk)
        return self._request("DELETE", f"/api/rows/{quote(pk, safe='')}")

    def list_rows(self, limit=None, offset=None, sort_by=None, sort_desc=None):
        self._require_named_collection()
        params = []
        if limit is not None:
            if isinstance(limit, bool) or not isinstance(limit, int) or not 0 <= limit <= 1000:
                raise ValueError("limit must be an integer in 0..1000.")
            params.append(("limit", str(limit)))
        if offset is not None:
            if isinstance(offset, bool) or not isinstance(offset, int) or offset < 0:
                raise ValueError("offset must be a non-negative integer.")
            params.append(("offset", str(offset)))
        if sort_by is not None:
            if not isinstance(sort_by, str) or not sort_by:
                raise ValueError("sort_by must be a non-empty string.")
            params.append(("sort_by", sort_by))
        if sort_desc is not None:
            if not isinstance(sort_desc, bool):
                raise TypeError("sort_desc must be a bool.")
            params.append(("sort_desc", "true" if sort_desc else "false"))
        qs = f"?{urlencode(params)}" if params else ""
        return self._request("GET", f"/api/rows{qs}")

    def query_rows(self, filter=None, sort_by=None, sort_desc=None, limit=None, offset=None):
        self._require_named_collection()
        body = {}
        if filter is not None:
            self._validate_filter(filter, "filter")
            body["filter"] = filter
        if sort_by is not None:
            if not isinstance(sort_by, str) or not sort_by:
                raise ValueError("sort_by must be a non-empty string.")
            body["sort_by"] = sort_by
        if sort_desc is not None:
            if not isinstance(sort_desc, bool):
                raise TypeError("sort_desc must be a bool.")
            body["sort_desc"] = sort_desc
        if limit is not None:
            if isinstance(limit, bool) or not isinstance(limit, int) or not 0 <= limit <= 1000:
                raise ValueError("limit must be an integer in 0..1000.")
            body["limit"] = limit
        if offset is not None:
            if isinstance(offset, bool) or not isinstance(offset, int) or offset < 0:
                raise ValueError("offset must be a non-negative integer.")
            body["offset"] = offset
        return self._request("POST", "/api/rows/query", body)

    def sweep_expired(self):
        self._require_named_collection()
        return self._request("POST", "/api/admin/sweep", {})

    # -- agent memory & MCP ------------------------------------------------

    def _memory_filter(self, category="", agent_id=""):
        filters = {"kind": "agent_memory"}
        if category:
            filters["category"] = category
        if agent_id:
            filters["agent_id"] = agent_id
        return filters

    def remember(self, id, text, vector=None, category="", agent_id="", metadata=None):
        """Store or update an agent memory record (`kind='agent_memory'`).

        Pass `vector` to create/upsert a new memory ID; omit `vector` to update
        the searchable text on an existing ID.
        """
        if not isinstance(text, str) or not text:
            raise ValueError("text must be a non-empty string.")
        if vector is not None:
            meta = dict(metadata) if isinstance(metadata, dict) else {}
            meta["kind"] = "agent_memory"
            if category:
                meta["category"] = category
            if agent_id:
                meta["agent_id"] = agent_id
            return self.upsert(id, vector, metadata=meta, text=text)
        return self.set_text(id, text)

    def recall(self, query, vector=None, k=5, category="", agent_id="", **options):
        """Recall agent memories via Hybrid RRF (with vector) or BM25 text search."""
        if not isinstance(query, str) or not query:
            raise ValueError("query must be a non-empty string.")
        opts = dict(options)
        opts["filters"] = self._memory_filter(category=category, agent_id=agent_id)
        opts.setdefault("include_metadata", True)
        opts.setdefault("include_text", True)
        if vector is not None:
            opts.setdefault("alpha", 0.5)
            opts.setdefault("rrf_k", 60)
            return self.search_hybrid(vector, query, k=k, **opts)
        return self.search_text(query, k=k, **opts)

    def list_memories(self, limit=20, offset=0, category="", agent_id=""):
        """List stored agent memories (`kind='agent_memory'`) with pagination."""
        return self.search_metadata(
            filters=self._memory_filter(category=category, agent_id=agent_id),
            limit=limit,
            offset=offset,
            include_metadata=True,
            include_text=True,
        )

    def forget(self, id):
        """Delete an agent memory record by ID."""
        return self.delete(id)

    def mcp_config(self, command="nbase-mcp", server_name="nbase"):
        """Return a ready-to-paste `mcpServers` config dict for coding agents."""
        args = ["--url", self.url]
        if self.api_key:
            args.extend(["--api-key", self.api_key])
        return {"mcpServers": {server_name: {"command": command, "args": args}}}

    def close(self):
        """Provided for parity with clients that own persistent connections."""
        return None

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        self.close()
