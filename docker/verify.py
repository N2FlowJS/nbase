#!/usr/bin/env python3
"""Verify an nbase NDJSON backup without contacting a server."""

from __future__ import annotations

import argparse
import json
import sqlite3
import sys
import tempfile
from pathlib import Path

from backup_manifest import load_manifest, manifest_path, sha256_file
from restore import MAX_LINE_BYTES, reject_duplicate_keys, reject_non_finite, validate_line


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify an nbase NDJSON backup without restoring it.")
    parser.add_argument("backup_file", type=Path, help="NDJSON backup file")
    args = parser.parse_args()
    backup_file = args.backup_file.expanduser()

    try:
        if not backup_file.is_file():
            raise RuntimeError(f"Backup file does not exist: {backup_file}")
        initial_stat = backup_file.stat()
        total = 0
        dimension: int | None = None
        with tempfile.TemporaryDirectory(prefix="nbase-verify-") as temp_dir:
            registry = sqlite3.connect(Path(temp_dir) / "ids.sqlite3")
            try:
                registry.execute("CREATE TABLE ids (id TEXT PRIMARY KEY)")
                with backup_file.open("rb") as source:
                    for line_number, raw_line in enumerate(source, 1):
                        if len(raw_line) > MAX_LINE_BYTES + 2:
                            raise RuntimeError(f"Line {line_number} exceeds the 768 KB per-record limit.")
                        line = raw_line.strip(b" \t\r\n")
                        if not line:
                            continue
                        try:
                            record = json.loads(line, object_pairs_hook=reject_duplicate_keys, parse_constant=reject_non_finite)
                        except (ValueError, UnicodeDecodeError) as exc:
                            raise RuntimeError(f"Line {line_number} is not valid strict JSON: {exc}") from exc
                        if not isinstance(record, dict) or not isinstance(record.get("vector"), list) or not record["vector"]:
                            raise RuntimeError(f"Line {line_number} must contain a non-empty vector array.")
                        if dimension is None:
                            dimension = len(record["vector"])
                        validate_line(line, line_number, dimension, registry)
                        total += 1
            finally:
                registry.close()

        current_stat = backup_file.stat()
        initial = (initial_stat.st_dev, initial_stat.st_ino, initial_stat.st_size, initial_stat.st_mtime_ns)
        current = (current_stat.st_dev, current_stat.st_ino, current_stat.st_size, current_stat.st_mtime_ns)
        if initial != current:
            raise RuntimeError("Backup file changed while it was being verified; retry with a stable file.")

        digest = sha256_file(backup_file)
        final_stat = backup_file.stat()
        final = (final_stat.st_dev, final_stat.st_ino, final_stat.st_size, final_stat.st_mtime_ns)
        if current != final:
            raise RuntimeError("Backup file changed while its checksum was being calculated; retry with a stable file.")

        sidecar = manifest_path(backup_file)
        manifest = load_manifest(sidecar) if sidecar.exists() else None
        if manifest is not None:
            if manifest["sha256"] != digest:
                raise RuntimeError("Backup SHA-256 does not match its manifest.")
            if manifest["vectors"] != total:
                raise RuntimeError("Backup record count does not match its manifest.")
            if dimension is not None and manifest["dimension"] != dimension:
                raise RuntimeError("Backup vector dimension does not match its manifest.")
            print(f"Source server: nbase {manifest['server_version'] or 'version unknown'} · {manifest['metric']}")
        else:
            print("No manifest found; this is a legacy backup without source metadata.", file=sys.stderr)

        dimension_label = str(dimension) if dimension is not None else "unknown (empty backup)"
        print(f"Verified {total:,} records · {dimension_label} dimensions")
        print(f"SHA-256: {digest}")
        print(f"File: {backup_file}")
        return 0
    except KeyboardInterrupt:
        print("Verification interrupted by user.", file=sys.stderr)
        return 130
    except (OSError, sqlite3.Error) as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 5
    except (ValueError, RuntimeError) as exc:
        print(f"Verification failed: {exc}", file=sys.stderr)
        return 3


if __name__ == "__main__":
    raise SystemExit(main())
