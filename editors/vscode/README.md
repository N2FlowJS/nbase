# nbase for GitHub Copilot (VS Code Extension)

Zero-dependency VS Code extension that integrates **`nbase`** directly into **GitHub Copilot**:

- **Copilot Agent Mode (MCP)**: Auto-registers the pure C11 `nbase-mcp` stdio server (18 tools including `nbase_remember`, `nbase_recall`, `nbase_list_memories`, `nbase_list_collections`, BM25/Vector/Hybrid search).
- **Copilot Chat (`@nbase`)**: Query directly with:
  - `@nbase /health`
  - `@nbase /stats`
  - `@nbase /search <query>`
  - `@nbase /recall <query>`
- **Commands**: `nbase: Open Studio in Browser`, `nbase: Check Server Health`, `nbase: Copy mcp.json Snippet`.

## Settings

| Setting | Default | Description |
| --- | --- | --- |
| `nbase.url` | `http://127.0.0.1:1307` | Base URL of your running `nbased` server |
| `nbase.apiKey` | `""` | Optional Bearer API key |
| `nbase.mcpCommand` | `nbase-mcp` | Path/command name of `nbase-mcp` |

## Package & Install

```bash
cd editors/vscode
npx @vscode/vsce package
code --install-extension nbase-copilot-1.35.0.vsix
```
