#!/usr/bin/env python3
"""Create an atomic, batched NDJSON backup from an nbase REST server."""

from __future__ import annotations

import datetime as dt
import http.client
import json
import os
import sqlite3
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import time
import uuid
from pathlib import Path

from backup_manifest import FORMAT_NAME, FORMAT_VERSION, manifest_path, normalize_base_url, sha256_file
from restore import validate_line


PAGE_SIZE = 512
MAX_ID = (1 << 64) - 1
MAX_RESPONSE_BYTES = 64 * 1024 * 1024


class NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


HTTP_OPENER = urllib.request.build_opener(NoRedirectHandler)


class RemoteError(RuntimeError):
    """The server rejected a request or could not be reached."""


class ResponseTooLarge(RemoteError):
    """A response exceeded the client's bounded read size."""


def normalize_id(value: object, context: str) -> int:
    if type(value) is str and value.isascii() and value.isdigit():
        value = int(value)
    if type(value) is not int or not 0 <= value <= MAX_ID:
        raise RuntimeError(f"{context} is not an unsigned 64-bit vector ID.")
    return value


def active_vector_count(stats: object, context: str) -> int:
    if not isinstance(stats, dict):
        raise RuntimeError(f"Server returned invalid database statistics {context}.")
    value = stats.get("active_vectors")
    if type(value) is int and value >= 0:
        return value
    if type(value) is str and value.isascii() and value.isdigit():
        return int(value)
    raise RuntimeError(f"Server returned an invalid active vector count {context}.")


def validate_export_page(records: bytes, expected_ids: list[object], offset: int, dimension: int) -> int:
    lines = records.split(b"\n")
    if lines and lines[-1] == b"":
        lines.pop()
    lines = [line.strip(b" \t\r") for line in lines]
    if len(lines) != len(expected_ids):
        raise RuntimeError(f"Export returned {len(lines)} records for {len(expected_ids)} IDs at offset {offset}.")
    actual_ids: list[int] = []
    for index, line in enumerate(lines):
        try:
            normalized = validate_line(line, offset + index + 1, dimension)
            record = json.loads(normalized)
        except (ValueError, UnicodeDecodeError, RuntimeError) as exc:
            raise RuntimeError(f"Export returned an invalid or unrestorable record at offset {offset}, record {index + 1}: {exc}") from exc
        actual_ids.append(normalize_id(record.get("id"), f"Export record {index + 1} ID"))
    expected = [normalize_id(value, f"Vector list at offset {offset}") for value in expected_ids]
    if actual_ids != expected:
        raise RuntimeError(f"Export IDs do not match the requested vector page at offset {offset}.")
    return len(lines)


def export_ids(
    base_url: str,
    api_key: str,
    ids: list[int],
    offset: int,
    dimension: int,
    output,
) -> int:
    try:
        records = request(base_url, api_key, "/api/vectors/export", {
            "ids": [str(vector_id) for vector_id in ids],
            "includeVectors": True,
            "includeMetadata": True,
            "includeText": True,
        })
    except RemoteError as exc:
        if not isinstance(exc, ResponseTooLarge) and "Request failed (413)" not in str(exc):
            raise
        if len(ids) <= 1:
            raise RemoteError(
                f"Vector {ids[0]} exceeds the 64 MiB backup response limit; reduce its payload or use a lower server response limit."
            ) from exc
        midpoint = len(ids) // 2
        left_count = export_ids(base_url, api_key, ids[:midpoint], offset, dimension, output)
        right_count = export_ids(base_url, api_key, ids[midpoint:], offset + midpoint, dimension, output)
        return left_count + right_count

    exported = validate_export_page(records, ids, offset, dimension)
    if records and not records.endswith(b"\n"):
        records += b"\n"
    output.write(records)
    return exported


def request(base_url: str, api_key: str, path: str, payload: dict | None = None) -> bytes:
    body = None if payload is None else json.dumps(payload, separators=(",", ":")).encode()
    headers = {"Accept": "application/json" if payload is None else "application/x-ndjson"}
    if body is not None:
        headers["Content-Type"] = "application/json"
    if api_key:
        headers["Authorization"] = f"Bearer {api_key}"
    for attempt in range(5):
        req = urllib.request.Request(base_url + path, data=body, headers=headers)
        try:
            with HTTP_OPENER.open(req, timeout=60) as response:
                declared_length = response.headers.get("Content-Length", "")
                if declared_length.isdigit() and int(declared_length) > MAX_RESPONSE_BYTES:
                    raise ResponseTooLarge(f"Response for {path} exceeds the 64 MiB backup limit.")
                result = response.read(MAX_RESPONSE_BYTES + 1)
                if len(result) > MAX_RESPONSE_BYTES:
                    raise ResponseTooLarge(f"Response for {path} exceeds the 64 MiB backup limit.")
                return result
        except urllib.error.HTTPError as exc:
            detail = exc.read(4096).decode("utf-8", "replace").strip()
            if exc.code == 429 and attempt < 4:
                time.sleep(1 + attempt)
                continue
            raise RemoteError(f"Request failed ({exc.code}) for {path}: {detail}") from exc
        except http.client.HTTPException as exc:
            raise RemoteError(f"Incomplete HTTP response for {path}: {exc}") from exc
        except urllib.error.URLError as exc:
            raise RemoteError(f"Could not reach {base_url}: {exc.reason}") from exc
    raise RemoteError(f"Request rate limit kept rejecting {path}.")


def request_json(base_url: str, api_key: str, path: str, payload: dict | None = None) -> object:
    try:
        return json.loads(request(base_url, api_key, path, payload))
    except (ValueError, UnicodeDecodeError) as exc:
        raise RemoteError(f"Server returned invalid JSON for {path}.") from exc


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: backup.py <base-url> <backup-directory>", file=sys.stderr)
        return 2

    try:
        base_url = normalize_base_url(sys.argv[1])
    except ValueError as exc:
        print(f"Invalid server URL: {exc}", file=sys.stderr)
        return 2
    backup_dir = Path(sys.argv[2]).expanduser()
    api_key = os.environ.get("NBASE_API_KEY", "")
    temp_path: Path | None = None
    manifest_temp_path: Path | None = None
    id_registry_path: Path | None = None
    manifest_published = False
    backup_published = False

    def fail(exc: Exception, exit_code: int) -> int:
        data_is_published = backup_published
        manifest_is_published = manifest_published
        if temp_path is not None:
            try:
                data_is_published = data_is_published or (destination.exists() and not temp_path.exists())
            except OSError:
                pass
        if data_is_published and not manifest_is_published:
            try:
                manifest_is_published = manifest_path(destination).is_file()
            except OSError:
                pass
        if temp_path is not None:
            try:
                temp_path.unlink(missing_ok=True)
            except OSError:
                pass
        if id_registry_path is not None:
            try:
                id_registry_path.unlink(missing_ok=True)
            except OSError:
                pass
        if manifest_temp_path is not None:
            try:
                manifest_temp_path.unlink(missing_ok=True)
            except OSError:
                pass
        print(f"Backup failed: {exc}", file=sys.stderr)
        if data_is_published:
            print(f"NDJSON backup data is present at {destination}.", file=sys.stderr)
            if manifest_is_published:
                print(f"Manifest is present at {manifest_path(destination)}.", file=sys.stderr)
            else:
                print("The data file can still be verified and restored as a legacy backup.", file=sys.stderr)
        return exit_code

    try:
        health = request_json(base_url, api_key, "/health")
        if not isinstance(health, dict) or health.get("status") != "ok":
            raise RemoteError("The nbase server did not report a healthy status.")
        stats = request_json(base_url, api_key, "/stats")
        total = active_vector_count(stats, "at backup start")
        dimension = stats.get("dim") if isinstance(stats, dict) else None
        if type(dimension) is not int or dimension < 1:
            raise RuntimeError("Server returned an invalid vector dimension at backup start.")
        metric = stats.get("metric")
        if not isinstance(metric, str) or not metric:
            raise RuntimeError("Server returned an invalid metric at backup start.")

        backup_dir.mkdir(parents=True, exist_ok=True)
        stamp = dt.datetime.now().astimezone().strftime("%Y%m%d-%H%M%S-%f") + f"-{uuid.uuid4().hex[:8]}"
        destination = backup_dir / f"nbase-{stamp}.ndjson"
        id_registry_path = backup_dir / f".{destination.name}.ids.sqlite3"
        with tempfile.NamedTemporaryFile(
            mode="wb", prefix=f".{destination.name}.", suffix=".tmp", dir=backup_dir, delete=False
        ) as output:
            temp_path = Path(output.name)
            exported = 0
            id_registry = sqlite3.connect(id_registry_path)
            try:
                id_registry.execute("CREATE TABLE ids (id TEXT PRIMARY KEY)")
                for offset in range(0, total, PAGE_SIZE):
                    query = urllib.parse.urlencode({"offset": offset, "limit": min(PAGE_SIZE, total - offset)})
                    page = request_json(base_url, api_key, f"/api/vectors?{query}")
                    if not isinstance(page, dict):
                        raise RuntimeError(f"Server returned invalid vector data at offset {offset}.")
                    ids = page.get("ids")
                    if not isinstance(ids, list) or not ids:
                        raise RuntimeError(f"Server returned no vector IDs at offset {offset} of {total}.")
                    if len(ids) > PAGE_SIZE:
                        raise RuntimeError("Server returned more IDs than requested.")
                    expected = min(PAGE_SIZE, total - offset)
                    if type(page.get("total")) is not int or page.get("total") != total or type(page.get("offset")) is not int or page.get("offset") != offset or len(ids) != expected:
                        raise RuntimeError("The vector count changed during backup; retry while writes are quiescent.")
                    normalized_ids = [normalize_id(vector_id, f"Vector list at offset {offset}") for vector_id in ids]
                    try:
                        id_registry.executemany("INSERT INTO ids (id) VALUES (?)", ((str(vector_id),) for vector_id in normalized_ids))
                    except sqlite3.IntegrityError as exc:
                        raise RuntimeError("The vector set changed during backup; retry while writes are quiescent.") from exc
                    id_registry.commit()
                    exported_page = export_ids(
                        base_url, api_key, normalized_ids, offset, dimension, output
                    )
                    exported += exported_page
                    print(f"Backed up {exported:,} / {total:,} vectors", file=sys.stderr)
                final_stats = request_json(base_url, api_key, "/stats")
                if active_vector_count(final_stats, "at backup end") != total:
                    raise RuntimeError("The vector count changed during backup; retry while writes are quiescent.")
                print("Rechecking vector ID set…", file=sys.stderr)
                id_registry.execute("CREATE TABLE verified_ids (id TEXT PRIMARY KEY)")
                for offset in range(0, total, PAGE_SIZE):
                    query = urllib.parse.urlencode({"offset": offset, "limit": min(PAGE_SIZE, total - offset)})
                    page = request_json(base_url, api_key, f"/api/vectors?{query}")
                    if not isinstance(page, dict) or type(page.get("total")) is not int or page.get("total") != total or type(page.get("offset")) is not int or page.get("offset") != offset or not isinstance(page.get("ids"), list):
                        raise RuntimeError("The vector set changed during backup; retry while writes are quiescent.")
                    ids = page["ids"]
                    if len(ids) != min(PAGE_SIZE, total - offset):
                        raise RuntimeError("The vector set changed during backup; retry while writes are quiescent.")
                    verified_ids = [normalize_id(vector_id, f"Final vector list at offset {offset}") for vector_id in ids]
                    try:
                        id_registry.executemany(
                            "INSERT INTO verified_ids (id) VALUES (?)",
                            ((str(vector_id),) for vector_id in verified_ids),
                        )
                    except sqlite3.IntegrityError as exc:
                        raise RuntimeError("The vector set changed during backup; retry while writes are quiescent.") from exc
                    print(f"Rechecked {min(offset + len(ids), total):,} / {total:,} vector IDs", file=sys.stderr)
                verified_count = id_registry.execute("SELECT COUNT(*) FROM verified_ids").fetchone()[0]
                if verified_count != total or id_registry.execute(
                    "SELECT 1 FROM ids LEFT JOIN verified_ids USING (id) WHERE verified_ids.id IS NULL LIMIT 1"
                ).fetchone():
                    raise RuntimeError("The vector set changed during backup; retry while writes are quiescent.")
            finally:
                id_registry.close()
                id_registry_path.unlink(missing_ok=True)
            output.flush()
            os.fsync(output.fileno())

        if exported != total:
            raise RuntimeError(f"Backup contains {exported} records, expected {total}.")
        sidecar = manifest_path(destination)
        manifest = {
            "format": FORMAT_NAME,
            "format_version": FORMAT_VERSION,
            "created_at": dt.datetime.now(dt.timezone.utc).isoformat(),
            "server_version": health.get("version") if isinstance(health.get("version"), str) else None,
            "dimension": dimension,
            "metric": metric,
            "vectors": exported,
            "sha256": sha256_file(temp_path),
        }
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", prefix=f".{sidecar.name}.", suffix=".tmp", dir=backup_dir, delete=False
        ) as manifest_file:
            manifest_temp_path = Path(manifest_file.name)
            json.dump(manifest, manifest_file, ensure_ascii=False, separators=(",", ":"))
            manifest_file.write("\n")
            manifest_file.flush()
            os.fsync(manifest_file.fileno())
        os.replace(temp_path, destination)
        temp_path = None
        backup_published = True
        os.replace(manifest_temp_path, sidecar)
        manifest_temp_path = None
        manifest_published = True
        directory_fd = os.open(backup_dir, os.O_RDONLY)
        try:
            os.fsync(directory_fd)
        finally:
            os.close(directory_fd)
        print(f"Backed up {exported:,} vectors to {destination}")
        print(f"Backup manifest: {sidecar}")
        return 0
    except KeyboardInterrupt:
        return fail(RuntimeError("Interrupted by user."), 130)
    except RemoteError as exc:
        return fail(exc, 4)
    except (OSError, sqlite3.Error) as exc:
        return fail(exc, 5)
    except (TypeError, ValueError, RuntimeError) as exc:
        return fail(exc, 3)


if __name__ == "__main__":
    raise SystemExit(main())
