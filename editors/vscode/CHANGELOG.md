# Changelog — `nbase-copilot`

## 1.35.14
- Added `Hybrid (RRF)` search mode across native Win32 & Linux GTK3 `nbase Studio`.

## 1.35.13
- Separated `studio/` assets from `nbased` (`373 KB`) and `nbase-studio` (`518 KB`) binaries to reduce AV heuristic false positives.

## 1.35.12
- Windows NSIS installer now terminates `nbase-mcp.exe` and `nbase-cli.exe` before upgrade/uninstall.

## 1.35.11
- Added JSONL Export/Import in Agent Memory Browser and `find_duplicate_memories()` C++17 helper.

## 1.35.10
- Added `remember()`, `patch_memory()`, and `forget()` C++17 helpers in `include/nbase.hpp`.

## 1.35.8
- Agent Memory v2: 20 MCP tools (`nbase_patch_memory`, `importance`, `ttl_sec`, `rrf_k`) and Agent Memory Browser UI.

## 1.35.7
- 1-click **Apply & Auto-Install** Agent Memory MCP config for VS Code, Antigravity, Claude Code, Cursor, Codex, and OpenCode.

## 1.35.5
- Added brand icons (`icon.png`, `icon.svg`) and Activity Bar sidebar webview panel (`nbase.panel`).

## 1.35.4
- Added SHA-256 verified GitHub Release self-updater (`nbase.checkUpdate`).
