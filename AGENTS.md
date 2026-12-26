# Repository Rules — `nbase`

## Language & Architecture
- Core engine, tools, tests, MCP server (`nbase-mcp`), and native desktop Studios (`win-studio`, `linux-studio`) are pure **C11 / C++17** with zero runtime dependencies.
- Web Studio (`studio-web/`) uses Vite + React + TypeScript + Tailwind CSS and compiles into `studio/` (served from disk by `nbased`).
- Never commit `dataset/` to Git.

## Windows AV / Heuristic Safety Rules (Permanent)
To prevent false-positive heuristic detections (e.g. Symantec `Heur.AdvML.B`) on unsigned open-source Windows binaries:
1. **Never embed large static asset blobs** (JS/CSS/TTF/PNG arrays or `RCDATA` fonts) into `.exe` binaries. Always install them under `share/nbase/studio/` and load from disk.
2. **Never combine `WinHttp*` + writing an `.exe` to `%TEMP%` + `ShellExecuteA(..., "/S", ...)`** inside `nbased.exe`, `nbase-studio.exe`, or any daemon/GUI binary. Download & verify SHA-256 only, then let the user launch the installer manually.
3. **Always keep `VERSIONINFO` (`packaging/windows/nbase.rc.in`)** attached to every Windows `.exe` / `.dll` target.
4. **Always `taskkill` all shipped binaries** (`nbase-studio.exe`, `nbase-mcp.exe`, `nbase-cli.exe`, `nbased.exe`) in `packaging/windows/nbase.nsi` before overwriting or uninstalling.
