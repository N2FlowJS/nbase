#!/usr/bin/env python3
"""Shared helpers for nbase backup sidecar manifests."""

from __future__ import annotations

import hashlib
import json
from datetime import datetime
from pathlib import Path
from urllib.parse import urlsplit


FORMAT_NAME = "nbase-ndjson-backup"
FORMAT_VERSION = 1
MAX_MANIFEST_BYTES = 64 * 1024


def normalize_base_url(value: str) -> str:
    if not isinstance(value, str) or not value or any(char.isspace() for char in value):
        raise ValueError("Server URL must be a valid HTTP or HTTPS URL without whitespace.")
    try:
        parsed = urlsplit(value)
        port = parsed.port
    except ValueError as exc:
        raise ValueError("Server URL has an invalid host or port.") from exc
    if parsed.scheme not in ("http", "https") or not parsed.hostname:
        raise ValueError("Server URL must include an HTTP or HTTPS scheme and host.")
    if parsed.username is not None or parsed.password is not None:
        raise ValueError("Put credentials in NBASE_API_KEY, not in the server URL.")
    if parsed.query or parsed.fragment:
        raise ValueError("Server URL must not include query parameters or a fragment.")
    if port is not None and not 1 <= port <= 65535:
        raise ValueError("Server URL port must be between 1 and 65535.")
    return value.rstrip("/")


def manifest_path(backup_file: Path) -> Path:
    return backup_file.with_name(f"{backup_file.name}.manifest.json")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def reject_duplicate_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result


def load_manifest(path: Path) -> dict:
    try:
        with path.open("rb") as source:
            raw = source.read(MAX_MANIFEST_BYTES + 1)
        if len(raw) > MAX_MANIFEST_BYTES:
            raise ValueError("manifest exceeds the 64 KB size limit")
        manifest = json.loads(raw.decode("utf-8"), object_pairs_hook=reject_duplicate_keys)
    except (OSError, UnicodeDecodeError, json.JSONDecodeError, ValueError) as exc:
        raise ValueError(f"Could not read backup manifest {path}: {exc}") from exc
    if not isinstance(manifest, dict):
        raise ValueError(f"Backup manifest {path} must be a JSON object.")
    if manifest.get("format") != FORMAT_NAME or type(manifest.get("format_version")) is not int or manifest["format_version"] != FORMAT_VERSION:
        raise ValueError(f"Backup manifest {path} has an unsupported format.")
    created_at = manifest.get("created_at")
    if not isinstance(created_at, str):
        raise ValueError(f"Backup manifest {path} has an invalid creation time.")
    try:
        datetime.fromisoformat(created_at)
    except ValueError as exc:
        raise ValueError(f"Backup manifest {path} has an invalid creation time.") from exc
    if type(manifest.get("dimension")) is not int or manifest["dimension"] < 1:
        raise ValueError(f"Backup manifest {path} has an invalid dimension.")
    if type(manifest.get("vectors")) is not int or manifest["vectors"] < 0:
        raise ValueError(f"Backup manifest {path} has an invalid vector count.")
    if not isinstance(manifest.get("metric"), str) or not manifest["metric"]:
        raise ValueError(f"Backup manifest {path} has an invalid metric.")
    digest = manifest.get("sha256")
    if not isinstance(digest, str) or len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest):
        raise ValueError(f"Backup manifest {path} has an invalid SHA-256 digest.")
    version = manifest.get("server_version")
    if version is not None and not isinstance(version, str):
        raise ValueError(f"Backup manifest {path} has an invalid server version.")
    return manifest
