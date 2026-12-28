"""Dependency-free unit and mock-HTTP tests for the nbase Python SDK."""

import json
import math
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from nbase import NBaseClient, NBaseError

MAX_UINT64 = (1 << 64) - 1
MAX_INT64 = (1 << 63) - 1
MIN_INT64 = -(1 << 63)


class _MockServer:
    def __init__(self, responder):
        self.requests = []
        outer = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                self._handle()

            def do_POST(self):
                self._handle()

            def do_PATCH(self):
                self._handle()

            def do_DELETE(self):
                self._handle()

            def _handle(self):
                length = int(self.headers.get("Content-Length", "0"))
                raw_body = self.rfile.read(length).decode("utf-8") if length else ""
                outer.requests.append({
                    "method": self.command,
                    "path": self.path,
                    "headers": {k.lower(): v for k, v in self.headers.items()},
                    "body": raw_body,
                })
                status, headers, payload = responder(self.command, self.path, raw_body)
                self.send_response(status)
                for key, value in headers.items():
                    self.send_header(key, value)
                self.end_headers()
                if payload:
                    self.wfile.write(payload.encode("utf-8"))

            def log_message(self, format, *args):
                return

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self._thread = threading.Thread(
            target=self._server.serve_forever,
            kwargs={"poll_interval": 0.05},
            daemon=True,
        )

    def __enter__(self):
        self._thread.start()
        host, port = self._server.server_address
        self.base_url = f"http://{host}:{port}"
        return self

    def __exit__(self, *_exc):
        self._server.shutdown()
        self._server.server_close()
        self._thread.join(timeout=2)


class NBaseClientTests(unittest.TestCase):
    def test_local_validation(self):
        client = NBaseClient("http://127.0.0.1:1")

        for bad_id in (True, -1, 1.5, MAX_UINT64 + 1, "not-a-number", str(MAX_UINT64 + 1)):
            with self.assertRaises((TypeError, ValueError)):
                client.exists(bad_id)

        for bad_vec in ([], [True], [math.nan], [math.inf], [1e39]):
            with self.assertRaises((TypeError, ValueError)):
                client.add(1, bad_vec)

        for bad_meta in (
            {"": 1},
            {"__proto__": 1},
            {"constructor": "x"},
            {"prototype": True},
            {"nested": {"a": 1}},
            {"over": MAX_INT64 + 1},
            {"under": MIN_INT64 - 1},
            {"nan": math.nan},
        ):
            with self.assertRaises((TypeError, ValueError)):
                client.add(1, [1.0, 2.0], metadata=bad_meta)

        with self.assertRaises(ValueError):
            client.delete_by_filter({})
        with self.assertRaises(ValueError):
            client.delete_by_filter([])
        with self.assertRaises(ValueError):
            client.search([1.0, 2.0], k=0)
        with self.assertRaises(ValueError):
            client.search([1.0, 2.0], k=5, filters=[{"key": "tag", "op": "regex", "value": "a"}])
        with self.assertRaises(TypeError):
            client.search([1.0, 2.0], k=5, filters=[{"key": "tag", "op": "prefix", "value": 123}])
        with self.assertRaises(TypeError):
            client.search([1.0, 2.0], k=5, filters=[{"key": "tag", "op": "suffix", "value": False}])
        with self.assertRaises(TypeError):
            client.search([1.0, 2.0], k=5, filters=[{"key": "tag", "op": "exists", "value": "yes"}])
        with self.assertRaises(ValueError):
            client.search_radius([1.0, 2.0], math.inf)

        for bad_offset in (True, -1, MAX_UINT64 + 1):
            with self.assertRaises(ValueError):
                client.search_metadata({}, offset=bad_offset)
        with self.assertRaises(ValueError):
            client.search_metadata({}, limit=0)

        with self.assertRaises(ValueError):
            client.patch(1)
        with self.assertRaises(ValueError):
            client.patch(1, vector=[1.0, 2.0], replace_metadata=True)
        with self.assertRaises(ValueError):
            client.distance([1.0, 2.0], [[1.0, 2.0, 3.0]])
        with self.assertRaises(ValueError):
            client.distance([1.0, 2.0], [[1.0, 2.0]], metric="bogus")
        with self.assertRaises(ValueError):
            client.rerank([{"id": 1, "distance": 0.1}], method="bad")
        with self.assertRaises(ValueError):
            client.rerank([{"id": 1, "distance": 0.1}], **{ "lambda": 1.5 })
        with self.assertRaises(ValueError):
            client.configure_cache(max_entries=-1)
        with self.assertRaises(ValueError):
            client.import_vectors([{"id": 1, "vector": [1.0, 2.0]}, {"id": 2, "vector": [1.0, 2.0, 3.0]}])
        with self.assertRaises(TypeError):
            client.import_ndjson(123)

    def test_uint64_ids_filters_and_offset(self):
        def responder(_method, path, _body):
            if path == "/api/vectors/get":
                return 200, {"Content-Type": "application/json"}, json.dumps({
                    "vectors": [{
                        "id": MAX_UINT64,
                        "vector": [0.5, 0.25],
                        "metadata": {"big": MAX_INT64, "neg": MIN_INT64, "small": 7},
                    }]
                })
            if path == "/api/search/metadata":
                return 200, {"Content-Type": "application/json"}, json.dumps({
                    "total": 2,
                    "offset": MAX_UINT64 - 5,
                    "limit": 10,
                    "ids": [1, MAX_UINT64],
                    "vectors": [{"id": MAX_UINT64}],
                })
            return 404, {"Content-Type": "application/json"}, '{"error":"not found"}'

        with _MockServer(responder) as srv, NBaseClient(srv.base_url, api_key="secret-key") as client:
            got = client.get_many([MAX_UINT64, "1"])
            self.assertEqual(srv.requests[0]["headers"]["authorization"], "Bearer secret-key")
            self.assertEqual(got["vectors"][0]["id"], MAX_UINT64)
            self.assertEqual(got["vectors"][0]["metadata"]["big"], MAX_INT64)
            self.assertEqual(got["vectors"][0]["metadata"]["neg"], MIN_INT64)

            meta_res = client.search_metadata(
                filters=[
                    {"key": "title", "op": "prefix", "value": "vec"},
                    {"key": "title", "op": "startsWith", "value": "v"},
                    {"key": "title", "op": "starts_with", "value": "v"},
                    {"key": "ext", "op": "suffix", "value": ".bin"},
                    {"key": "ext", "op": "endsWith", "value": "in"},
                    {"key": "ext", "op": "ends_with", "value": "n"},
                    {"key": "note", "op": "exists"},
                ],
                limit=10,
                include_text=True,
                offset=MAX_UINT64 - 5,
            )
            self.assertEqual(meta_res["ids"], [1, MAX_UINT64])
            sent = json.loads(srv.requests[1]["body"])
            self.assertEqual(sent["offset"], MAX_UINT64 - 5)
            self.assertEqual(sent["includeText"], True)

    def test_patch_search_ndjson_redirects_and_errors(self):
        def responder(_method, path, _body):
            if path == "/redirect-target":
                return 200, {"Content-Type": "application/json"}, '{"status":"ok"}'
            if path == "/health":
                return 302, {"Location": "/redirect-target"}, ""
            if path == "/api/vectors/export":
                return (
                    200,
                    {"Content-Type": "application/x-ndjson"},
                    f'{{"id":1,"vector":[1,0],"metadata":{{"k":"v"}},"text":"hello"}}\n{{"id":{MAX_UINT64},"vector":[0,1]}}\n',
                )
            if path.startswith("/api/vectors/import"):
                imported = 2 if "upsert=true" in path else 1
                return 200, {"Content-Type": "application/json"}, json.dumps({"success": True, "imported": imported})
            if path == "/api/vectors":
                return 409, {"Content-Type": "application/json"}, '{"error":"duplicate id","partial":true,"vectors_written":1}'
            return 200, {"Content-Type": "application/json"}, '{"ok":true}'

        with _MockServer(responder) as srv, NBaseClient(srv.base_url, api_key="secret-key") as client:
            with self.assertRaises(NBaseError) as redirect_ctx:
                client.health()
            self.assertEqual(redirect_ctx.exception.status, 302)
            self.assertFalse(any(req["path"] == "/redirect-target" for req in srv.requests))

            client.patch(MAX_UINT64, metadata={"a": 1}, text=None, replace_metadata=True)
            patch_body = json.loads(srv.requests[1]["body"])
            self.assertEqual(patch_body["items"][0]["id"], MAX_UINT64)
            self.assertIsNone(patch_body["items"][0]["text"])
            self.assertTrue(patch_body["items"][0]["replaceMetadata"])

            client.add_many([{"id": 1, "vector": [1.0, 0.0]}, {"id": MAX_UINT64, "vector": [0.0, 1.0]}], upsert=True, threads=2)
            client.patch_many([{"id": 1, "metadata": {"x": 2}, "replace_metadata": True}])
            client.set_metadata_many([{"id": 1, "metadata": {"x": 3}}], update=True)
            client.get_metadata_many([1, MAX_UINT64])
            client.delete_metadata_many([1])
            client.set_text_many([{"id": 1, "text": "doc"}])
            client.get_text_many([1, MAX_UINT64])
            client.delete_text_many([1])
            client.exists_many([1, MAX_UINT64])
            client.delete_many([1])
            client.delete_by_filter({"x": 3})

            client.search([1.0, 0.0], k=5, filters=[{"key": "tag", "op": "prefix", "value": "a"}], skipCache=True)
            client.search_batch([[1.0, 0.0]], k=3, maxDistance=0.5)
            client.search_similar([1, MAX_UINT64], k=4, metric="cosine")
            client.search_radius([1.0, 0.0], 0.75)
            client.search_radius_batch([[1.0, 0.0]], 0.75)
            client.search_text("hello", k=5)
            client.search_text_batch(["hello"], k=5)
            client.search_hybrid(None, "hello", k=5)
            client.search_hybrid_batch([{"query": [1.0, 0.0], "text": None}], k=5)
            client.search_relationships(kNeighbors=2)
            client.search_communities()
            client.distance([1.0, 0.0], [[0.0, 1.0]], metric="euclidean")
            client.rerank([{"id": MAX_UINT64, "distance": 0.2}], method="weighted", weights={"score": 1.5}, k=1)
            client.configure_cache(max_entries=128, clear=True)

            exported = client.export_vectors(ids=[1, MAX_UINT64])
            self.assertEqual(len(exported), 2)
            self.assertEqual(exported[0]["id"], 1)
            self.assertEqual(exported[1]["id"], MAX_UINT64)

            imported = client.import_vectors(
                [
                    {"id": 1, "vector": [1.0, 0.0], "metadata": {"k": "v"}, "text": "hello"},
                    {"id": MAX_UINT64, "vector": [0.0, 1.0], "text": None},
                ],
                upsert=True,
                threads=2,
            )
            self.assertEqual(imported["imported"], 2)
            import_req = next(req for req in srv.requests if req["path"].startswith("/api/vectors/import"))
            self.assertEqual(import_req["headers"]["content-type"], "application/x-ndjson")
            self.assertEqual(import_req["path"], "/api/vectors/import?upsert=true&threads=2")

            with self.assertRaises(NBaseError) as mismatch_ctx:
                client.import_ndjson('{"id":1,"vector":[1,0]}\n{"id":2,"vector":[0,1]}\n')
            self.assertEqual(mismatch_ctx.exception.payload["imported"], 1)

            with self.assertRaises(NBaseError) as err_ctx:
                client.add(1, [1.0, 0.0])
            self.assertEqual(err_ctx.exception.status, 409)
            self.assertEqual(str(err_ctx.exception), "duplicate id")
            self.assertTrue(err_ctx.exception.payload["partial"])
            self.assertEqual(err_ctx.exception.payload["vectors_written"], 1)

    def test_multi_collection_crud_and_scoping(self):
        def responder(method, path, _body):
            return 200, {"Content-Type": "application/json"}, json.dumps({"ok": True, "method": method, "path": path})

        with _MockServer(responder) as srv:
            client = NBaseClient(srv.base_url, api_key="secret")
            client.list_collections()
            client.create_collection("qwen3", 1024, metric="cosine", cache_size=128)
            client.get_collection("qwen3")
            client.delete_collection("qwen3")

            scoped = client.collection("qwen3")
            scoped.stats()
            scoped.search([1.0, 0.0], 3)
            scoped.health()
            scoped.list_collections()

            self.assertEqual(
                [f"{r['method']} {r['path']}" for r in srv.requests],
                [
                    "GET /api/collections",
                    "POST /api/collections",
                    "GET /api/collections/qwen3",
                    "DELETE /api/collections/qwen3",
                    "GET /api/collections/qwen3/stats",
                    "POST /api/collections/qwen3/search",
                    "GET /health",
                    "GET /api/collections",
                ],
            )
            with self.assertRaises(ValueError):
                client.collection("")
            with self.assertRaises(ValueError):
                client.collection("../bad")
            with self.assertRaises(ValueError):
                client.create_collection("valid", -1)
            with self.assertRaises(ValueError):
                client.create_collection("valid", 4, kind="table")
            with self.assertRaises(ValueError):
                client.create_collection("valid", 0, kind="vector")
            with self.assertRaises(ValueError):
                client.create_collection("valid", 8, metric="invalid")
            with self.assertRaises(ValueError):
                client.create_collection("valid", 8, cache_size=-1)
            with self.assertRaises(ValueError):
                client.delete_collection("default")

        existing = {"qwen3"}

        def responder_exists(method, path, _body):
            if method == "GET" and path.startswith("/api/collections/"):
                name = path.split("/", 3)[3]
                if name in existing:
                    return 200, {"Content-Type": "application/json"}, json.dumps({"name": name, "dim": 128})
                return 404, {"Content-Type": "application/json"}, json.dumps({"error": "not found"})
            if method == "POST" and path == "/api/collections":
                existing.add("new_col")
                return 201, {"Content-Type": "application/json"}, json.dumps({"name": "new_col", "dim": 64})
            return 200, {"Content-Type": "application/json"}, json.dumps({"ok": True})

        with _MockServer(responder_exists) as srv:
            client = NBaseClient(srv.base_url, api_key="secret")
            self.assertTrue(client.collection_exists("qwen3"))
            self.assertFalse(client.collection_exists("new_col"))
            self.assertEqual(client.ensure_collection("new_col", 64)["name"], "new_col")
            self.assertEqual(client.ensure_collection("new_col", 64)["name"], "new_col")
            self.assertEqual(sum(1 for r in srv.requests if r["method"] == "POST"), 1)

    def test_agent_memory_and_mcp_config(self):
        def responder(method, path, _body):
            return 200, {"Content-Type": "application/json"}, json.dumps({"ok": True, "method": method, "path": path})

        with _MockServer(responder) as srv:
            client = NBaseClient(srv.base_url, api_key="secret")
            client.remember(101, "Prefers C11", vector=[1.0, 0.0], category="pref", agent_id="codex")
            client.remember(101, "Updated text")
            client.recall("C11", k=3, category="pref")
            client.recall("C11", vector=[1.0, 0.0], k=3, agent_id="codex")
            client.list_memories(limit=10, offset=0, category="pref", agent_id="codex")
            client.forget(101)

            cfg = client.mcp_config()
            self.assertEqual(
                cfg["mcpServers"]["nbase"],
                {"command": "nbase-mcp", "args": ["--url", srv.base_url, "--api-key", "secret"]},
            )
            self.assertEqual(
                [f"{r['method']} {r['path']}" for r in srv.requests],
                [
                    "POST /api/vectors/upsert",
                    "POST /api/vectors/text",
                    "POST /api/search/text",
                    "POST /api/search/hybrid",
                    "POST /api/search/metadata",
                    "DELETE /api/vectors/101",
                ],
            )
            self.assertEqual(json.loads(srv.requests[0]["body"])["metadata"]["kind"], "agent_memory")
            self.assertEqual(json.loads(srv.requests[0]["body"])["metadata"]["category"], "pref")
            self.assertEqual(json.loads(srv.requests[2]["body"])["filters"], {"kind": "agent_memory", "category": "pref"})
            self.assertEqual(json.loads(srv.requests[3]["body"])["filters"], {"kind": "agent_memory", "agent_id": "codex"})
            self.assertEqual(json.loads(srv.requests[3]["body"])["alpha"], 0.5)
            self.assertEqual(
                json.loads(srv.requests[4]["body"])["filters"],
                {"kind": "agent_memory", "category": "pref", "agent_id": "codex"},
            )

    def test_table_collections_and_rows_api(self):
        def responder(method, path, _body):
            if method == "GET" and path == "/api/collections/kv_auto":
                return 404, {"Content-Type": "application/json"}, json.dumps({"error": "not found"})
            return 200, {"Content-Type": "application/json"}, json.dumps({"success": True, "method": method, "path": path})

        with _MockServer(responder) as srv:
            client = NBaseClient(srv.base_url, api_key="secret")
            client.create_collection("kv_state", 0)
            client.create_table("sessions")
            client.ensure_table("kv_auto")

            tbl = client.collection("kv_state")
            tbl.upsert_row(
                "user:1",
                {"role": "admin", "version": 1, "hits": 5},
                ttl_sec=60,
                if_absent=True,
                if_match={"key": "version", "value": 1},
                atomic_inc={"version": 1, "hits": 2},
                replace_all=False,
            )
            tbl.get_row("user:1")
            tbl.list_rows(limit=10, offset=0, sort_by="hits", sort_desc=True)
            tbl.query_rows(filter=[{"key": "hits", "op": "gte", "value": 5}], sort_by="hits", sort_desc=True, limit=5, offset=0)
            tbl.sweep_expired()
            tbl.delete_row("user:1")

            self.assertEqual(
                [f"{r['method']} {r['path']}" for r in srv.requests],
                [
                    "POST /api/collections",
                    "POST /api/collections",
                    "GET /api/collections/kv_auto",
                    "POST /api/collections",
                    "POST /api/collections/kv_state/rows/upsert",
                    "GET /api/collections/kv_state/rows/user%3A1",
                    "GET /api/collections/kv_state/rows?limit=10&offset=0&sort_by=hits&sort_desc=true",
                    "POST /api/collections/kv_state/rows/query",
                    "POST /api/collections/kv_state/admin/sweep",
                    "DELETE /api/collections/kv_state/rows/user%3A1",
                ],
            )
            self.assertEqual(json.loads(srv.requests[0]["body"]), {"name": "kv_state", "dim": 0})
            self.assertEqual(json.loads(srv.requests[1]["body"]), {"name": "sessions", "dim": 0, "kind": "table"})
            self.assertEqual(
                json.loads(srv.requests[4]["body"]),
                {
                    "pk": "user:1",
                    "fields": {"role": "admin", "version": 1, "hits": 5},
                    "ttl_sec": 60,
                    "if_absent": True,
                    "if_match": {"key": "version", "value": 1},
                    "atomic_inc": {"version": 1, "hits": 2},
                    "replace_all": False,
                },
            )
            with self.assertRaises(ValueError):
                client.upsert_row("user:1", {})
            with self.assertRaises(ValueError):
                tbl.upsert_row("", {})
            with self.assertRaises(ValueError):
                tbl.upsert_row("a" * 256, {})
            with self.assertRaises(TypeError):
                tbl.upsert_row("u", {}, atomic_inc={"bad": True})
            with self.assertRaises(ValueError):
                tbl.upsert_row("u", {}, ttl_sec=-2)


if __name__ == "__main__":
    unittest.main()
