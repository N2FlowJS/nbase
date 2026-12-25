#!/usr/bin/env python3
"""Automated documentation generator for nbase.

Parses source-of-truth files directly (zero external dependencies):
  - include/nbase.h      -> docs/generated-c-api.md
  - src/http_server.c    -> docs/generated-http-api.md
  - apps/nbased.c        -> docs/generated-cli.md
  - apps/nbase_cli.c     -> docs/generated-cli.md

Usage:
  python3 scripts/generate_docs.py          # write/update generated docs
  python3 scripts/generate_docs.py --check  # exit 1 if any file is out of date
"""

from __future__ import annotations

import pathlib
import re
import sys


REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent


def read_version() -> str:
    cmake = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(libnbase\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", cmake)
    return m.group(1) if m else "unknown"


def generate_c_api(version: str) -> str:
    text = (REPO_ROOT / "include" / "nbase.h").read_text(encoding="utf-8")
    lines = text.splitlines()

    funcs: list[str] = []
    cur: list[str] = []
    in_decl = False
    for raw in lines:
        s = raw.strip()
        if not in_decl:
            if (
                s.startswith(("nbase_status_t ", "uint", "int ", "size_t ", "bool ", "float ", "double ", "const char *", "void ", "nbase_"))
                and "(" in s
                and "typedef" not in s
                and not s.startswith("#")
                and not s.startswith("/*")
                and not s.startswith("*")
                and not s.startswith("//")
            ):
                cur = [s]
                if s.endswith(";"):
                    funcs.append(" ".join(cur))
                    cur = []
                else:
                    in_decl = True
        else:
            cur.append(s)
            if s.endswith(";"):
                funcs.append(" ".join(cur))
                cur = []
                in_decl = False

    grouped: dict[str, list[str]] = {}
    for sig in funcs:
        m = re.search(r"\b(nbase_[a-zA-Z0-9_]+)\s*\(", sig)
        if not m:
            continue
        name = m.group(1)
        parts = name.split("_")
        prefix = "_".join(parts[:2]) if len(parts) >= 2 else "nbase"
        grouped.setdefault(prefix, []).append(sig)

    out = [
        f"# C11 Public API Reference (`v{version}`)",
        "",
        "> **Auto-generated** from [`include/nbase.h`](../include/nbase.h) by `scripts/generate_docs.py`. Do not edit manually.",
        "",
        f"Total public C11 declarations: **{len(funcs)}**",
        "",
    ]
    for group in sorted(grouped):
        out.append(f"## `{group}_*`")
        out.append("")
        out.append("```c")
        for sig in grouped[group]:
            out.append(sig)
        out.append("```")
        out.append("")
    return "\n".join(out)


def generate_http_api(version: str) -> str:
    text = (REPO_ROOT / "src" / "http_server.c").read_text(encoding="utf-8")
    routes: set[tuple[str, str]] = set()

    # Exact strcmp(path, "...") matches inside dispatch_request
    start = text.find("static void dispatch_request(")
    end = text.find("static bool hdr_has_token_ci(", start)
    region = text[start:end] if start >= 0 and end > start else text

    # Collect literal paths referenced in dispatch_request
    for m in re.finditer(r'strcmp\(path,\s*"(/[^"]*)"\)', region):
        path = m.group(1)
        # Look nearby for method checks
        ctx = region[max(0, m.start() - 120) : min(len(region), m.end() + 450)]
        methods = sorted(set(re.findall(r'strcmp\(method,\s*"(GET|HEAD|POST|PUT|PATCH|DELETE|OPTIONS)"\)', ctx)))
        if not methods:
            methods = ["GET"]
        for meth in methods:
            routes.add((path, meth))

    # Prefix routes
    prefix_notes = [
        ("/api/collections/:name/*", "ANY", "Scoped multi-collection proxy (all `/api/*` and `/stats` routes apply to `:name`; supports LRU unload & lazy reload)"),
        ("/api/collections/:name", "GET, DELETE", "Get collection info (without waking unloaded collections) or delete a non-default collection"),
        ("/api/vectors/:id", "GET, HEAD, PUT, PATCH, DELETE", "Single vector record CRUD"),
        ("/api/vectors/:id/exists", "GET", "Check whether vector ID exists"),
        ("/api/vectors/:id/similar", "GET, POST", "Find vectors similar to `:id`"),
        ("/api/vectors/:id/metadata", "GET, HEAD, PUT, PATCH, DELETE", "Single vector metadata CRUD"),
        ("/api/vectors/:id/text", "GET, HEAD, PUT, DELETE", "Single vector searchable text CRUD"),
    ]

    by_path: dict[str, set[str]] = {}
    for path, meth in routes:
        by_path.setdefault(path, set()).add(meth)

    out = [
        f"# HTTP/1.1 REST API Reference (`v{version}`)",
        "",
        "> **Auto-generated** from [`src/http_server.c`](../src/http_server.c) by `scripts/generate_docs.py`. Do not edit manually.",
        "",
        "## Exact Routes",
        "",
        "| Path | Methods |",
        "|---|---|",
    ]
    for path in sorted(by_path):
        methods = ", ".join(sorted(by_path[path]))
        out.append(f"| `{path}` | `{methods}` |")

    out.extend([
        "",
        "## Parameterized & Collection Routes",
        "",
        "| Pattern | Methods | Description |",
        "|---|---|---|",
    ])
    for pat, meth, desc in prefix_notes:
        out.append(f"| `{pat}` | `{meth}` | {desc} |")

    out.extend([
        "",
        "## Authentication",
        "",
        "- Public routes (no Bearer token required): `/health`, `/metrics`, and Studio static assets when `--studio-dir` is enabled.",
        "- All other `/api/*` and `/stats` routes require `Authorization: Bearer <NBASE_API_KEY>` when `--api-key` is configured.",
        "",
    ])
    return "\n".join(out)


def extract_usage_block(path: pathlib.Path) -> str:
    text = path.read_text(encoding="utf-8")
    m = re.search(r"static void print_usage\(const char \*prog\)\s*\{(.*?)\n\}", text, re.S)
    if not m:
        return ""
    parts = re.findall(r'"((?:\\.|[^"\\])*)"', m.group(1))
    joined = "".join(parts)
    joined = joined.replace("\\n", "\n").replace('\\"', '"').replace("%%", "%")
    joined = joined.replace("%s", path.stem.replace("_", "-"))
    return joined.strip()


def generate_cli_docs(version: str) -> str:
    nbased_usage = extract_usage_block(REPO_ROOT / "apps" / "nbased.c")
    cli_usage = extract_usage_block(REPO_ROOT / "apps" / "nbase_cli.c")
    return "\n".join([
        f"# CLI & Daemon Reference (`v{version}`)",
        "",
        "> **Auto-generated** from [`apps/nbased.c`](../apps/nbased.c) and [`apps/nbase_cli.c`](../apps/nbase_cli.c) by `scripts/generate_docs.py`. Do not edit manually.",
        "",
        "## `nbased` (HTTP/WAL Daemon)",
        "",
        "```text",
        nbased_usage,
        "```",
        "",
        "## `nbase-cli` (Offline CLI & Updater)",
        "",
        "```text",
        cli_usage,
        "```",
        "",
    ])


def main() -> int:
    check_mode = "--check" in sys.argv[1:]
    version = read_version()
    targets = {
        REPO_ROOT / "docs" / "generated-c-api.md": generate_c_api(version),
        REPO_ROOT / "docs" / "generated-http-api.md": generate_http_api(version),
        REPO_ROOT / "docs" / "generated-cli.md": generate_cli_docs(version),
    }

    stale: list[str] = []
    for path, content in targets.items():
        current = path.read_text(encoding="utf-8") if path.exists() else None
        if current != content:
            if check_mode:
                stale.append(str(path.relative_to(REPO_ROOT)))
            else:
                path.write_text(content, encoding="utf-8")
                print(f"Generated {path.relative_to(REPO_ROOT)} ({len(content)} bytes)")
        elif not check_mode:
            print(f"Up to date: {path.relative_to(REPO_ROOT)}")

    if stale:
        print("Out-of-date generated docs:", file=sys.stderr)
        for s in stale:
            print(f"  - {s}", file=sys.stderr)
        print("Run: python3 scripts/generate_docs.py", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
