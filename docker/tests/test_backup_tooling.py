"""Dependency-free automated tests for docker/{backup_manifest,backup,restore,verify}.py."""

from __future__ import annotations

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest import mock
from urllib.parse import parse_qs, urlsplit

DOCKER_DIR = Path(__file__).resolve().parent.parent
if str(DOCKER_DIR) not in sys.path:
    sys.path.insert(0, str(DOCKER_DIR))

import backup  # noqa: E402
import backup_manifest  # noqa: E402
import restore  # noqa: E402
import verify  # noqa: E402


MAX_UINT64 = (1 << 64) - 1
MIN_INT64 = -(1 << 63)
MAX_INT64 = (1 << 63) - 1


class _StatefulMockServer:
    """Thread-safe stateful HTTP mock mimicking nbased backup/restore endpoints."""

    def __init__(
        self,
        dim: int = 3,
        metric: str = "cosine",
        version: str = "1.26.0",
        api_key: str = "",
    ) -> None:
        self.dim = dim
        self.metric = metric
        self.version = version
        self.api_key = api_key
        self.records: dict[int, dict] = {}
        self.requests: list[dict] = []
        self.lock = threading.Lock()
        self.override_handler = None

        outer = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:
                self._dispatch()

            def do_POST(self) -> None:
                self._dispatch()

            def log_message(self, format: str, *args) -> None:  # noqa: A002
                return

            def _send(self, status: int, headers: dict[str, str], body: bytes) -> None:
                self.send_response(status)
                for key, val in headers.items():
                    self.send_header(key, val)
                self.end_headers()
                if body:
                    self.wfile.write(body)

            def _dispatch(self) -> None:
                length = int(self.headers.get("Content-Length", "0"))
                raw_body = self.rfile.read(length) if length > 0 else b""
                parsed = urlsplit(self.path)
                req_info = {
                    "method": self.command,
                    "path": self.path,
                    "route": parsed.path,
                    "query": parse_qs(parsed.query),
                    "headers": {k.lower(): v for k, v in self.headers.items()},
                    "body": raw_body.decode("utf-8", "replace"),
                }
                with outer.lock:
                    outer.requests.append(req_info)
                    if outer.api_key:
                        auth = req_info["headers"].get("authorization", "")
                        if auth != f"Bearer {outer.api_key}":
                            self._send(
                                401,
                                {"Content-Type": "application/json"},
                                b'{"error":"unauthorized"}',
                            )
                            return

                if outer.override_handler is not None:
                    override = outer.override_handler(req_info)
                    if override is not None:
                        status, headers, body = override
                        if isinstance(body, str):
                            body = body.encode("utf-8")
                        self._send(status, headers, body)
                        return

                with outer.lock:
                    status, headers, body = outer._handle_default(req_info)
                self._send(status, headers, body)

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.base_url = f"http://127.0.0.1:{self._server.server_port}"
        self._thread = threading.Thread(target=self._server.serve_forever, daemon=True)
        self._thread.start()

    def _handle_default(self, req: dict) -> tuple[int, dict[str, str], bytes]:
        route = req["route"]
        method = req["method"]
        if method == "GET" and route == "/health":
            payload = {"status": "ok", "version": self.version}
            return 200, {"Content-Type": "application/json"}, json.dumps(payload).encode()

        if method == "GET" and route == "/stats":
            payload = {
                "active_vectors": len(self.records),
                "dim": self.dim,
                "metric": self.metric,
            }
            return 200, {"Content-Type": "application/json"}, json.dumps(payload).encode()

        if method == "GET" and route == "/api/vectors":
            offset = int(req["query"].get("offset", ["0"])[0])
            limit = int(req["query"].get("limit", ["100"])[0])
            ordered_ids = sorted(self.records.keys())
            page_ids = [str(vid) for vid in ordered_ids[offset : offset + limit]]
            payload = {"ids": page_ids, "total": len(ordered_ids), "offset": offset}
            return 200, {"Content-Type": "application/json"}, json.dumps(payload).encode()

        if method == "POST" and route == "/api/vectors/export":
            data = json.loads(req["body"])
            lines = []
            for raw_id in data["ids"]:
                vid = int(raw_id)
                rec = self.records.get(vid)
                if rec is not None:
                    out = {"id": str(vid), "vector": rec["vector"]}
                    if rec.get("metadata"):
                        out["metadata"] = rec["metadata"]
                    if rec.get("text") is not None:
                        out["text"] = rec["text"]
                    lines.append(json.dumps(out, separators=(",", ":")))
            ndjson = ("\n".join(lines) + ("\n" if lines else "")).encode("utf-8")
            return 200, {"Content-Type": "application/x-ndjson"}, ndjson

        if method == "POST" and route == "/api/vectors/exists":
            data = json.loads(req["body"])
            results = []
            existing = 0
            for raw_id in data["ids"]:
                vid = int(raw_id)
                present = vid in self.records
                if present:
                    existing += 1
                results.append({"id": vid, "exists": present})
            payload = {"success": True, "existingCount": existing, "results": results}
            return 200, {"Content-Type": "application/json"}, json.dumps(payload).encode()

        if method == "POST" and route == "/api/vectors/import":
            upsert = req["query"].get("upsert", ["false"])[0] == "true"
            lines = [ln for ln in req["body"].splitlines() if ln.strip()]
            parsed_records = []
            for ln in lines:
                rec = json.loads(ln)
                vid = int(rec["id"])
                if not upsert and vid in self.records:
                    return (
                        409,
                        {"Content-Type": "application/json"},
                        b'{"error":"duplicate id"}',
                    )
                parsed_records.append((vid, rec))
            for vid, rec in parsed_records:
                self.records[vid] = {
                    "vector": list(rec["vector"]),
                    "metadata": dict(rec.get("metadata", {})),
                    "text": rec.get("text"),
                }
            payload = {"success": True, "imported": len(parsed_records)}
            return 200, {"Content-Type": "application/json"}, json.dumps(payload).encode()

        return 404, {"Content-Type": "application/json"}, b'{"error":"not found"}'

    def close(self) -> None:
        self._server.shutdown()
        self._server.server_close()
        self._thread.join(timeout=5)


def _run_script(script: str, args: list[str], env: dict[str, str] | None = None) -> subprocess.CompletedProcess:
    merged_env = os.environ.copy()
    merged_env.pop("NBASE_API_KEY", None)
    if env:
        merged_env.update(env)
    return subprocess.run(
        [sys.executable, str(DOCKER_DIR / script), *args],
        capture_output=True,
        text=True,
        env=merged_env,
        timeout=30,
    )


class ManifestTests(unittest.TestCase):
    def test_normalize_base_url_validation(self) -> None:
        self.assertEqual(backup_manifest.normalize_base_url("http://127.0.0.1:1307/"), "http://127.0.0.1:1307")
        self.assertEqual(backup_manifest.normalize_base_url("https://db.example.com"), "https://db.example.com")
        for bad in (
            "",
            "ftp://127.0.0.1:1307",
            "http://user:pass@127.0.0.1:1307",
            "http://127.0.0.1:1307?foo=1",
            "http://127.0.0.1:1307#frag",
            "http://127.0.0.1:1307 extra",
            "http://127.0.0.1:70000",
        ):
            with self.assertRaises(ValueError, msg=f"expected failure for {bad!r}"):
                backup_manifest.normalize_base_url(bad)

    def test_load_manifest_rejects_corrupt_fields(self) -> None:
        valid = {
            "format": "nbase-ndjson-backup",
            "format_version": 1,
            "created_at": "2026-12-15T12:00:00+00:00",
            "server_version": "1.26.0",
            "dimension": 3,
            "metric": "cosine",
            "vectors": 2,
            "sha256": "a" * 64,
        }
        with tempfile.TemporaryDirectory() as tmp:
            mpath = Path(tmp) / "test.ndjson.manifest.json"
            mpath.write_text(json.dumps(valid), encoding="utf-8")
            self.assertEqual(backup_manifest.load_manifest(mpath)["vectors"], 2)

            bad_cases = [
                {**valid, "format": "wrong"},
                {**valid, "format_version": True},
                {**valid, "created_at": "not-a-timestamp"},
                {**valid, "dimension": 0},
                {**valid, "vectors": -1},
                {**valid, "metric": ""},
                {**valid, "sha256": "z" * 64},
                {**valid, "server_version": 123},
            ]
            for idx, case in enumerate(bad_cases):
                mpath.write_text(json.dumps(case), encoding="utf-8")
                with self.assertRaises(ValueError, msg=f"case {idx}"):
                    backup_manifest.load_manifest(mpath)

            mpath.write_bytes(b"{}" * 40000)
            with self.assertRaises(ValueError):
                backup_manifest.load_manifest(mpath)


class BackupVerifyRestoreEndToEndTests(unittest.TestCase):
    def test_full_roundtrip_backup_verify_restore_and_upsert(self) -> None:
        source = _StatefulMockServer(dim=3, metric="cosine", version="1.26.0", api_key="top-secret")
        target = _StatefulMockServer(dim=3, metric="euclidean", version="1.24.0", api_key="top-secret")
        try:
            source.records = {
                0: {
                    "vector": [1.0, 0.0, 0.0],
                    "metadata": {"min": MIN_INT64, "flag": True, "score": 0.5, "tag": "zero"},
                    "text": "hello zero",
                },
                42: {
                    "vector": [0.0, 1.0, 0.0],
                    "metadata": {},
                    "text": None,
                },
                MAX_UINT64: {
                    "vector": [0.0, 0.0, 1.0],
                    "metadata": {"max": MAX_INT64, "label": "edge-max"},
                    "text": "unicode tieng Viet",
                },
            }

            with tempfile.TemporaryDirectory() as tmp:
                bdir = Path(tmp) / "backups"
                env = {"NBASE_API_KEY": "top-secret"}

                b_res = _run_script("backup.py", [source.base_url, str(bdir)], env=env)
                self.assertEqual(b_res.returncode, 0, b_res.stderr)
                ndjson_files = list(bdir.glob("nbase-*.ndjson"))
                self.assertEqual(len(ndjson_files), 1)
                backup_file = ndjson_files[0]
                sidecar = backup_manifest.manifest_path(backup_file)
                self.assertTrue(sidecar.is_file())
                manifest = backup_manifest.load_manifest(sidecar)
                self.assertEqual(manifest["vectors"], 3)
                self.assertEqual(manifest["dimension"], 3)
                self.assertEqual(manifest["metric"], "cosine")
                self.assertEqual(manifest["server_version"], "1.26.0")

                # Verify valid backup + manifest
                v_res = _run_script("verify.py", [str(backup_file)])
                self.assertEqual(v_res.returncode, 0, v_res.stderr)
                self.assertIn("Verified 3 records · 3 dimensions", v_res.stdout)

                # Restore to clean target (add mode) with differing version/metric emits warnings cleanly
                r_res = _run_script("restore.py", [target.base_url, str(backup_file)], env=env)
                self.assertEqual(r_res.returncode, 0, r_res.stderr)
                self.assertIn("Warning: backup came from nbase 1.26.0", r_res.stderr)
                self.assertIn("Warning: backup metric is cosine", r_res.stderr)
                self.assertEqual(target.records, source.records)

                # Repeating add-mode restore detects conflicts cleanly without calling /import
                before_reqs = len(target.requests)
                c_res = _run_script("restore.py", [target.base_url, str(backup_file)], env=env)
                self.assertEqual(c_res.returncode, 6, c_res.stderr)
                new_routes = [req["route"] for req in target.requests[before_reqs:]]
                self.assertNotIn("/api/vectors/import", new_routes)

                # --upsert clears existing metadata/text when backup record has empty metadata and no text
                target.records[42] = {
                    "vector": [9.0, 9.0, 9.0],
                    "metadata": {"stale": "value"},
                    "text": "stale text",
                }
                u_res = _run_script("restore.py", ["--upsert", target.base_url, str(backup_file)], env=env)
                self.assertEqual(u_res.returncode, 0, u_res.stderr)
                self.assertEqual(target.records[42], {"vector": [0.0, 1.0, 0.0], "metadata": {}, "text": None})

                # Legacy backup without sidecar verifies and restores with warnings
                sidecar.unlink()
                v_legacy = _run_script("verify.py", [str(backup_file)])
                self.assertEqual(v_legacy.returncode, 0, v_legacy.stderr)
                self.assertIn("legacy backup", v_legacy.stderr)

                target.records.clear()
                r_legacy = _run_script("restore.py", [target.base_url, str(backup_file)], env=env)
                self.assertEqual(r_legacy.returncode, 0, r_legacy.stderr)
                self.assertIn("Warning: no backup manifest found", r_legacy.stderr)
                self.assertEqual(target.records, source.records)
        finally:
            source.close()
            target.close()

    def test_empty_database_backup_verify_and_restore(self) -> None:
        srv = _StatefulMockServer(dim=4, metric="l2")
        try:
            with tempfile.TemporaryDirectory() as tmp:
                bdir = Path(tmp) / "empty-backups"
                b_res = _run_script("backup.py", [srv.base_url, str(bdir)])
                self.assertEqual(b_res.returncode, 0, b_res.stderr)
                backup_file = next(bdir.glob("nbase-*.ndjson"))
                self.assertEqual(backup_file.read_bytes(), b"")
                manifest = backup_manifest.load_manifest(backup_manifest.manifest_path(backup_file))
                self.assertEqual(manifest["vectors"], 0)

                v_res = _run_script("verify.py", [str(backup_file)])
                self.assertEqual(v_res.returncode, 0, v_res.stderr)
                self.assertIn("Verified 0 records · unknown (empty backup) dimensions", v_res.stdout)

                before = len(srv.requests)
                r_res = _run_script("restore.py", [srv.base_url, str(backup_file)])
                self.assertEqual(r_res.returncode, 0, r_res.stderr)
                self.assertIn("nothing to restore", r_res.stdout)
                self.assertNotIn("/api/vectors/import", [r["route"] for r in srv.requests[before:]])
        finally:
            srv.close()


class BackupEdgeAndFailureTests(unittest.TestCase):
    def test_backup_cli_exit_codes(self) -> None:
        # Exit 2: usage / invalid URL
        self.assertEqual(_run_script("backup.py", []).returncode, 2)
        self.assertEqual(_run_script("backup.py", ["http://user:pw@127.0.0.1:1307", "/tmp"]).returncode, 2)

        # Exit 4: unreachable / auth error / redirect rejection
        srv = _StatefulMockServer(dim=2, api_key="right-key")
        try:
            srv.records[1] = {"vector": [1.0, 2.0], "metadata": {}, "text": None}
            with tempfile.TemporaryDirectory() as tmp:
                bad_auth = _run_script("backup.py", [srv.base_url, tmp], env={"NBASE_API_KEY": "wrong"})
                self.assertEqual(bad_auth.returncode, 4)

                srv.override_handler = lambda _req: (302, {"Location": "http://127.0.0.1:9999/steal"}, b"")
                redir = _run_script("backup.py", [srv.base_url, tmp], env={"NBASE_API_KEY": "right-key"})
                self.assertEqual(redir.returncode, 4)
        finally:
            srv.close()

    def test_backup_pagination_413_split_429_retry_and_response_too_large(self) -> None:
        srv = _StatefulMockServer(dim=2)
        try:
            for vid in range(1, 8):
                srv.records[vid] = {"vector": [float(vid), 0.5], "metadata": {"i": vid}, "text": f"doc-{vid}"}

            export_batches: list[list[str]] = []
            rate_limit_once = {"done": False}

            def custom(req: dict):
                if req["route"] == "/api/vectors" and not rate_limit_once["done"]:
                    rate_limit_once["done"] = True
                    return 429, {"Content-Type": "application/json"}, b'{"error":"slow down"}'
                if req["route"] == "/api/vectors/export":
                    ids = json.loads(req["body"])["ids"]
                    export_batches.append(ids)
                    if len(ids) > 2:
                        return 413, {"Content-Type": "application/json"}, b'{"error":"payload too large"}'
                return None

            srv.override_handler = custom

            with tempfile.TemporaryDirectory() as tmp:
                with (
                    mock.patch.object(backup, "PAGE_SIZE", 3),
                    mock.patch.object(backup.time, "sleep") as sleep_mock,
                    mock.patch.object(sys, "argv", ["backup.py", srv.base_url, tmp]),
                    contextlib.redirect_stdout(io.StringIO()),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    code = backup.main()
                self.assertEqual(code, 0)
                sleep_mock.assert_called()
                # Ensure batches of size > 2 triggered 413 splits down to <= 2
                self.assertTrue(any(len(b) > 2 for b in export_batches))
                self.assertTrue(any(len(b) <= 2 for b in export_batches))
                backup_file = next(Path(tmp).glob("nbase-*.ndjson"))
                with (
                    mock.patch.object(sys, "argv", ["verify.py", str(backup_file)]),
                    contextlib.redirect_stdout(io.StringIO()),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    self.assertEqual(verify.main(), 0)

            # Single-record ResponseTooLarge surfaces exit 4 without infinite recursion
            srv.records = {1: {"vector": [1.0, 2.0], "metadata": {}, "text": "x" * 100}}
            srv.override_handler = lambda req: (
                (200, {"Content-Type": "application/x-ndjson", "Content-Length": "999999999"}, b"{}")
                if req["route"] == "/api/vectors/export"
                else None
            )
            with tempfile.TemporaryDirectory() as tmp:
                with (
                    mock.patch.object(sys, "argv", ["backup.py", srv.base_url, tmp]),
                    contextlib.redirect_stdout(io.StringIO()),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    self.assertEqual(backup.main(), 4)
                self.assertEqual(list(Path(tmp).glob("*.ndjson")), [])
                self.assertEqual(list(Path(tmp).glob(".*.tmp")), [])
        finally:
            srv.close()

    def test_backup_detects_concurrent_mutation_and_cleans_up(self) -> None:
        srv = _StatefulMockServer(dim=2)
        try:
            srv.records = {
                1: {"vector": [1.0, 0.0], "metadata": {}, "text": None},
                2: {"vector": [0.0, 1.0], "metadata": {}, "text": None},
            }
            stats_calls = {"count": 0}

            def mutate_on_end(req: dict):
                if req["route"] == "/stats":
                    stats_calls["count"] += 1
                    if stats_calls["count"] == 2:
                        srv.records[3] = {"vector": [1.0, 1.0], "metadata": {}, "text": None}
                return None

            srv.override_handler = mutate_on_end
            with tempfile.TemporaryDirectory() as tmp:
                res = _run_script("backup.py", [srv.base_url, tmp])
                self.assertEqual(res.returncode, 3)
                self.assertIn("changed during backup", res.stderr)
                self.assertEqual(list(Path(tmp).iterdir()), [])
        finally:
            srv.close()


class VerifyAndRestoreEdgeTests(unittest.TestCase):
    def test_verify_exit_codes_and_strict_json_checks(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            missing = tdir / "does-not-exist.ndjson"
            self.assertEqual(_run_script("verify.py", [str(missing)]).returncode, 3)
            self.assertEqual(_run_script("verify.py", [str(tdir)]).returncode, 3)

            # Exit 5: OS / I/O error reading an existing backup file
            unreadable = tdir / "unreadable.ndjson"
            unreadable.write_text('{"id":"1","vector":[1.0,2.0]}\n', encoding="utf-8")
            with (
                mock.patch.object(Path, "open", side_effect=OSError("io error")),
                mock.patch.object(sys, "argv", ["verify.py", str(unreadable)]),
                contextlib.redirect_stderr(io.StringIO()),
            ):
                self.assertEqual(verify.main(), 5)

            bad_cases = [
                '{"id":"1","id":"1","vector":[1,2]}\n',
                '{"id":"1","vector":[NaN,2]}\n',
                '{"id":"1","vector":[1,2]}\n{"id":"1","vector":[3,4]}\n',
                '{"id":"1","vector":[1,2]}\n{"id":"2","vector":[3]}\n',
                '{"id":"1","vector":[1,2],"metadata":{"__proto__":"x"}}\n',
                '{"id":"1","vector":[1,2],"metadata":{"nested":[1]}}\n',
            ]
            f = tdir / "bad.ndjson"
            for idx, content in enumerate(bad_cases):
                f.write_text(content, encoding="utf-8")
                res = _run_script("verify.py", [str(f)])
                self.assertEqual(res.returncode, 3, f"case {idx} stderr={res.stderr}")

            # Checksum / count / dimension mismatch with sidecar
            f.write_text('{"id":"1","vector":[1.0,2.0]}\n', encoding="utf-8")
            good_digest = backup_manifest.sha256_file(f)
            sidecar = backup_manifest.manifest_path(f)
            base_manifest = {
                "format": "nbase-ndjson-backup",
                "format_version": 1,
                "created_at": "2026-12-15T12:00:00+00:00",
                "server_version": "1.26.0",
                "dimension": 2,
                "metric": "cosine",
                "vectors": 1,
                "sha256": good_digest,
            }
            for overrides in (
                {"sha256": "0" * 64},
                {"vectors": 2},
                {"dimension": 4},
            ):
                sidecar.write_text(json.dumps({**base_manifest, **overrides}), encoding="utf-8")
                self.assertEqual(_run_script("verify.py", [str(f)]).returncode, 3)

    def test_restore_batch_splitting_and_exit_codes_2_3_4_5_7(self) -> None:
        self.assertEqual(_run_script("restore.py", ["not-a-url", "/tmp/x.ndjson"]).returncode, 2)

        srv = _StatefulMockServer(dim=2, api_key="k")
        try:
            with tempfile.TemporaryDirectory() as tmp:
                tdir = Path(tmp)
                bfile = tdir / "batch.ndjson"
                lines = [
                    json.dumps({"id": str(i), "vector": [float(i), 1.0], "metadata": {"n": i}})
                    for i in range(1, 6)
                ]
                bfile.write_text("\n".join(lines) + "\n", encoding="utf-8")
                env = {"NBASE_API_KEY": "k"}

                # Exit 3: missing file
                self.assertEqual(
                    _run_script("restore.py", [srv.base_url, str(tdir / "missing.ndjson")], env=env).returncode,
                    3,
                )

                # Exit 5: OS / I/O error opening backup file
                with (
                    mock.patch.object(Path, "open", side_effect=OSError("io error")),
                    mock.patch.object(sys, "argv", ["restore.py", srv.base_url, str(bfile)]),
                    mock.patch.dict(os.environ, env),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    self.assertEqual(restore.main(), 5)

                # Exit 4: bad /health status before any write
                srv.override_handler = lambda req: (
                    (200, {"Content-Type": "application/json"}, b'{"status":"starting"}')
                    if req["route"] == "/health"
                    else None
                )
                self.assertEqual(_run_script("restore.py", [srv.base_url, str(bfile)], env=env).returncode, 4)

                # Exit 3: dimension mismatch vs target /stats
                srv.override_handler = lambda req: (
                    (200, {"Content-Type": "application/json"}, b'{"active_vectors":0,"dim":8,"metric":"cosine"}')
                    if req["route"] == "/stats"
                    else None
                )
                self.assertEqual(_run_script("restore.py", [srv.base_url, str(bfile)], env=env).returncode, 3)
                srv.override_handler = None

                # Multi-batch import splitting when MAX_BATCH_LINES = 2
                with (
                    mock.patch.object(restore, "MAX_BATCH_LINES", 2),
                    mock.patch.object(restore, "EXISTENCE_CHECK_SIZE", 2),
                    mock.patch.object(sys, "argv", ["restore.py", srv.base_url, str(bfile)]),
                    mock.patch.dict(os.environ, env),
                    contextlib.redirect_stdout(io.StringIO()),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    self.assertEqual(restore.main(), 0)
                import_calls = [r for r in srv.requests if r["route"] == "/api/vectors/import"]
                self.assertEqual(len(import_calls), 3)
                self.assertEqual(sorted(srv.records.keys()), [1, 2, 3, 4, 5])

                # Exit 7: mid-restore failure AFTER first batch succeeded
                srv.records.clear()
                import_seen = {"n": 0}

                def fail_second_import(req: dict):
                    if req["route"] == "/api/vectors/import":
                        import_seen["n"] += 1
                        if import_seen["n"] >= 2:
                            return 500, {"Content-Type": "application/json"}, b'{"error":"disk full"}'
                    return None

                srv.override_handler = fail_second_import
                with (
                    mock.patch.object(restore, "MAX_BATCH_LINES", 2),
                    mock.patch.object(restore, "EXISTENCE_CHECK_SIZE", 2),
                    mock.patch.object(sys, "argv", ["restore.py", srv.base_url, str(bfile)]),
                    mock.patch.dict(os.environ, env),
                    contextlib.redirect_stdout(io.StringIO()),
                    contextlib.redirect_stderr(io.StringIO()),
                ):
                    self.assertEqual(restore.main(), 7)
                self.assertEqual(sorted(srv.records.keys()), [1, 2])
        finally:
            srv.close()


if __name__ == "__main__":
    unittest.main()
