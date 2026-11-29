#!/usr/bin/env python3
"""Validate and restore an nbase NDJSON export in bounded API batches."""

from __future__ import annotations

import argparse
import http.client
import json
import math
import os
import sqlite3
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

from backup_manifest import load_manifest, manifest_path, normalize_base_url, sha256_file


MAX_LINE_BYTES = 768 * 1024
MAX_BATCH_BYTES = 768 * 1024
MAX_BATCH_LINES = 10_000
EXISTENCE_CHECK_SIZE = 5_000
MAX_ID = (1 << 64) - 1
MIN_INT64 = -(1 << 63)
MAX_INT64 = (1 << 63) - 1
MAX_FLOAT32 = 3.4028234663852886e38


class NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


HTTP_OPENER = urllib.request.build_opener(NoRedirectHandler)


class RemoteError(RuntimeError):
    """The server rejected a request or could not be reached."""


class ConflictError(RuntimeError):
    """At least one restore ID already exists in the target."""


def request(
    base_url: str,
    api_key: str,
    path: str,
    body: bytes | None = None,
    content_type: str = "application/x-ndjson",
) -> bytes:
    headers = {"Accept": "application/json"}
    if api_key:
        headers["Authorization"] = f"Bearer {api_key}"
    if body is not None:
        headers["Content-Type"] = content_type
    for attempt in range(5):
        req = urllib.request.Request(base_url + path, data=body, headers=headers)
        try:
            with HTTP_OPENER.open(req, timeout=60) as response:
                return response.read()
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


def request_json(
    base_url: str,
    api_key: str,
    path: str,
    body: bytes | None = None,
    content_type: str = "application/x-ndjson",
) -> object:
    try:
        return json.loads(request(base_url, api_key, path, body, content_type))
    except (ValueError, UnicodeDecodeError) as exc:
        raise RemoteError(f"Server returned invalid JSON for {path}.") from exc


def iter_lines(path: Path):
    with path.open("rb") as source:
        for line_number, raw in enumerate(source, 1):
            if len(raw) > MAX_LINE_BYTES + 2:
                raise RuntimeError(f"Line {line_number} exceeds the 768 KB per-record limit.")
            line = raw.strip(b" \t\r\n")
            if line:
                yield line_number, line


def reject_duplicate_keys(pairs):
    value = {}
    for key, item in pairs:
        if key in value:
            raise ValueError(f"duplicate JSON key {key!r}")
        value[key] = item
    return value


def reject_non_finite(token: str):
    raise ValueError(f"non-finite JSON value {token} is not allowed")


def validate_line(line: bytes, line_number: int, dimension: int, id_registry: sqlite3.Connection | None = None) -> bytes:
    if len(line) > MAX_LINE_BYTES:
        raise RuntimeError(f"Line {line_number} exceeds the 768 KB per-record limit.")
    try:
        record = json.loads(line, object_pairs_hook=reject_duplicate_keys, parse_constant=reject_non_finite)
    except (ValueError, UnicodeDecodeError) as exc:
        raise RuntimeError(f"Line {line_number} is not valid strict JSON: {exc}") from exc
    if not isinstance(record, dict):
        raise RuntimeError(f"Line {line_number} must be a JSON object.")

    vector_id = record.get("id")
    if isinstance(vector_id, str) and vector_id.isascii() and vector_id.isdigit():
        vector_id = int(vector_id)
    if type(vector_id) is not int or vector_id < 0 or vector_id > MAX_ID:
        raise RuntimeError(f"Line {line_number} needs an unsigned 64-bit integer id.")
    if id_registry is not None:
        try:
            id_registry.execute("INSERT INTO ids (id) VALUES (?)", (str(vector_id),))
        except sqlite3.IntegrityError as exc:
            raise RuntimeError(f"Line {line_number} repeats vector ID {vector_id}.") from exc

    vector = record.get("vector")
    if not isinstance(vector, list) or len(vector) != dimension:
        raise RuntimeError(f"Line {line_number} must contain a {dimension}-dimension vector.")
    if any(
        type(value) not in (int, float)
        or (type(value) is int and abs(value) > MAX_FLOAT32)
        or (type(value) is float and (not math.isfinite(value) or abs(value) > MAX_FLOAT32))
        for value in vector
    ):
        raise RuntimeError(f"Line {line_number} vector entries must be finite numbers.")

    metadata = record.get("metadata", {})
    if not isinstance(metadata, dict):
        raise RuntimeError(f"Line {line_number} metadata must be an object.")
    for key, value in metadata.items():
        if not isinstance(key, str) or not key or key in {"__proto__", "constructor", "prototype"}:
            raise RuntimeError(f"Line {line_number} metadata key {key!r} is not supported.")
        if type(value) not in (str, int, float, bool):
            raise RuntimeError(f"Line {line_number} metadata fields must be scalar values.")
        if type(value) is int and not MIN_INT64 <= value <= MAX_INT64:
            raise RuntimeError(f"Line {line_number} metadata integers must fit signed 64-bit values.")
        if type(value) is float and not math.isfinite(value):
            raise RuntimeError(f"Line {line_number} metadata numbers must be finite.")
    text = record.get("text")
    if text is not None and not isinstance(text, str):
        raise RuntimeError(f"Line {line_number} text must be a string.")
    record["id"] = str(vector_id)
    try:
        normalized = json.dumps(record, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    except (TypeError, ValueError, UnicodeEncodeError) as exc:
        raise RuntimeError(f"Line {line_number} cannot be represented as valid NDJSON.") from exc
    if len(normalized) > MAX_LINE_BYTES:
        raise RuntimeError(f"Line {line_number} exceeds the 768 KB per-record limit after ID normalization.")
    return normalized


def check_target_conflicts(base_url: str, api_key: str, staged_file: Path, total: int) -> None:
    checked = 0
    conflict_count = 0
    conflict_ids: list[str] = []
    ids: list[int] = []

    def check_batch() -> None:
        nonlocal checked, conflict_count, ids
        if not ids:
            return
        payload = json.dumps({"ids": ids}, separators=(",", ":")).encode()
        response = request_json(base_url, api_key, "/api/vectors/exists", payload, "application/json")
        if not isinstance(response, dict):
            raise RemoteError("Server returned an invalid ID existence check during restore preflight.")
        results = response.get("results") if isinstance(response, dict) else None
        if (
            response.get("success") is not True
            or not isinstance(results, list)
            or len(results) != len(ids)
            or type(response.get("existingCount")) is not int
            or response.get("existingCount") != sum(item.get("exists") is True for item in results if isinstance(item, dict))
        ):
            raise RemoteError("Server returned an invalid ID existence check during restore preflight.")
        for expected_id, item in zip(ids, results):
            if not isinstance(item, dict) or type(item.get("id")) is not int or item["id"] != expected_id or type(item.get("exists")) is not bool:
                raise RemoteError("Server returned an invalid ID existence result during restore preflight.")
            if item["exists"]:
                conflict_count += 1
                if len(conflict_ids) < 10:
                    conflict_ids.append(str(item.get("id", "?")))
        checked += len(ids)
        print(f"Checked target IDs: {checked:,} / {total:,}", file=sys.stderr)
        ids = []

    for _, line in iter_lines(staged_file):
        record = json.loads(line)
        ids.append(int(record["id"]))
        if len(ids) >= EXISTENCE_CHECK_SIZE:
            check_batch()
    check_batch()
    if conflict_count:
        sample = ", ".join(conflict_ids)
        raise ConflictError(
            f"{conflict_count:,} backup IDs already exist in the target (examples: {sample}). "
            "No records were imported; use --upsert to replace matching IDs."
        )
    print(f"Preflight found no ID conflicts across {checked:,} target records.", file=sys.stderr)


def main() -> int:
    parser = argparse.ArgumentParser(description="Restore vectors, metadata, and text from an NDJSON export.")
    parser.add_argument("base_url", help="nbase server URL, for example http://127.0.0.1:1307")
    parser.add_argument("backup_file", type=Path, help="NDJSON backup file")
    parser.add_argument("--upsert", action="store_true", help="replace existing records with matching IDs")
    args = parser.parse_args()
    try:
        base_url = normalize_base_url(args.base_url)
    except ValueError as exc:
        print(f"Invalid server URL: {exc}", file=sys.stderr)
        return 2
    backup_file = args.backup_file.expanduser()
    api_key = os.environ.get("NBASE_API_KEY", "")
    restore_started = False
    imported = 0

    def fail(exc: Exception, exit_code: int, partial: bool = False) -> int:
        print(f"Restore failed: {exc}", file=sys.stderr)
        if partial:
            print("Some restore requests were sent. Inspect the target before retrying with --upsert, which replaces matching IDs.", file=sys.stderr)
        return exit_code

    try:
        if not backup_file.is_file():
            raise RuntimeError(f"Backup file does not exist: {backup_file}")
        file_stat = backup_file.stat()
        sidecar = manifest_path(backup_file)
        manifest = load_manifest(sidecar) if sidecar.exists() else None
        if manifest is None:
            print("Warning: no backup manifest found; source version and checksum cannot be confirmed.", file=sys.stderr)
        if manifest is not None and sha256_file(backup_file) != manifest["sha256"]:
            raise RuntimeError("Backup SHA-256 does not match its manifest.")
        server_health = request_json(base_url, api_key, "/health")
        if not isinstance(server_health, dict) or server_health.get("status") != "ok":
            raise RemoteError("The nbase server did not report a healthy status.")
        stats = request_json(base_url, api_key, "/stats")
        if not isinstance(stats, dict) or type(stats.get("dim")) is not int or stats["dim"] < 1:
            raise RuntimeError("The nbase server returned invalid database dimensions.")
        dimension = stats["dim"]
        if manifest is not None:
            if manifest["dimension"] != dimension:
                raise RuntimeError(
                    f"Backup uses {manifest['dimension']} dimensions; target database uses {dimension}."
                )
            source_version = manifest["server_version"]
            target_version = server_health.get("version")
            if source_version and target_version and source_version != target_version:
                print(
                    f"Warning: backup came from nbase {source_version}; target is nbase {target_version}.",
                    file=sys.stderr,
                )
            if manifest["metric"] != stats.get("metric"):
                print(
                    f"Warning: backup metric is {manifest['metric']}; target metric is {stats.get('metric')}.",
                    file=sys.stderr,
                )

        total = 0
        with tempfile.TemporaryDirectory(prefix="nbase-restore-") as staging_dir:
            staged_file = Path(staging_dir) / "validated.ndjson"
            id_registry = sqlite3.connect(Path(staging_dir) / "ids.sqlite3")
            try:
                id_registry.execute("CREATE TABLE ids (id TEXT PRIMARY KEY)")
                with staged_file.open("wb") as output:
                    for line_number, line in iter_lines(backup_file):
                        normalized = validate_line(line, line_number, dimension, id_registry)
                        output.write(normalized + b"\n")
                        total += 1
                    output.flush()
                    os.fsync(output.fileno())
            finally:
                id_registry.close()

            validated_stat = backup_file.stat()
            before = (file_stat.st_dev, file_stat.st_ino, file_stat.st_size, file_stat.st_mtime_ns)
            after = (validated_stat.st_dev, validated_stat.st_ino, validated_stat.st_size, validated_stat.st_mtime_ns)
            if before != after:
                raise RuntimeError("Backup file changed while it was being validated; retry with a stable file.")
            if manifest is not None and sha256_file(backup_file) != manifest["sha256"]:
                raise RuntimeError("Backup file changed while it was being validated; its SHA-256 no longer matches the manifest.")
            final_stat = backup_file.stat()
            final = (final_stat.st_dev, final_stat.st_ino, final_stat.st_size, final_stat.st_mtime_ns)
            if after != final:
                raise RuntimeError("Backup file changed while its checksum was being calculated; retry with a stable file.")
            if manifest is not None and manifest["vectors"] != total:
                raise RuntimeError("Backup record count does not match its manifest.")
            if total == 0:
                print("Backup contains no records; nothing to restore.")
                return 0

            mode = "upsert" if args.upsert else "add"
            if not args.upsert:
                check_target_conflicts(base_url, api_key, staged_file, total)
            print(f"Validated {total:,} unique records at {dimension} dimensions; restoring in {mode} mode.")
            batch: list[bytes] = []
            batch_bytes = 0

            def send_batch() -> None:
                nonlocal imported, batch, batch_bytes, restore_started
                if not batch:
                    return
                suffix = "?upsert=true" if args.upsert else ""
                restore_started = True
                response = request_json(base_url, api_key, f"/api/vectors/import{suffix}", b"\n".join(batch) + b"\n")
                expected = len(batch)
                if not isinstance(response, dict) or response.get("success") is not True or response.get("imported") != expected:
                    raise RuntimeError("Server did not confirm every record in the last import batch.")
                imported += expected
                batch = []
                batch_bytes = 0
                print(f"Restored {imported:,} / {total:,} records", file=sys.stderr)

            for _, line in iter_lines(staged_file):
                if batch and (batch_bytes + len(line) + 1 > MAX_BATCH_BYTES or len(batch) >= MAX_BATCH_LINES):
                    send_batch()
                batch.append(line)
                batch_bytes += len(line) + 1
            send_batch()
            print(f"Restored {imported:,} vectors from {backup_file}")
            return 0
    except KeyboardInterrupt:
        return fail(RuntimeError("Interrupted by user."), 7 if restore_started else 130, restore_started)
    except ConflictError as exc:
        return fail(exc, 6)
    except RemoteError as exc:
        return fail(exc, 7 if restore_started else 4, restore_started)
    except (OSError, sqlite3.Error) as exc:
        return fail(exc, 7 if restore_started else 5, restore_started)
    except (ValueError, RuntimeError) as exc:
        return fail(exc, 7 if restore_started else 3, restore_started)


if __name__ == "__main__":
    raise SystemExit(main())
