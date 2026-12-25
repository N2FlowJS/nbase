#!/usr/bin/env python3
"""Integration tests for the nbased HTTP/WAL daemon entrypoint."""

from __future__ import annotations

import http.client
import json
import os
import pathlib
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
LISTEN_RE = re.compile(r"listening on http://[^:]+:(\d+)\s+\(([^)]+)\)")


def find_nbased_bin() -> str:
    env_bin = os.environ.get("NBASED_BIN")
    if env_bin:
        return env_bin
    for candidate in (
        REPO_ROOT / "build" / "nbased",
        pathlib.Path("/tmp/nbase-auto/nbased"),
    ):
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    raise RuntimeError(
        "Could not locate nbased binary; set NBASED_BIN or build into ./build"
    )


def request_raw(
    port: int,
    method: str,
    path: str,
    body_text: str | None = None,
    headers: dict[str, str] | None = None,
) -> tuple[int, dict[str, str], dict | str]:
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5.0)
    try:
        req_headers = dict(headers or {})
        body_bytes = body_text.encode("utf-8") if body_text is not None else None
        conn.request(method, path, body=body_bytes, headers=req_headers)
        resp = conn.getresponse()
        raw = resp.read().decode("utf-8", errors="replace")
        resp_headers = {k.lower(): v for k, v in resp.getheaders()}
        try:
            parsed: dict | str = json.loads(raw) if raw else {}
        except json.JSONDecodeError:
            parsed = raw
        return resp.status, resp_headers, parsed
    finally:
        conn.close()


def request_json(
    port: int,
    method: str,
    path: str,
    payload: dict | None = None,
    headers: dict[str, str] | None = None,
) -> tuple[int, dict[str, str], dict | str]:
    req_headers = dict(headers or {})
    body_text = None
    if payload is not None:
        body_text = json.dumps(payload)
        req_headers.setdefault("Content-Type", "application/json")
    return request_raw(port, method, path, body_text=body_text, headers=req_headers)


class NbasedProcess:
    """Managed subprocess wrapper for nbased with stdout readiness detection."""

    def __init__(self, args: list[str], env: dict[str, str] | None = None) -> None:
        merged_env = os.environ.copy()
        if env:
            merged_env.update(env)
        self._proc = subprocess.Popen(
            [find_nbased_bin(), *args],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=merged_env,
        )
        self.stdout_lines: list[str] = []
        self._stderr_text = ""
        self._ready_event = threading.Event()
        self.port: int | None = None
        self.banner: str = ""
        self._stdout_thread = threading.Thread(target=self._read_stdout, daemon=True)
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stdout_thread.start()
        self._stderr_thread.start()

    def _read_stdout(self) -> None:
        assert self._proc.stdout is not None
        for line in self._proc.stdout:
            clean = line.rstrip("\r\n")
            self.stdout_lines.append(clean)
            if self.port is None:
                m = LISTEN_RE.search(clean)
                if m:
                    self.port = int(m.group(1))
                    self.banner = clean
                    self._ready_event.set()

    def _read_stderr(self) -> None:
        assert self._proc.stderr is not None
        self._stderr_text = self._proc.stderr.read()

    def wait_ready(self, timeout: float = 10.0) -> int:
        if not self._ready_event.wait(timeout=timeout):
            rc = self._proc.poll()
            raise AssertionError(
                f"nbased failed to report listening port within {timeout}s "
                f"(rc={rc}, stdout={self.stdout_lines!r}, stderr={self._stderr_text!r})"
            )
        if self._proc.poll() is not None:
            raise AssertionError(
                f"nbased exited prematurely with rc={self._proc.returncode} "
                f"(stderr={self._stderr_text!r})"
            )
        assert self.port is not None
        return self.port

    def stop(self, sig: int = signal.SIGTERM, timeout: float = 10.0) -> int:
        if self._proc.poll() is None:
            self._proc.send_signal(sig)
            try:
                rc = self._proc.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait(timeout=5.0)
                raise AssertionError("nbased did not exit cleanly after SIGTERM")
        else:
            rc = self._proc.returncode
        self._stdout_thread.join(timeout=2.0)
        self._stderr_thread.join(timeout=2.0)
        return rc

    def __enter__(self) -> "NbasedProcess":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        if self._proc.poll() is None:
            self._proc.terminate()
            try:
                self._proc.wait(timeout=5.0)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait(timeout=5.0)
        self._stdout_thread.join(timeout=2.0)
        self._stderr_thread.join(timeout=2.0)

    @property
    def stderr(self) -> str:
        return self._stderr_text


class NbasedIntegrationTests(unittest.TestCase):
    def test_help_and_version_flags(self) -> None:
        nbased = find_nbased_bin()
        help_res = subprocess.run(
            [nbased, "--help"], capture_output=True, text=True, timeout=5.0
        )
        self.assertEqual(help_res.returncode, 0)
        self.assertIn("Usage:", help_res.stderr)
        self.assertIn("--data-dir", help_res.stderr)

        ver_res = subprocess.run(
            [nbased, "--version"], capture_output=True, text=True, timeout=5.0
        )
        self.assertEqual(ver_res.returncode, 0)
        self.assertRegex(ver_res.stdout.strip(), r"^nbased \d+\.\d+\.\d+ \(simd: .+\)$")

    def test_invalid_flags_and_env_errors(self) -> None:
        nbased = find_nbased_bin()
        bad_invocations = [
            ["--unknown-flag"],
            ["--port"],
            ["--port", "70000"],
            ["--dim", "0"],
            ["--workers", "0"],
            ["--metric", "bogus"],
            ["--max-body-bytes", "0"],
            ["--max-response-bytes", "0"],
        ]
        for args in bad_invocations:
            with self.subTest(args=args):
                res = subprocess.run(
                    [nbased, *args], capture_output=True, text=True, timeout=5.0
                )
                self.assertEqual(res.returncode, 1)
                self.assertTrue(res.stderr.strip())

        bad_env = os.environ.copy()
        bad_env["NBASE_PORT"] = "not-a-port"
        env_res = subprocess.run(
            [nbased], capture_output=True, text=True, timeout=5.0, env=bad_env
        )
        self.assertEqual(env_res.returncode, 1)
        self.assertIn("NBASE_PORT", env_res.stderr)

    def test_http_crud_auth_cors_and_wal_restart_persistence(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbased-test-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            common_args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "2",
                "--cache-size",
                "16",
                "--api-key",
                "test-secret",
                "--cors-origin",
                "https://studio.local",
                "--data-dir",
                str(data_dir),
            ]
            auth_hdr = {"Authorization": "Bearer test-secret"}

            with NbasedProcess(common_args) as daemon1:
                port1 = daemon1.wait_ready()
                self.assertIn("dim=3, active=0,", daemon1.banner)

                # Public /health without auth
                code, headers, health = request_json(port1, "GET", "/health")
                self.assertEqual(code, 200)
                self.assertIsInstance(health, dict)
                self.assertEqual(health["status"], "ok")
                self.assertIn("version", health)
                self.assertIn("simd", health)
                self.assertEqual(
                    headers.get("access-control-allow-origin"), "https://studio.local"
                )

                # Preflight OPTIONS succeeds without auth and exposes CORS headers
                code, pre_headers, _ = request_json(port1, "OPTIONS", "/api/vectors")
                self.assertEqual(code, 204)
                self.assertEqual(
                    pre_headers.get("access-control-allow-origin"),
                    "https://studio.local",
                )

                # Protected endpoints reject missing/bad Bearer token
                code, _, unauth = request_json(port1, "GET", "/stats")
                self.assertEqual(code, 401)
                self.assertIsInstance(unauth, dict)

                code, _, stats1 = request_json(
                    port1, "GET", "/stats", headers=auth_hdr
                )
                self.assertEqual(code, 200)
                self.assertEqual(stats1["dim"], 3)
                self.assertEqual(stats1["metric"], "cosine")
                self.assertEqual(stats1["cache_capacity"], 16)
                self.assertEqual(stats1["active_vectors"], 0)

                # Insert vectors with metadata and full-text payload
                code, _, inserted = request_json(
                    port1,
                    "POST",
                    "/api/vectors",
                    payload={
                        "vectors": [
                            {
                                "id": 101,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"tag": "alpha", "rank": 1},
                                "text": "nbased daemon persistence alpha",
                            },
                            {
                                "id": 102,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"tag": "beta", "rank": 2},
                                "text": "nbased daemon persistence beta",
                            },
                        ]
                    },
                    headers=auth_hdr,
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(inserted["success"])

                # Search returns nearest match first
                code, _, search_res = request_json(
                    port1,
                    "POST",
                    "/api/search",
                    payload={
                        "query": [0.99, 0.01, 0.0],
                        "k": 2,
                        "includeMetadata": True,
                        "includeText": True,
                    },
                    headers=auth_hdr,
                )
                self.assertEqual(code, 200)
                self.assertEqual(search_res["count"], 2)
                self.assertEqual(search_res["results"][0]["id"], 101)
                self.assertEqual(
                    search_res["results"][0]["metadata"]["tag"], "alpha"
                )
                self.assertEqual(
                    search_res["results"][0]["text"],
                    "nbased daemon persistence alpha",
                )

                rc1 = daemon1.stop(signal.SIGTERM)
                self.assertEqual(rc1, 0, msg=daemon1.stderr)
                self.assertIn("nbased shutting down...", daemon1.stdout_lines)

            nbv_path = data_dir / "vectors.nbv"
            self.assertTrue(nbv_path.is_file())
            self.assertGreater(nbv_path.stat().st_size, 0)

            # Restart daemon on existing data_dir and verify WAL replay / state recovery
            with NbasedProcess(common_args) as daemon2:
                port2 = daemon2.wait_ready()
                self.assertIn("dim=3, active=2,", daemon2.banner)

                code, _, stats2 = request_json(
                    port2, "GET", "/stats", headers=auth_hdr
                )
                self.assertEqual(code, 200)
                self.assertEqual(stats2["active_vectors"], 2)

                code, _, fetched = request_json(
                    port2,
                    "POST",
                    "/api/vectors/get",
                    payload={
                        "ids": [101, 102],
                        "includeVector": True,
                        "includeMetadata": True,
                        "includeText": True,
                    },
                    headers=auth_hdr,
                )
                self.assertEqual(code, 200)
                self.assertEqual(fetched["foundCount"], 2)
                by_id = {item["id"]: item for item in fetched["results"]}
                self.assertTrue(by_id[101]["found"])
                self.assertEqual(by_id[101]["metadata"]["tag"], "alpha")
                self.assertEqual(
                    by_id[101]["text"], "nbased daemon persistence alpha"
                )
                self.assertTrue(by_id[102]["found"])
                self.assertEqual(by_id[102]["metadata"]["rank"], 2)

                rc2 = daemon2.stop(signal.SIGTERM)
                self.assertEqual(rc2, 0, msg=daemon2.stderr)

    def test_bad_data_dir_startup_errors(self) -> None:
        nbased = find_nbased_bin()
        with tempfile.TemporaryDirectory(prefix="nbased-bad-") as tmpdir:
            tmp_path = pathlib.Path(tmpdir)

            # Passing a regular file instead of a directory fails WAL initialization
            file_as_dir = tmp_path / "not-a-dir"
            file_as_dir.write_text("occupied\n", encoding="utf-8")
            res1 = subprocess.run(
                [nbased, "--port", "0", "--dim", "3", "--data-dir", str(file_as_dir)],
                capture_output=True,
                text=True,
                timeout=5.0,
            )
            self.assertEqual(res1.returncode, 1)
            self.assertIn("Failed to initialize WAL DB", res1.stderr)

            # Corrupt existing vectors.nbv inside data-dir fails startup cleanly
            corrupt_dir = tmp_path / "corrupt-db"
            corrupt_dir.mkdir()
            (corrupt_dir / "vectors.nbv").write_bytes(b"BADHDR")
            res2 = subprocess.run(
                [nbased, "--port", "0", "--dim", "3", "--data-dir", str(corrupt_dir)],
                capture_output=True,
                text=True,
                timeout=5.0,
            )
            self.assertEqual(res2.returncode, 1)
            self.assertIn("Failed to open DB", res2.stderr)

    def test_env_config_body_limit_and_rate_limit(self) -> None:
        env_cfg = {
            "NBASE_HOST": "127.0.0.1",
            "NBASE_PORT": "0",
            "NBASE_DIM": "4",
            "NBASE_METRIC": "inner_product",
            "NBASE_WORKERS": "1",
            "NBASE_CACHE_SIZE": "8",
            "NBASE_MAX_BODY_BYTES": "128",
            "NBASE_MAX_RESPONSE_BYTES": "65536",
            "NBASE_API_KEY": "env-secret",
            "NBASE_RATE_LIMIT": "2",
            "NBASE_CORS_ORIGIN": "https://env.local",
        }
        auth_hdr = {"Authorization": "Bearer env-secret"}

        with NbasedProcess([], env=env_cfg) as daemon:
            port = daemon.wait_ready()
            self.assertIn("workers=1, dim=4, active=0,", daemon.banner)

            code, headers, stats = request_json(port, "GET", "/stats", headers=auth_hdr)
            self.assertEqual(code, 200)
            self.assertEqual(stats["dim"], 4)
            self.assertEqual(stats["metric"], "inner_product")
            self.assertEqual(stats["cache_capacity"], 8)
            self.assertEqual(headers.get("access-control-allow-origin"), "https://env.local")

            # Body larger than NBASE_MAX_BODY_BYTES=128 returns 413 without breaking subsequent calls
            oversized = {"vectors": [{"id": 1, "vector": [1.0, 0.0, 0.0, 0.0], "text": "x" * 200}]}
            code, _, err_body = request_json(
                port, "POST", "/api/vectors", payload=oversized, headers=auth_hdr
            )
            self.assertEqual(code, 413)
            self.assertIsInstance(err_body, dict)

            small = {"vectors": [{"id": 1, "vector": [1.0, 0.0, 0.0, 0.0]}]}
            code, _, ok_body = request_json(
                port, "POST", "/api/vectors", payload=small, headers=auth_hdr
            )
            self.assertIn(code, (200, 201))
            self.assertTrue(ok_body["success"])

            # Exceeding NBASE_RATE_LIMIT=2 req/s on /api/* triggers 429 while /health stays 200
            statuses = []
            for _ in range(6):
                st_code, _, _ = request_json(port, "GET", "/api/vectors/count", headers=auth_hdr)
                statuses.append(st_code)
            self.assertIn(429, statuses, msg=f"expected at least one 429, got {statuses}")

            h_code, _, health = request_json(port, "GET", "/health")
            self.assertEqual(h_code, 200)
            self.assertEqual(health["status"], "ok")

            self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_max_response_bytes_export_limit(self) -> None:
        args = [
            "--host",
            "127.0.0.1",
            "--port",
            "0",
            "--dim",
            "3",
            "--workers",
            "1",
            "--max-response-bytes",
            "128",
        ]
        with NbasedProcess(args) as daemon:
            port = daemon.wait_ready()
            code, _, added = request_json(
                port,
                "POST",
                "/api/vectors",
                payload={
                    "vectors": [
                        {
                            "id": 1,
                            "vector": [1.0, 0.0, 0.0],
                            "text": "alpha payload extending export past limit",
                        },
                        {
                            "id": 2,
                            "vector": [0.0, 1.0, 0.0],
                            "text": "beta payload extending export past limit",
                        },
                    ]
                },
            )
            self.assertIn(code, (200, 201))
            self.assertTrue(added["success"])

            code, _, get_err = request_json(port, "GET", "/api/vectors/export")
            self.assertEqual(code, 413)
            self.assertIn("max_response_bytes", get_err["error"])

            code, _, post_err = request_json(
                port,
                "POST",
                "/api/vectors/export",
                payload={"ids": [1, 2], "includeText": True},
            )
            self.assertEqual(code, 413)
            self.assertIn("max_response_bytes", post_err["error"])

            code, _, small_ndjson = request_json(
                port,
                "POST",
                "/api/vectors/export",
                payload={"ids": [1], "includeMetadata": False, "includeText": False},
            )
            self.assertEqual(code, 200)
            self.assertIsInstance(small_ndjson, dict)
            self.assertEqual(small_ndjson["id"], 1)

            self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_cors_validation_metrics_405_and_malformed_http(self) -> None:
        nbased = find_nbased_bin()
        for bad_origin in (
            "https://a.local,https://b.local",
            "https://bad origin.local",
            "https://" + ("a" * 510),
        ):
            with self.subTest(bad_origin=bad_origin):
                res = subprocess.run(
                    [nbased, "--port", "0", "--dim", "3", "--cors-origin", bad_origin],
                    capture_output=True,
                    text=True,
                    timeout=5.0,
                )
                self.assertEqual(res.returncode, 1)
                self.assertTrue(res.stderr.strip())

        args = ["--host", "127.0.0.1", "--port", "0", "--dim", "3", "--workers", "2"]
        with NbasedProcess(args) as daemon:
            port = daemon.wait_ready()

            # Without --cors-origin, Access-Control-Allow-Origin is omitted
            code, hdrs, _ = request_json(port, "GET", "/health")
            self.assertEqual(code, 200)
            self.assertNotIn("access-control-allow-origin", hdrs)

            # HEAD /health -> 200 empty body; unsupported methods -> 405
            code, _, head_body = request_json(port, "HEAD", "/health")
            self.assertEqual(code, 200)
            self.assertEqual(head_body, {})

            for method, path in (("POST", "/health"), ("GET", "/api/vectors/patch")):
                code, _, err = request_json(port, method, path)
                self.assertEqual(code, 405)
                self.assertIn("method not allowed", err["error"])

            # Malformed HTTP request over raw socket does not wedge the server
            with socket.create_connection(("127.0.0.1", port), timeout=5.0) as sock:
                sock.sendall(b"NOT_HTTP\r\n\r\n")
                raw_reply = sock.recv(4096)
            self.assertIn(b"400 Bad Request", raw_reply)

            # Keep-Alive reuse + Prometheus /metrics check
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5.0)
            try:
                conn.request(
                    "POST",
                    "/api/vectors",
                    body=json.dumps({"vectors": [{"id": 7, "vector": [1.0, 0.0, 0.0]}]}),
                    headers={"Content-Type": "application/json"},
                )
                post_resp = conn.getresponse()
                _ = post_resp.read()
                self.assertIn(post_resp.status, (200, 201))

                conn.request("GET", "/metrics")
                m_resp = conn.getresponse()
                m_text = m_resp.read().decode("utf-8")
                self.assertEqual(m_resp.status, 200)
                self.assertIn("nbase_requests_total ", m_text)
                self.assertIn("nbase_vectors_active 1\n", m_text)
                self.assertIn("nbase_memory_bytes ", m_text)
                self.assertIn("nbase_keepalive_requests_total ", m_text)
            finally:
                conn.close()

            self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_admin_endpoints_with_wal_and_inmemory(self) -> None:
        # In-memory daemon without --data-dir rejects /api/admin/save and /checkpoint with 400
        with NbasedProcess(["--host", "127.0.0.1", "--port", "0", "--dim", "3", "--workers", "1"]) as mem_daemon:
            mem_port = mem_daemon.wait_ready()
            for path in ("/api/admin/save", "/api/admin/checkpoint"):
                code, _, err = request_json(mem_port, "POST", path)
                self.assertEqual(code, 400, msg=f"{path} -> {err}")
            self.assertEqual(mem_daemon.stop(signal.SIGTERM), 0, msg=mem_daemon.stderr)

        # WAL-backed daemon with cache exercises cache resize/clear, compact, rebuild, checkpoint, save
        with tempfile.TemporaryDirectory(prefix="nbased-admin-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "2",
                "--cache-size",
                "8",
                "--data-dir",
                str(data_dir),
            ]
            with NbasedProcess(args) as daemon:
                port = daemon.wait_ready()

                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/vectors",
                    payload={
                        "vectors": [
                            {"id": 1, "vector": [1.0, 0.0, 0.0]},
                            {"id": 2, "vector": [0.0, 1.0, 0.0]},
                            {"id": 3, "vector": [0.0, 0.0, 1.0]},
                        ]
                    },
                )
                self.assertIn(code, (200, 201))

                code, _, _ = request_json(port, "POST", "/api/vectors/delete", payload={"ids": [2]})
                self.assertEqual(code, 200)

                for _ in range(2):
                    code, _, sres = request_json(
                        port, "POST", "/api/search", payload={"query": [1.0, 0.0, 0.0], "k": 2}
                    )
                    self.assertEqual(code, 200)
                    self.assertEqual(sres["results"][0]["id"], 1)

                code, _, st1 = request_json(port, "GET", "/stats")
                self.assertEqual(code, 200)
                self.assertEqual(st1["active_vectors"], 2)
                self.assertEqual(st1["tombstones"], 1)
                self.assertEqual(st1["cache_entries"], 1)
                self.assertGreaterEqual(st1["cache_hits"], 1)

                code, _, cache_res = request_json(
                    port, "POST", "/api/admin/cache", payload={"max_entries": 4, "clear": True}
                )
                self.assertEqual(code, 200)
                self.assertEqual(cache_res["cache_capacity"], 4)
                self.assertEqual(cache_res["cache_entries"], 0)

                code, _, cmp_res = request_json(port, "POST", "/api/admin/compact")
                self.assertEqual(code, 200)
                self.assertTrue(cmp_res["success"])

                code, _, st2 = request_json(port, "GET", "/stats")
                self.assertEqual(code, 200)
                self.assertEqual(st2["tombstones"], 0)
                self.assertEqual(st2["total_slots"], 2)

                code, _, reb_res = request_json(port, "POST", "/api/admin/rebuild")
                self.assertEqual(code, 200)
                self.assertTrue(reb_res["success"])

                wal_path = data_dir / "wal.nbw"
                self.assertGreater(wal_path.stat().st_size, 64)

                code, _, ck_res = request_json(port, "POST", "/api/admin/checkpoint")
                self.assertEqual(code, 200)
                self.assertTrue(ck_res["success"])
                self.assertEqual(wal_path.stat().st_size, 64)

                # Write another vector then persist via /api/admin/save
                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/vectors",
                    payload={"vectors": [{"id": 4, "vector": [0.7, 0.7, 0.0]}]},
                )
                self.assertIn(code, (200, 201))
                self.assertGreater(wal_path.stat().st_size, 64)

                code, _, sv_res = request_json(port, "POST", "/api/admin/save")
                self.assertEqual(code, 200)
                self.assertTrue(sv_res["success"])
                self.assertEqual(wal_path.stat().st_size, 64)

                self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_import_patch_delete_and_wal_restart_persistence(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbased-bulk-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "2",
                "--data-dir",
                str(data_dir),
            ]
            ndjson_hdr = {"Content-Type": "application/x-ndjson"}

            with NbasedProcess(args) as daemon1:
                port1 = daemon1.wait_ready()

                # Initial NDJSON import creates 3 records -> 201
                initial_ndjson = "\n".join(
                    [
                        json.dumps(
                            {
                                "id": 10,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"tag": "keep", "rank": 1},
                                "text": "initial ten text",
                            }
                        ),
                        json.dumps(
                            {
                                "id": 20,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"tag": "temp", "rank": 2},
                                "text": "initial twenty text",
                            }
                        ),
                        json.dumps(
                            {
                                "id": 30,
                                "vector": [0.0, 0.0, 1.0],
                                "metadata": {"tag": "keep", "rank": 3},
                                "text": "initial thirty text",
                            }
                        ),
                    ]
                ) + "\n"
                code, _, imp1 = request_raw(
                    port1, "POST", "/api/vectors/import", body_text=initial_ndjson, headers=ndjson_hdr
                )
                self.assertEqual(code, 201)
                self.assertTrue(imp1["success"])
                self.assertEqual(imp1["imported"], 3)

                # Non-upsert import with an existing ID fails atomically with 409 (40 is not added)
                conflict_ndjson = "\n".join(
                    [
                        json.dumps({"id": 40, "vector": [0.6, 0.8, 0.0]}),
                        json.dumps({"id": 20, "vector": [0.0, 1.0, 0.0]}),
                    ]
                )
                code, _, conflict_err = request_raw(
                    port1, "POST", "/api/vectors/import", body_text=conflict_ndjson, headers=ndjson_hdr
                )
                self.assertEqual(code, 409)
                self.assertIn("already exist", conflict_err["error"])
                code, _, cnt_after_409 = request_json(port1, "GET", "/api/vectors/count")
                self.assertEqual(code, 200)
                self.assertEqual(cnt_after_409["count"], 3)

                # Upsert import replaces 20 and inserts 40 -> 200
                upsert_ndjson = "\n".join(
                    [
                        json.dumps(
                            {
                                "id": 20,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"tag": "drop", "rank": 20},
                                "text": "replaced twenty text",
                            }
                        ),
                        json.dumps(
                            {
                                "id": 40,
                                "vector": [0.6, 0.8, 0.0],
                                "metadata": {"tag": "bye"},
                                "text": "temporary forty text",
                            }
                        ),
                    ]
                )
                code, _, imp2 = request_raw(
                    port1,
                    "POST",
                    "/api/vectors/import?upsert=true&threads=2",
                    body_text=upsert_ndjson,
                    headers=ndjson_hdr,
                )
                self.assertEqual(code, 200)
                self.assertEqual(imp2["imported"], 2)

                # Batch patch pre-validates missing IDs (404) without mutating valid items
                code, _, patch_err = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/patch",
                    payload={
                        "items": [
                            {"id": 10, "metadata": {"tag": "should_not_apply"}, "replaceMetadata": True},
                            {"id": 999, "text": "missing"},
                        ]
                    },
                )
                self.assertEqual(code, 404)
                self.assertIn("not found", patch_err["error"].lower())

                # Valid batch patch updates metadata/vector/text and clears text via null
                code, _, patched = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/patch",
                    payload={
                        "items": [
                            {
                                "id": 10,
                                "metadata": {"tag": "kept", "rank": 10},
                                "replaceMetadata": True,
                                "text": None,
                            },
                            {
                                "id": 30,
                                "vector": [0.5, 0.5, 0.70710677],
                                "metadata": {"status": "patched"},
                                "text": "patched thirty text",
                            },
                        ]
                    },
                )
                self.assertEqual(code, 200)
                self.assertTrue(patched["success"])
                self.assertEqual(patched["patched"], 2)

                # Bulk DELETE /api/vectors by ids and by metadata filters
                code, _, del_ids = request_json(
                    port1, "DELETE", "/api/vectors", payload={"ids": [40]}
                )
                self.assertEqual(code, 200)
                self.assertEqual(del_ids["deleted"], 1)

                code, _, del_flt = request_json(
                    port1,
                    "DELETE",
                    "/api/vectors",
                    payload={"filters": [{"key": "tag", "op": "EQ", "value": "drop"}]},
                )
                self.assertEqual(code, 200)
                self.assertEqual(del_flt["deleted"], 1)

                # Checkpoint to disk, then perform uncheckpointed patch + import before graceful restart
                code, _, ck = request_json(port1, "POST", "/api/admin/checkpoint")
                self.assertEqual(code, 200)
                self.assertTrue(ck["success"])
                self.assertEqual((data_dir / "wal.nbw").stat().st_size, 64)

                code, _, patch2 = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/patch",
                    payload={"items": [{"id": 10, "metadata": {"extra": 7}}]},
                )
                self.assertEqual(code, 200)
                self.assertEqual(patch2["patched"], 1)

                code, _, imp3 = request_raw(
                    port1,
                    "POST",
                    "/api/vectors/import",
                    body_text=json.dumps(
                        {
                            "id": 50,
                            "vector": [0.0, 0.6, 0.8],
                            "metadata": {"tag": "late"},
                            "text": "imported after checkpoint",
                        }
                    ),
                    headers=ndjson_hdr,
                )
                self.assertEqual(code, 201)
                self.assertEqual(imp3["imported"], 1)
                self.assertGreater((data_dir / "wal.nbw").stat().st_size, 64)

                self.assertEqual(daemon1.stop(signal.SIGTERM), 0, msg=daemon1.stderr)

            # Verify persisted state after daemon restart
            with NbasedProcess(args) as daemon2:
                port2 = daemon2.wait_ready()

                code, _, stats = request_json(port2, "GET", "/stats")
                self.assertEqual(code, 200)
                self.assertEqual(stats["active_vectors"], 3)

                code, _, batch = request_json(
                    port2,
                    "POST",
                    "/api/vectors/get",
                    payload={
                        "ids": [10, 20, 30, 40, 50],
                        "includeVector": True,
                        "includeMetadata": True,
                        "includeText": True,
                    },
                )
                self.assertEqual(code, 200)
                self.assertEqual(batch["foundCount"], 3)
                by_id = {item["id"]: item for item in batch["results"]}

                self.assertTrue(by_id[10]["found"])
                self.assertEqual(by_id[10]["metadata"], {"tag": "kept", "rank": 10, "extra": 7})
                self.assertIsNone(by_id[10]["text"])

                self.assertFalse(by_id[20]["found"])
                self.assertFalse(by_id[40]["found"])

                self.assertTrue(by_id[30]["found"])
                self.assertAlmostEqual(by_id[30]["vector"][0], 0.5, places=5)
                self.assertEqual(by_id[30]["metadata"], {"tag": "keep", "rank": 3, "status": "patched"})
                self.assertEqual(by_id[30]["text"], "patched thirty text")

                self.assertTrue(by_id[50]["found"])
                self.assertEqual(by_id[50]["metadata"], {"tag": "late"})
                self.assertEqual(by_id[50]["text"], "imported after checkpoint")

                self.assertEqual(daemon2.stop(signal.SIGTERM), 0, msg=daemon2.stderr)

    def test_upsert_text_hybrid_graph_and_wal_restart_persistence(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbased-graph-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "2",
                "--data-dir",
                str(data_dir),
            ]

            def verify_queries(port: int) -> None:
                code, _, txt_res = request_json(
                    port,
                    "POST",
                    "/api/search/text",
                    payload={
                        "query": "paxos consensus",
                        "k": 5,
                        "includeMetadata": True,
                        "includeText": True,
                        "filters": {"group": "sys"},
                    },
                )
                self.assertEqual(code, 200)
                self.assertGreaterEqual(txt_res["count"], 1)
                self.assertEqual(txt_res["results"][0]["id"], 2)
                self.assertEqual(txt_res["results"][0]["metadata"]["group"], "sys")
                self.assertIn("paxos", txt_res["results"][0]["text"])
                for row in txt_res["results"]:
                    self.assertEqual(row["metadata"]["group"], "sys")

                code, _, hyb_res = request_json(
                    port,
                    "POST",
                    "/api/search/hybrid",
                    payload={
                        "query": [0.99, 0.141067, 0.0],
                        "text": "raft consensus",
                        "k": 3,
                        "alpha": 0.5,
                        "rrfK": 60,
                        "includeMetadata": True,
                        "includeText": True,
                    },
                )
                self.assertEqual(code, 200)
                self.assertEqual(hyb_res["count"], 3)
                top_two = {hyb_res["results"][0]["id"], hyb_res["results"][1]["id"]}
                self.assertEqual(top_two, {1, 2})
                self.assertEqual(hyb_res["results"][0]["id"], 1)
                self.assertEqual(hyb_res["results"][0]["metadata"]["tier"], 1)
                self.assertIn("raft", hyb_res["results"][0]["text"])

                code, _, rel_res = request_json(
                    port,
                    "POST",
                    "/api/search/relationships",
                    payload={"kNeighbors": 1, "maxDistance": 0.25},
                )
                self.assertEqual(code, 200)
                self.assertGreaterEqual(rel_res["count"], 2)
                edge_pairs = {frozenset((e["src"], e["dst"])) for e in rel_res["edges"]}
                self.assertEqual(edge_pairs, {frozenset((1, 2)), frozenset((3, 4))})
                for e in rel_res["edges"]:
                    self.assertLess(e["weight"], 0.25)

                code, _, comm_res = request_json(
                    port,
                    "POST",
                    "/api/search/communities",
                    payload={"kNeighbors": 1, "maxDistance": 0.25},
                )
                self.assertEqual(code, 200)
                self.assertEqual(comm_res["community_count"], 2)
                comm_map = {c["id"]: c["community"] for c in comm_res["communities"]}
                self.assertEqual(set(comm_map.keys()), {1, 2, 3, 4})
                self.assertEqual(comm_map[1], comm_map[2])
                self.assertEqual(comm_map[3], comm_map[4])
                self.assertNotEqual(comm_map[1], comm_map[3])

                code, _, sys_comm = request_json(
                    port,
                    "POST",
                    "/api/search/communities",
                    payload={
                        "kNeighbors": 1,
                        "maxDistance": 0.25,
                        "filters": [{"key": "group", "op": "EQ", "value": "sys"}],
                    },
                )
                self.assertEqual(code, 200)
                self.assertEqual(sys_comm["community_count"], 1)
                self.assertEqual({c["id"] for c in sys_comm["communities"]}, {1, 2})

            with NbasedProcess(args) as daemon1:
                port1 = daemon1.wait_ready()

                # First upsert creates ids 1, 2, 3 across two distinct clusters
                code, _, up1 = request_json(
                    port1,
                    "POST",
                    "/api/vectors/upsert",
                    payload={
                        "vectors": [
                            {
                                "id": 1,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"group": "sys", "tier": 1},
                                "text": "distributed raft consensus protocol",
                            },
                            {
                                "id": 2,
                                "vector": [0.98, 0.198997, 0.0],
                                "metadata": {"group": "sys", "tier": 2},
                                "text": "temporary consensus draft",
                            },
                            {
                                "id": 3,
                                "vector": [0.0, 0.0, 1.0],
                                "metadata": {"group": "ml", "tier": 1},
                                "text": "neural vector quantization index",
                            },
                        ]
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(up1["success"])

                # Second upsert overwrites id 2 text/metadata and inserts id 4
                code, _, up2 = request_json(
                    port1,
                    "POST",
                    "/api/vectors/upsert",
                    payload={
                        "vectors": [
                            {
                                "id": 2,
                                "vector": [0.98, 0.198997, 0.0],
                                "metadata": {"group": "sys", "tier": 2},
                                "text": "distributed paxos consensus state machine",
                            },
                            {
                                "id": 4,
                                "vector": [0.0, 0.198997, 0.98],
                                "metadata": {"group": "ml", "tier": 2},
                                "text": "vector quantization hnsw graph",
                            },
                        ]
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(up2["success"])

                verify_queries(port1)
                self.assertEqual(daemon1.stop(signal.SIGTERM), 0, msg=daemon1.stderr)

            # Restart daemon and verify WAL-persisted text, hybrid, and graph results match
            with NbasedProcess(args) as daemon2:
                port2 = daemon2.wait_ready()
                code, _, stats2 = request_json(port2, "GET", "/stats")
                self.assertEqual(code, 200)
                self.assertEqual(stats2["active_vectors"], 4)
                verify_queries(port2)
                self.assertEqual(daemon2.stop(signal.SIGTERM), 0, msg=daemon2.stderr)

    def test_batch_and_radius_search_endpoints(self) -> None:
        args = [
            "--host",
            "127.0.0.1",
            "--port",
            "0",
            "--dim",
            "3",
            "--metric",
            "euclidean",
            "--workers",
            "2",
            "--cache-size",
            "16",
        ]
        with NbasedProcess(args) as daemon:
            port = daemon.wait_ready()

            code, _, added = request_json(
                port,
                "POST",
                "/api/vectors",
                payload={
                    "vectors": [
                        {
                            "id": 1,
                            "vector": [1.0, 0.0, 0.0],
                            "metadata": {"ns": "a", "tier": 1},
                            "text": "fast consensus raft",
                        },
                        {
                            "id": 2,
                            "vector": [0.9, 0.1, 0.0],
                            "metadata": {"ns": "a", "tier": 2},
                            "text": "paxos replication log",
                        },
                        {
                            "id": 3,
                            "vector": [0.0, 1.0, 0.0],
                            "metadata": {"ns": "b", "tier": 1},
                            "text": "vector quantizer codebook",
                        },
                        {
                            "id": 4,
                            "vector": [0.0, 0.0, 1.0],
                            "metadata": {"ns": "b", "tier": 2},
                            "text": "hnsw graph traversal",
                        },
                    ]
                },
            )
            self.assertIn(code, (200, 201))
            self.assertTrue(added["success"])

            # Parallel POST /api/search/batch with maxDistance + include flags
            code, _, sbatch = request_json(
                port,
                "POST",
                "/api/search/batch",
                payload={
                    "queries": [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]],
                    "k": 3,
                    "maxDistance": 0.5,
                    "threads": 2,
                    "includeMetadata": True,
                    "includeVectors": True,
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual([r["id"] for r in sbatch["results"][0]], [1, 2])
            self.assertEqual([r["id"] for r in sbatch["results"][1]], [3])
            self.assertEqual(sbatch["results"][0][0]["metadata"]["ns"], "a")
            self.assertEqual(sbatch["results"][0][0]["text"], "fast consensus raft")
            self.assertEqual(sbatch["results"][0][0]["vector"], [1.0, 0.0, 0.0])

            # Filtered POST /api/search/batch restricts candidates to ns=a
            code, _, fbatch = request_json(
                port,
                "POST",
                "/api/search/batch",
                payload={
                    "queries": [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]],
                    "k": 3,
                    "maxDistance": 0.5,
                    "threads": 2,
                    "filters": {"ns": "a"},
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual([r["id"] for r in fbatch["results"][0]], [1, 2])
            self.assertEqual(fbatch["results"][1], [])

            # POST /api/search/radius with metadata filter and skipCache
            code, _, srad = request_json(
                port,
                "POST",
                "/api/search/radius",
                payload={
                    "query": [1.0, 0.0, 0.0],
                    "maxDistance": 0.3,
                    "maxResults": 5,
                    "skipCache": True,
                    "includeMetadata": True,
                    "includeText": False,
                    "filters": [{"key": "ns", "op": "EQ", "value": "a"}],
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(srad["count"], 2)
            self.assertEqual([r["id"] for r in srad["results"]], [1, 2])
            self.assertNotIn("text", srad["results"][0])

            # Parallel POST /api/search/radius/batch
            code, _, rbatch = request_json(
                port,
                "POST",
                "/api/search/radius/batch",
                payload={
                    "queries": [[1.0, 0.0, 0.0], [0.0, 0.0, 1.0]],
                    "maxDistance": 0.3,
                    "limit": 5,
                    "threads": 2,
                    "includeMetadata": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(rbatch["queryCount"], 2)
            self.assertEqual([r["id"] for r in rbatch["results"][0]], [1, 2])
            self.assertEqual([r["id"] for r in rbatch["results"][1]], [4])

            # Parallel POST /api/search/text/batch with metadata filter
            code, _, tbatch = request_json(
                port,
                "POST",
                "/api/search/text/batch",
                payload={
                    "queries": ["consensus raft", "graph traversal"],
                    "k": 2,
                    "threads": 2,
                    "filters": {"ns": "a"},
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(tbatch["queryCount"], 2)
            self.assertEqual(tbatch["results"][0][0]["id"], 1)
            self.assertEqual(tbatch["results"][0][0]["text"], "fast consensus raft")
            self.assertEqual(tbatch["results"][1], [])

            # Parallel POST /api/search/hybrid/batch (packed vectors & mixed text-only fallback)
            code, _, hbatch = request_json(
                port,
                "POST",
                "/api/search/hybrid/batch",
                payload={
                    "queries": [
                        {"query": [1.0, 0.0, 0.0], "text": "consensus"},
                        {"query": [0.0, 0.0, 1.0], "text": "graph"},
                    ],
                    "k": 2,
                    "alpha": 0.5,
                    "rrfK": 60,
                    "threads": 2,
                    "includeMetadata": True,
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(hbatch["queryCount"], 2)
            self.assertEqual(hbatch["results"][0][0]["id"], 1)
            self.assertEqual(hbatch["results"][1][0]["id"], 4)
            self.assertEqual(hbatch["results"][1][0]["metadata"]["ns"], "b")

            code, _, hmixed = request_json(
                port,
                "POST",
                "/api/search/hybrid/batch",
                payload={
                    "queries": [
                        {"query": [1.0, 0.0, 0.0], "text": "raft"},
                        {"text": "quantizer codebook"},
                    ],
                    "k": 2,
                    "threads": 2,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(hmixed["queryCount"], 2)
            self.assertEqual(hmixed["results"][0][0]["id"], 1)
            self.assertEqual(hmixed["results"][1][0]["id"], 3)

            self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_subresource_attr_endpoints_and_wal_restart(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbased-sub-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "2",
                "--data-dir",
                str(data_dir),
            ]

            with NbasedProcess(args) as daemon1:
                port1 = daemon1.wait_ready()

                # Create vectors via PUT /api/vectors/:id
                code, _, p10 = request_json(
                    port1,
                    "PUT",
                    "/api/vectors/10",
                    payload={
                        "vector": [1.0, 0.0, 0.0],
                        "metadata": {"role": "primary", "v": 1},
                        "text": "ten initial text",
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(p10["success"])

                code, _, _ = request_json(
                    port1,
                    "PUT",
                    "/api/vectors/20",
                    payload={"vector": [0.98, 0.198997, 0.0]},
                )
                self.assertIn(code, (200, 201))

                code, _, _ = request_json(
                    port1,
                    "PUT",
                    "/api/vectors/30",
                    payload={"vector": [0.0, 0.0, 1.0]},
                )
                self.assertIn(code, (200, 201))

                # HEAD and /exists probes
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/10")[0], 200)
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/999")[0], 404)
                code, _, ex10 = request_json(port1, "GET", "/api/vectors/10/exists")
                self.assertEqual(code, 200)
                self.assertTrue(ex10["exists"])
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/10/metadata")[0], 200)
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/10/text")[0], 200)
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/20/text")[0], 404)

                # Batch metadata set/update/get and batch text set/get/delete
                code, _, _ = request_json(
                    port1,
                    "POST",
                    "/api/vectors/metadata",
                    payload={
                        "items": [
                            {"id": 10, "metadata": {"role": "replaced", "v": 2}},
                            {"id": 20, "metadata": {"role": "secondary", "v": 2}},
                        ]
                    },
                )
                self.assertEqual(code, 200)

                code, _, _ = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/metadata",
                    payload={
                        "items": [
                            {"id": 20, "metadata": {"stage": "beta"}},
                            {"id": 30, "metadata": {"role": "ephemeral"}},
                        ]
                    },
                )
                self.assertEqual(code, 200)

                code, _, mget = request_json(
                    port1, "POST", "/api/vectors/metadata/get", payload={"ids": [10, 20, 999]}
                )
                self.assertEqual(code, 200)
                m_by_id = {r["id"]: r for r in mget["results"]}
                self.assertEqual(m_by_id[10]["metadata"], {"role": "replaced", "v": 2})
                self.assertEqual(m_by_id[20]["metadata"], {"role": "secondary", "v": 2, "stage": "beta"})
                self.assertFalse(m_by_id[999]["found"])

                code, _, _ = request_json(
                    port1,
                    "POST",
                    "/api/vectors/text",
                    payload={
                        "items": [
                            {"id": 20, "text": "twenty batch text"},
                            {"id": 30, "text": "thirty batch text"},
                        ]
                    },
                )
                self.assertEqual(code, 200)
                code, _, tget = request_json(
                    port1, "POST", "/api/vectors/text/get", payload={"ids": [10, 20, 30]}
                )
                self.assertEqual(code, 200)
                t_by_id = {r["id"]: r for r in tget["results"]}
                self.assertEqual(t_by_id[20]["text"], "twenty batch text")
                self.assertEqual(t_by_id[30]["text"], "thirty batch text")

                code, _, _ = request_json(
                    port1, "DELETE", "/api/vectors/text", payload={"ids": [20]}
                )
                self.assertEqual(code, 200)
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/20/text")[0], 404)

                # Sub-resource :id updates (PATCH /api/vectors/:id, PUT/PATCH /metadata, PUT/DELETE /text)
                code, _, _ = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/10",
                    payload={"metadata": {"extra": "kept"}, "text": "ten patched text"},
                )
                self.assertEqual(code, 200)

                code, _, _ = request_json(
                    port1,
                    "PUT",
                    "/api/vectors/20/metadata",
                    payload={"metadata": {"role": "clean", "v": 3}},
                )
                self.assertEqual(code, 200)
                code, _, _ = request_json(
                    port1,
                    "PATCH",
                    "/api/vectors/20/metadata",
                    payload={"metadata": {"pinned": True}},
                )
                self.assertEqual(code, 200)
                code, _, m20 = request_json(port1, "GET", "/api/vectors/20/metadata")
                self.assertEqual(code, 200)
                self.assertEqual(m20["metadata"], {"role": "clean", "v": 3, "pinned": True})

                code, _, _ = request_json(
                    port1,
                    "PUT",
                    "/api/vectors/30/text",
                    payload={"text": "thirty single put text"},
                )
                self.assertEqual(code, 200)
                code, _, t30 = request_json(port1, "GET", "/api/vectors/30/text")
                self.assertEqual(code, 200)
                self.assertEqual(t30["text"], "thirty single put text")
                self.assertEqual(
                    request_json(port1, "DELETE", "/api/vectors/30/metadata")[0], 200
                )
                self.assertEqual(
                    request_json(port1, "DELETE", "/api/vectors/30/text")[0], 200
                )

                # POST /api/vectors/:id/similar
                code, _, sim10 = request_json(
                    port1,
                    "POST",
                    "/api/vectors/10/similar",
                    payload={"k": 2, "maxDistance": 0.25, "includeMetadata": True, "includeText": True},
                )
                self.assertEqual(code, 200)
                self.assertEqual(sim10["count"], 1)
                self.assertEqual(sim10["results"][0]["id"], 20)
                self.assertEqual(sim10["results"][0]["metadata"]["pinned"], True)
                self.assertIsNone(sim10["results"][0]["text"])

                # Delete id 30 via DELETE /api/vectors/:id
                self.assertEqual(request_json(port1, "DELETE", "/api/vectors/30")[0], 200)
                self.assertEqual(request_json(port1, "HEAD", "/api/vectors/30")[0], 404)

                self.assertEqual(daemon1.stop(signal.SIGTERM), 0, msg=daemon1.stderr)

            # Restart daemon and verify all sub-resource and attr mutations persisted
            with NbasedProcess(args) as daemon2:
                port2 = daemon2.wait_ready()

                self.assertEqual(request_json(port2, "HEAD", "/api/vectors/30")[0], 404)
                self.assertEqual(request_json(port2, "HEAD", "/api/vectors/20/text")[0], 404)

                code, _, v10 = request_json(
                    port2,
                    "GET",
                    "/api/vectors/10?includeVector=true&includeMetadata=true&includeText=true",
                )
                self.assertEqual(code, 200)
                self.assertEqual(
                    v10["metadata"], {"role": "replaced", "v": 2, "extra": "kept"}
                )
                self.assertEqual(v10["text"], "ten patched text")

                code, _, mget2 = request_json(
                    port2, "POST", "/api/vectors/metadata/get", payload={"ids": [20]}
                )
                self.assertEqual(code, 200)
                self.assertEqual(
                    mget2["results"][0]["metadata"], {"role": "clean", "v": 3, "pinned": True}
                )

                code, _, sim10_after = request_json(
                    port2, "GET", "/api/vectors/10/similar?k=2&maxDistance=0.25&includeMetadata=true"
                )
                self.assertEqual(code, 200)
                self.assertEqual(sim10_after["results"][0]["id"], 20)
                self.assertEqual(sim10_after["results"][0]["metadata"]["role"], "clean")

                self.assertEqual(daemon2.stop(signal.SIGTERM), 0, msg=daemon2.stderr)

    def test_similar_metadata_distance_and_rerank_endpoints(self) -> None:
        args = [
            "--host",
            "127.0.0.1",
            "--port",
            "0",
            "--dim",
            "3",
            "--metric",
            "cosine",
            "--workers",
            "2",
        ]
        with NbasedProcess(args) as daemon:
            port = daemon.wait_ready()

            code, _, added = request_json(
                port,
                "POST",
                "/api/vectors",
                payload={
                    "vectors": [
                        {
                            "id": 1,
                            "vector": [1.0, 0.0, 0.0],
                            "metadata": {"cat": "a", "boost": 1.0},
                            "text": "first doc",
                        },
                        {
                            "id": 2,
                            "vector": [0.98, 0.198997, 0.0],
                            "metadata": {"cat": "a", "boost": 3.0},
                            "text": "second doc",
                        },
                        {
                            "id": 3,
                            "vector": [0.9, 0.43589, 0.0],
                            "metadata": {"cat": "a", "boost": 0.2},
                            "text": "third doc",
                        },
                        {
                            "id": 4,
                            "vector": [0.0, 0.0, 1.0],
                            "metadata": {"cat": "b", "boost": 5.0},
                            "text": "fourth doc",
                        },
                    ]
                },
            )
            self.assertIn(code, (200, 201))
            self.assertTrue(added["success"])

            # POST /api/search/similar with threads, maxDistance, and filters
            code, _, sim = request_json(
                port,
                "POST",
                "/api/search/similar",
                payload={
                    "ids": [1, 4],
                    "k": 2,
                    "maxDistance": 0.25,
                    "threads": 2,
                    "filters": {"cat": "a"},
                    "includeMetadata": True,
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(sim["count"], 2)
            self.assertEqual([r["id"] for r in sim["results"][0]], [2, 3])
            self.assertEqual(sim["results"][0][0]["metadata"]["cat"], "a")
            self.assertEqual(sim["results"][0][0]["text"], "second doc")
            self.assertEqual(sim["results"][1], [])

            # Missing source ID returns 404
            code, _, sim_err = request_json(
                port, "POST", "/api/search/similar", payload={"ids": [1, 999], "k": 2}
            )
            self.assertEqual(code, 404)
            self.assertIn("not found", sim_err["error"].lower())

            # POST /api/search/metadata pagination + include* flags
            code, _, mpage = request_json(
                port,
                "POST",
                "/api/search/metadata",
                payload={
                    "filters": [{"key": "cat", "op": "EQ", "value": "a"}],
                    "offset": 1,
                    "limit": 1,
                    "includeMetadata": True,
                    "includeVectors": True,
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(mpage["total"], 3)
            self.assertEqual(mpage["offset"], 1)
            self.assertEqual(mpage["limit"], 1)
            self.assertEqual(mpage["count"], 1)
            self.assertEqual(len(mpage["results"]), 1)
            self.assertEqual(mpage["results"][0]["metadata"]["cat"], "a")
            self.assertEqual(len(mpage["results"][0]["vector"]), 3)
            self.assertIn("doc", mpage["results"][0]["text"])

            # POST /api/distance works across arbitrary dimensions and metrics
            code, _, deucl = request_json(
                port,
                "POST",
                "/api/distance",
                payload={
                    "metric": "euclidean",
                    "query": [1.0, 0.0, 0.0, 0.0],
                    "vectors": [[1.0, 0.0, 0.0, 0.0], [4.0, 4.0, 0.0, 0.0]],
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(deucl["metric"], "euclidean")
            self.assertEqual(deucl["dimension"], 4)
            self.assertEqual(deucl["count"], 2)
            self.assertAlmostEqual(deucl["distances"][0], 0.0, places=5)
            self.assertAlmostEqual(deucl["distances"][1], 5.0, places=5)

            code, _, dmanh = request_json(
                port,
                "POST",
                "/api/distance",
                payload={"metric": "manhattan", "query": [1.0, 2.0], "vectors": [[4.0, 6.0]]},
            )
            self.assertEqual(code, 200)
            self.assertEqual(dmanh["metric"], "manhattan")
            self.assertAlmostEqual(dmanh["distances"][0], 7.0, places=5)

            # POST /api/rerank across standard, diversity, and weighted modes
            code, _, rr_std = request_json(
                port,
                "POST",
                "/api/rerank",
                payload={
                    "method": "standard",
                    "k": 2,
                    "candidates": [{"id": 2, "distance": 0.2}, {"id": 1, "distance": 0.1}],
                    "includeMetadata": True,
                    "includeText": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(rr_std["method"], "standard")
            self.assertEqual([r["id"] for r in rr_std["results"]], [1, 2])
            self.assertEqual(rr_std["results"][0]["text"], "first doc")

            code, _, rr_div = request_json(
                port,
                "POST",
                "/api/rerank",
                payload={
                    "method": "diversity",
                    "k": 2,
                    "lambda": 0.5,
                    "candidates": [
                        {"id": 1, "distance": 0.1},
                        {"id": 2, "distance": 0.15},
                        {"id": 4, "distance": 0.3},
                    ],
                    "includeMetadata": False,
                    "includeVectors": True,
                    "includeText": False,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(rr_div["method"], "diversity")
            self.assertEqual(rr_div["count"], 2)
            self.assertEqual(len(rr_div["results"][0]["vector"]), 3)
            self.assertNotIn("metadata", rr_div["results"][0])
            self.assertNotIn("text", rr_div["results"][0])

            code, _, rr_wt = request_json(
                port,
                "POST",
                "/api/rerank",
                payload={
                    "method": "weighted",
                    "k": 2,
                    "weights": {"boost": 1.0},
                    "candidates": [{"id": 1, "distance": 0.1}, {"id": 2, "distance": 0.2}],
                    "includeMetadata": True,
                },
            )
            self.assertEqual(code, 200)
            self.assertEqual(rr_wt["method"], "weighted")
            self.assertEqual(rr_wt["count"], 2)
            self.assertEqual({r["id"] for r in rr_wt["results"]}, {1, 2})
            self.assertIn("boost", rr_wt["results"][0]["metadata"])

            self.assertEqual(daemon.stop(signal.SIGTERM), 0, msg=daemon.stderr)

    def test_list_count_exists_and_uint64_boundaries(self) -> None:
        u64_max_str = "18446744073709551615"
        u64_max_int = 18446744073709551615
        u64_overflow = "18446744073709551616"

        with tempfile.TemporaryDirectory(prefix="nbased-list-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "db"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "euclidean",
                "--workers",
                "2",
                "--data-dir",
                str(data_dir),
            ]

            def check_list_count_exists(port: int) -> None:
                code, _, lst_default = request_json(port, "GET", "/api/vectors")
                self.assertEqual(code, 200)
                self.assertEqual(lst_default["total"], 3)
                self.assertEqual(lst_default["offset"], 0)
                self.assertEqual(lst_default["limit"], 50)
                self.assertEqual(lst_default["count"], 3)
                self.assertEqual(lst_default["ids"], [0, 100, u64_max_int])
                self.assertNotIn("vector", lst_default["results"][0])
                self.assertNotIn("metadata", lst_default["results"][0])

                code, _, lst_page = request_json(
                    port,
                    "GET",
                    "/api/vectors?offset=1&limit=2&includeVectors=true&includeMetadata=true&includeText=true",
                )
                self.assertEqual(code, 200)
                self.assertEqual(lst_page["total"], 3)
                self.assertEqual(lst_page["offset"], 1)
                self.assertEqual(lst_page["limit"], 2)
                self.assertEqual(lst_page["count"], 2)
                self.assertEqual(lst_page["ids"], [100, u64_max_int])
                self.assertEqual(lst_page["results"][1]["id"], u64_max_int)
                self.assertEqual(lst_page["results"][1]["vector"], [0.0, 0.0, 1.0])
                self.assertEqual(lst_page["results"][1]["metadata"], {"tier": "edge"})
                self.assertEqual(lst_page["results"][1]["text"], "max edge")

                for bad_qs in ("?limit=0", "?limit=10001", "?offset=notnum"):
                    bcode, _, _ = request_json(port, "GET", f"/api/vectors{bad_qs}")
                    self.assertEqual(bcode, 400, msg=bad_qs)

                code, _, cnt_all = request_json(port, "GET", "/api/vectors/count")
                self.assertEqual(code, 200)
                self.assertEqual(cnt_all["count"], 3)

                code, _, cnt_edge = request_json(
                    port, "POST", "/api/vectors/count", payload={"filters": {"tier": "edge"}}
                )
                self.assertEqual(code, 200)
                self.assertEqual(cnt_edge["count"], 2)

                code, _, cnt_zero = request_json(
                    port, "POST", "/api/vectors/count", payload={"filters": {"tier": "none"}}
                )
                self.assertEqual(code, 200)
                self.assertEqual(cnt_zero["count"], 0)

                code, _, cnt_bad = request_json(
                    port, "POST", "/api/vectors/count", payload={"filters": "bad"}
                )
                self.assertEqual(code, 400)
                self.assertIn("error", cnt_bad)

                code, _, ex = request_json(
                    port,
                    "POST",
                    "/api/vectors/exists",
                    payload={"ids": [0, u64_max_str, 999]},
                )
                self.assertEqual(code, 200)
                self.assertEqual(ex["count"], 3)
                self.assertEqual(ex["existingCount"], 2)
                self.assertEqual(
                    ex["results"],
                    [
                        {"id": 0, "exists": True},
                        {"id": u64_max_int, "exists": True},
                        {"id": 999, "exists": False},
                    ],
                )

                code, _, ex_bad = request_json(
                    port,
                    "POST",
                    "/api/vectors/exists",
                    payload={"ids": [u64_overflow]},
                )
                self.assertEqual(code, 400)
                self.assertIn("error", ex_bad)

            with NbasedProcess(args) as daemon1:
                port1 = daemon1.wait_ready()
                code, _, inserted = request_json(
                    port1,
                    "POST",
                    "/api/vectors",
                    payload={
                        "vectors": [
                            {
                                "id": 0,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"tier": "edge"},
                                "text": "zero edge",
                            },
                            {
                                "id": 100,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"tier": "mid"},
                                "text": "mid record",
                            },
                            {
                                "id": u64_max_str,
                                "vector": [0.0, 0.0, 1.0],
                                "metadata": {"tier": "edge"},
                                "text": "max edge",
                            },
                        ]
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(inserted["success"])
                check_list_count_exists(port1)
                self.assertEqual(daemon1.stop(signal.SIGTERM), 0, msg=daemon1.stderr)

            with NbasedProcess(args) as daemon2:
                port2 = daemon2.wait_ready()
                check_list_count_exists(port2)
                self.assertEqual(daemon2.stop(signal.SIGTERM), 0, msg=daemon2.stderr)

    def test_export_filters_ids_include_flags_and_wal_restart(self) -> None:
        u64_max_str = "18446744073709551615"
        u64_max_int = 18446744073709551615
        u64_overflow = "18446744073709551616"

        def request_ndjson(
            port: int,
            method: str,
            path: str,
            payload: dict | None = None,
        ) -> tuple[int, dict[str, str], list[dict]]:
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5.0)
            try:
                headers = {}
                body_bytes = None
                if payload is not None:
                    body_bytes = json.dumps(payload).encode("utf-8")
                    headers["Content-Type"] = "application/json"
                conn.request(method, path, body=body_bytes, headers=headers)
                resp = conn.getresponse()
                raw = resp.read().decode("utf-8", errors="replace")
                resp_headers = {k.lower(): v for k, v in resp.getheaders()}
                rows = [json.loads(line) for line in raw.splitlines() if line.strip()]
                return resp.status, resp_headers, rows
            finally:
                conn.close()

        with tempfile.TemporaryDirectory(prefix="nbase-nbased-export-") as tmpdir:
            data_dir = pathlib.Path(tmpdir) / "data"
            args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "1",
                "--data-dir",
                str(data_dir),
            ]

            def check_exports(port: int) -> None:
                code, hdrs, all_rows = request_ndjson(port, "GET", "/api/vectors/export")
                self.assertEqual(code, 200)
                self.assertIn("application/x-ndjson", hdrs.get("content-type", ""))
                self.assertEqual({r["id"] for r in all_rows}, {0, 10, 20, u64_max_int})
                for row in all_rows:
                    self.assertIn("vector", row)
                    self.assertIn("metadata", row)
                    self.assertIn("text", row)

                code, _, meta_only = request_ndjson(
                    port,
                    "GET",
                    "/api/vectors/export?includeVectors=false&includeMetadata=true&includeText=false",
                )
                self.assertEqual(code, 200)
                self.assertEqual({r["id"] for r in meta_only}, {0, 10, 20, u64_max_int})
                for row in meta_only:
                    self.assertNotIn("vector", row)
                    self.assertIn("metadata", row)
                    self.assertNotIn("text", row)

                code, _, prod_rows = request_ndjson(
                    port,
                    "POST",
                    "/api/vectors/export",
                    payload={"filters": {"env": "prod"}, "includeVectors": False},
                )
                self.assertEqual(code, 200)
                self.assertEqual({r["id"] for r in prod_rows}, {0, 10, u64_max_int})
                for row in prod_rows:
                    self.assertNotIn("vector", row)
                    self.assertEqual(row["metadata"]["env"], "prod")
                    self.assertIn("text", row)

                code, _, intersect_rows = request_ndjson(
                    port,
                    "POST",
                    "/api/vectors/export",
                    payload={
                        "ids": [0, 20, u64_max_str, 9999],
                        "filters": {"env": "prod"},
                        "includeMetadata": False,
                        "includeText": True,
                    },
                )
                self.assertEqual(code, 200)
                self.assertEqual({r["id"] for r in intersect_rows}, {0, u64_max_int})
                for row in intersect_rows:
                    self.assertIn("vector", row)
                    self.assertNotIn("metadata", row)
                    self.assertIn("text", row)

                for empty_payload in (
                    {"ids": [], "filters": {"env": "prod"}},
                    {"ids": [20], "filters": {"env": "prod"}},
                    {"filters": {"env": "missing"}},
                ):
                    ecode, ehdrs, erows = request_ndjson(
                        port, "POST", "/api/vectors/export", payload=empty_payload
                    )
                    self.assertEqual(ecode, 200, msg=f"payload={empty_payload}")
                    self.assertIn("application/x-ndjson", ehdrs.get("content-type", ""))
                    self.assertEqual(erows, [], msg=f"payload={empty_payload}")

                for bad_payload in (
                    {"ids": [u64_overflow]},
                    {"ids": "bad"},
                    {"filters": "bad"},
                    {"includeVectors": "yes"},
                ):
                    bcode, _, bbody = request_json(
                        port, "POST", "/api/vectors/export", payload=bad_payload
                    )
                    self.assertEqual(bcode, 400, msg=f"payload={bad_payload}")
                    self.assertIn("error", bbody)

                mcode, _, _ = request_json(port, "PUT", "/api/vectors/export")
                self.assertEqual(mcode, 405)

            with NbasedProcess(args) as daemon1:
                port1 = daemon1.wait_ready()
                for method, path, payload in (
                    ("GET", "/api/vectors/export", None),
                    ("POST", "/api/vectors/export", {}),
                ):
                    ecode, _, erows = request_ndjson(port1, method, path, payload=payload)
                    self.assertEqual(ecode, 200)
                    self.assertEqual(erows, [])

                code, _, inserted = request_json(
                    port1,
                    "POST",
                    "/api/vectors",
                    payload={
                        "vectors": [
                            {
                                "id": 0,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"env": "prod", "tier": "edge"},
                                "text": "export zero prod",
                            },
                            {
                                "id": 10,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"env": "prod", "tier": "core"},
                                "text": "export ten prod",
                            },
                            {
                                "id": 20,
                                "vector": [0.0, 0.0, 1.0],
                                "metadata": {"env": "dev", "tier": "edge"},
                                "text": "export twenty dev",
                            },
                            {
                                "id": u64_max_str,
                                "vector": [0.6, 0.8, 0.0],
                                "metadata": {"env": "prod", "tier": "edge"},
                                "text": "export max prod",
                            },
                        ]
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertTrue(inserted["success"])
                check_exports(port1)
                self.assertEqual(daemon1.stop(signal.SIGTERM), 0, msg=daemon1.stderr)

            with NbasedProcess(args) as daemon2:
                port2 = daemon2.wait_ready()
                check_exports(port2)
                self.assertEqual(daemon2.stop(signal.SIGTERM), 0, msg=daemon2.stderr)

    def test_docker_backup_verify_restore_roundtrip_with_wal_crash(self) -> None:
        u64_max_str = "18446744073709551615"
        u64_max_int = 18446744073709551615
        docker_dir = REPO_ROOT / "docker"
        backup_script = docker_dir / "backup.py"
        verify_script = docker_dir / "verify.py"
        restore_script = docker_dir / "restore.py"

        with tempfile.TemporaryDirectory(prefix="nbase-live-backup-") as tmpdir:
            tmp_path = pathlib.Path(tmpdir)
            data1_dir = tmp_path / "data1"
            data2_dir = tmp_path / "data2"
            backup_dir = tmp_path / "backups"

            src_key = "src-backup-token"
            dst_key = "dst-restore-token"
            src_headers = {"Authorization": f"Bearer {src_key}"}
            dst_headers = {"Authorization": f"Bearer {dst_key}"}

            src_args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "1",
                "--api-key",
                src_key,
                "--data-dir",
                str(data1_dir),
            ]
            dst_args = [
                "--host",
                "127.0.0.1",
                "--port",
                "0",
                "--dim",
                "3",
                "--metric",
                "cosine",
                "--workers",
                "1",
                "--api-key",
                dst_key,
                "--data-dir",
                str(data2_dir),
            ]

            # 1. Seed source daemon and SIGKILL before checkpoint to create uncheckpointed WAL
            with NbasedProcess(src_args) as src_crashed:
                port1 = src_crashed.wait_ready()
                code, _, _ = request_json(
                    port1,
                    "POST",
                    "/api/vectors",
                    headers=src_headers,
                    payload={
                        "vectors": [
                            {
                                "id": 0,
                                "vector": [1.0, 0.0, 0.0],
                                "metadata": {"role": "origin", "tag": "alpha"},
                                "text": "zero backup crash",
                            },
                            {
                                "id": 10,
                                "vector": [0.8, 0.6, 0.0],
                                "metadata": {"role": "mid", "score": 42},
                                "text": "ten backup crash",
                            },
                            {
                                "id": u64_max_str,
                                "vector": [0.0, 0.0, 1.0],
                                "metadata": {"role": "edge", "max": True},
                                "text": "uint64 max backup crash",
                            },
                        ]
                    },
                )
                self.assertIn(code, (200, 201))
                self.assertEqual(src_crashed.stop(signal.SIGKILL), -signal.SIGKILL)

            self.assertGreater((data1_dir / "wal.nbw").stat().st_size, 64)

            # 2. Restart source daemon (WAL replay), add one more uncheckpointed record, and run backup.py
            with NbasedProcess(src_args) as src_live:
                port1b = src_live.wait_ready()
                code, _, _ = request_json(
                    port1b,
                    "POST",
                    "/api/vectors",
                    headers=src_headers,
                    payload={
                        "vectors": [
                            {
                                "id": 20,
                                "vector": [0.0, 1.0, 0.0],
                                "metadata": {"role": "extra"},
                                "text": "twenty live wal",
                            }
                        ]
                    },
                )
                self.assertIn(code, (200, 201))

                b_env = os.environ.copy()
                b_env["NBASE_API_KEY"] = src_key
                b_res = subprocess.run(
                    [sys.executable, str(backup_script), f"http://127.0.0.1:{port1b}", str(backup_dir)],
                    env=b_env,
                    capture_output=True,
                    text=True,
                    timeout=30.0,
                    check=False,
                )
                self.assertEqual(b_res.returncode, 0, msg=b_res.stderr)
                self.assertEqual(src_live.stop(signal.SIGTERM), 0, msg=src_live.stderr)

            ndjson_files = list(backup_dir.glob("nbase-*.ndjson"))
            self.assertEqual(len(ndjson_files), 1)
            backup_file = ndjson_files[0]
            manifest_file = pathlib.Path(f"{backup_file}.manifest.json")
            self.assertTrue(manifest_file.is_file())
            manifest = json.loads(manifest_file.read_text(encoding="utf-8"))
            self.assertEqual(manifest["vectors"], 4)
            self.assertEqual(manifest["dimension"], 3)
            self.assertEqual(manifest["metric"], "cosine")

            # 3. Verify backup integrity offline via verify.py
            v_res = subprocess.run(
                [sys.executable, str(verify_script), str(backup_file)],
                capture_output=True,
                text=True,
                timeout=30.0,
                check=False,
            )
            self.assertEqual(v_res.returncode, 0, msg=v_res.stderr)

            # 4. Pre-seed conflicting ID 10 on target daemon; confirm preflight conflict exit 6 without --upsert, then restore --upsert
            with NbasedProcess(dst_args) as dst1:
                port2 = dst1.wait_ready()
                code, _, _ = request_json(
                    port2,
                    "POST",
                    "/api/vectors",
                    headers=dst_headers,
                    payload={"vectors": [{"id": 10, "vector": [0.0, 0.0, 1.0], "text": "stale target"}]},
                )
                self.assertIn(code, (200, 201))

                r_env = os.environ.copy()
                r_env["NBASE_API_KEY"] = dst_key
                conflict_res = subprocess.run(
                    [sys.executable, str(restore_script), f"http://127.0.0.1:{port2}", str(backup_file)],
                    env=r_env,
                    capture_output=True,
                    text=True,
                    timeout=30.0,
                    check=False,
                )
                self.assertEqual(conflict_res.returncode, 6, msg=conflict_res.stderr)

                # Stale record 10 untouched after preflight conflict failure
                code, _, cnt_pre = request_json(port2, "GET", "/api/vectors/count", headers=dst_headers)
                self.assertEqual(code, 200)
                self.assertEqual(cnt_pre["count"], 1)

                up_res = subprocess.run(
                    [sys.executable, str(restore_script), "--upsert", f"http://127.0.0.1:{port2}", str(backup_file)],
                    env=r_env,
                    capture_output=True,
                    text=True,
                    timeout=30.0,
                    check=False,
                )
                self.assertEqual(up_res.returncode, 0, msg=up_res.stderr)
                self.assertEqual(dst1.stop(signal.SIGTERM), 0, msg=dst1.stderr)

            # 5. Restart restored daemon and verify all vectors, metadata, text, and search survive WAL restart
            with NbasedProcess(dst_args) as dst2:
                port3 = dst2.wait_ready()
                code, _, cnt_post = request_json(port3, "GET", "/api/vectors/count", headers=dst_headers)
                self.assertEqual(code, 200)
                self.assertEqual(cnt_post["count"], 4)

                code, _, max_rec = request_json(
                    port3,
                    "GET",
                    f"/api/vectors/{u64_max_str}?includeMetadata=true&includeText=true",
                    headers=dst_headers,
                )
                self.assertEqual(code, 200)
                self.assertEqual(max_rec["id"], u64_max_int)
                self.assertTrue(max_rec["metadata"]["max"])
                self.assertEqual(max_rec["text"], "uint64 max backup crash")

                code, _, rec10 = request_json(
                    port3,
                    "GET",
                    "/api/vectors/10?includeMetadata=true&includeText=true",
                    headers=dst_headers,
                )
                self.assertEqual(code, 200)
                self.assertEqual(rec10["metadata"]["score"], 42)
                self.assertEqual(rec10["text"], "ten backup crash")

                code, _, srch = request_json(
                    port3,
                    "POST",
                    "/api/search",
                    headers=dst_headers,
                    payload={"query": [1.0, 0.0, 0.0], "k": 1, "includeText": True},
                )
                self.assertEqual(code, 200)
                self.assertEqual(srch["results"][0]["id"], 0)
                self.assertEqual(srch["results"][0]["text"], "zero backup crash")
                self.assertEqual(dst2.stop(signal.SIGTERM), 0, msg=dst2.stderr)

    def test_studio_static_serving_and_auth_bypass(self) -> None:
        studio_dir = REPO_ROOT / "studio"
        self.assertTrue((studio_dir / "index.html").is_file())
        with NbasedProcess(
            ["--dim", "3", "--api-key", "studio-secret", "--studio-dir", str(studio_dir)]
        ) as proc:
            port = proc.wait_ready()

            code, hdrs, body = request_raw(port, "GET", "/")
            self.assertEqual(code, 200)
            self.assertIn("text/html", hdrs.get("content-type", ""))
            self.assertIsInstance(body, str)
            self.assertIn("nbase", body.lower())

            code, hdrs, body = request_raw(port, "GET", "/app.js")
            self.assertEqual(code, 200)
            self.assertIn("javascript", hdrs.get("content-type", ""))

            code, hdrs, body = request_raw(port, "GET", "/style.css")
            self.assertEqual(code, 200)
            self.assertIn("text/css", hdrs.get("content-type", ""))

            code, hdrs, body = request_raw(port, "HEAD", "/index.html")
            self.assertEqual(code, 200)
            self.assertIn("text/html", hdrs.get("content-type", ""))
            self.assertGreater(int(hdrs.get("content-length", "0")), 0)

            code, _, _ = request_raw(port, "GET", "/../CMakeLists.txt")
            self.assertEqual(code, 401)

            code, _, _ = request_raw(port, "GET", "/api/vectors/count")
            self.assertEqual(code, 401)

            code, _, cnt = request_json(
                port,
                "GET",
                "/api/vectors/count",
                headers={"Authorization": "Bearer studio-secret"},
            )
            self.assertEqual(code, 200)
            self.assertEqual(cnt["count"], 0)
            self.assertEqual(proc.stop(signal.SIGTERM), 0, msg=proc.stderr)

    def test_multi_collection_different_dims_and_restart(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            with NbasedProcess(["--dim", "3", "--data-dir", tmpdir]) as proc:
                port = proc.wait_ready()

                code, _, listed = request_json(port, "GET", "/api/collections")
                self.assertEqual(code, 200)
                self.assertEqual(listed["count"], 1)
                self.assertEqual(listed["collections"][0]["name"], "default")
                self.assertEqual(listed["collections"][0]["dim"], 3)

                code, _, created = request_json(
                    port,
                    "POST",
                    "/api/collections",
                    payload={"name": "qwen", "dim": 5, "metric": "cosine"},
                )
                self.assertEqual(code, 201)
                self.assertEqual(created["collection"]["name"], "qwen")
                self.assertEqual(created["collection"]["dim"], 5)
                self.assertEqual(created["collection"]["metric"], "cosine")

                code, _, dup = request_json(
                    port,
                    "POST",
                    "/api/collections",
                    payload={"name": "qwen", "dim": 5},
                )
                self.assertEqual(code, 409)

                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/collections",
                    payload={"name": "bad/name", "dim": 4},
                )
                self.assertEqual(code, 400)

                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/collections/qwen/collections",
                    payload={"name": "nested", "dim": 4},
                )
                self.assertEqual(code, 400)

                # Insert into default (dim=3) and qwen (dim=5)
                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/vectors",
                    payload={"id": 1, "vector": [1.0, 0.0, 0.0], "text": "default three dim"},
                )
                self.assertEqual(code, 201)

                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/collections/qwen/vectors",
                    payload={"id": 100, "vector": [1.0, 0.0, 0.0, 0.5, 0.25], "text": "qwen five dim"},
                )
                self.assertEqual(code, 201)

                # Dimension mismatch rejected per collection
                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/vectors",
                    payload={"id": 2, "vector": [1.0, 0.0, 0.0, 0.5, 0.25]},
                )
                self.assertEqual(code, 400)

                code, _, _ = request_json(
                    port,
                    "POST",
                    "/api/collections/qwen/vectors",
                    payload={"id": 101, "vector": [1.0, 0.0, 0.0]},
                )
                self.assertEqual(code, 400)

                # Search & stats scoped to collection
                code, _, qstats = request_json(port, "GET", "/api/collections/qwen/stats")
                self.assertEqual(code, 200)
                self.assertEqual(qstats["dim"], 5)
                self.assertEqual(qstats["active_vectors"], 1)

                code, _, qres = request_json(
                    port,
                    "POST",
                    "/api/collections/qwen/search",
                    payload={"query": [1.0, 0.0, 0.0, 0.5, 0.25], "k": 1, "includeText": True},
                )
                self.assertEqual(code, 200)
                self.assertEqual(qres["results"][0]["id"], 100)
                self.assertEqual(qres["results"][0]["text"], "qwen five dim")

                # Cannot delete default
                code, _, _ = request_json(port, "DELETE", "/api/collections/default")
                self.assertEqual(code, 400)

                self.assertEqual(proc.stop(signal.SIGTERM), 0, msg=proc.stderr)

            # Restart and verify auto-discovery & persistence of qwen collection
            with NbasedProcess(["--dim", "3", "--data-dir", tmpdir]) as proc2:
                port2 = proc2.wait_ready()
                code, _, listed2 = request_json(port2, "GET", "/api/collections")
                self.assertEqual(code, 200)
                names = {c["name"] for c in listed2["collections"]}
                self.assertEqual(names, {"default", "qwen"})

                code, _, rec = request_json(
                    port2, "GET", "/api/collections/qwen/vectors/100?includeText=true"
                )
                self.assertEqual(code, 200)
                self.assertEqual(rec["text"], "qwen five dim")

                code, _, _ = request_json(port2, "DELETE", "/api/collections/qwen")
                self.assertEqual(code, 200)

                code, _, _ = request_json(port2, "GET", "/api/collections/qwen")
                self.assertEqual(code, 404)

                self.assertEqual(proc2.stop(signal.SIGTERM), 0, msg=proc2.stderr)

    def test_multi_collection_lru_eviction_and_lazy_reload(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            with NbasedProcess(
                ["--dim", "3", "--data-dir", tmpdir, "--max-active-collections", "1"]
            ) as proc:
                port = proc.wait_ready()

                # Create c1 (dim=4) and insert vector
                code, _, _ = request_json(
                    port, "POST", "/api/collections", payload={"name": "c1", "dim": 4, "metric": "cosine"}
                )
                self.assertEqual(code, 201)
                code, _, _ = request_json(
                    port, "POST", "/api/collections/c1/vectors",
                    payload={"id": 1, "vector": [1.0, 0.0, 0.0, 0.0], "text": "from c1"}
                )
                self.assertEqual(code, 201)

                # Create c2 (dim=2) -> should evict c1 (max_active_collections=1)
                code, _, _ = request_json(
                    port, "POST", "/api/collections", payload={"name": "c2", "dim": 2, "metric": "euclidean"}
                )
                self.assertEqual(code, 201)
                code, _, _ = request_json(
                    port, "POST", "/api/collections/c2/vectors",
                    payload={"id": 2, "vector": [0.5, 0.5], "text": "from c2"}
                )
                self.assertEqual(code, 201)

                # Listing must show c1 unloaded (preserving dim/count) and c2 loaded
                code, _, listed = request_json(port, "GET", "/api/collections")
                self.assertEqual(code, 200)
                by_name = {c["name"]: c for c in listed["collections"]}
                self.assertTrue(by_name["default"]["loaded"])
                self.assertFalse(by_name["c1"]["loaded"])
                self.assertEqual(by_name["c1"]["dim"], 4)
                self.assertEqual(by_name["c1"]["count"], 1)
                self.assertTrue(by_name["c2"]["loaded"])

                # Accessing c1 lazily reloads it and evicts c2
                code, _, rec1 = request_json(port, "GET", "/api/collections/c1/vectors/1?includeText=true")
                self.assertEqual(code, 200)
                self.assertEqual(rec1["text"], "from c1")

                code, _, listed2 = request_json(port, "GET", "/api/collections")
                self.assertEqual(code, 200)
                by_name2 = {c["name"]: c for c in listed2["collections"]}
                self.assertTrue(by_name2["c1"]["loaded"])
                self.assertFalse(by_name2["c2"]["loaded"])
                self.assertEqual(by_name2["c2"]["dim"], 2)
                self.assertEqual(by_name2["c2"]["count"], 1)

                # Delete unloaded collection c2 cleanly
                code, _, _ = request_json(port, "DELETE", "/api/collections/c2")
                self.assertEqual(code, 200)

                self.assertEqual(proc.stop(signal.SIGTERM), 0, msg=proc.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
