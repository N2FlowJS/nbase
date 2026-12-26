import { useState } from "react";

type AgentId = "vscode" | "antigravity" | "claude" | "codex" | "opencode";

const AGENTS: Array<{ id: AgentId; label: string; fileHint: string }> = [
  { id: "vscode", label: "VS Code Copilot", fileHint: ".mcp.json" },
  { id: "antigravity", label: "Antigravity", fileHint: "~/.gemini/antigravity/mcp_config.json" },
  { id: "claude", label: "Claude / Cursor", fileHint: "~/.claude.json | .cursor/mcp.json" },
  { id: "codex", label: "Codex", fileHint: "~/.codex/config.toml" },
  { id: "opencode", label: "OpenCode", fileHint: "~/.config/opencode/opencode.jsonc" },
];

export function AgentMemorySetupCard({
  baseUrl,
  onNotify,
}: {
  baseUrl: string;
  onNotify: (msg: string) => void;
}) {
  const [agent, setAgent] = useState<AgentId>("vscode");
  const [winPath, setWinPath] = useState(false);

  const url = (baseUrl || "http://127.0.0.1:1307").replace(/\/+$/, "");
  const cmd = winPath ? "C:\\Users\\<user>\\AppData\\Local\\nbase\\bin\\nbase-mcp.exe" : "nbase-mcp";
  const escapedCmd = cmd.replace(/\\/g, "\\\\");

  const snippet = (() => {
    if (agent === "vscode") {
      return `{\n  "servers": {\n    "nbase": {\n      "type": "stdio",\n      "command": "${escapedCmd}",\n      "args": ["--url", "${url}"],\n      "env": {}\n    }\n  }\n}`;
    }
    if (agent === "codex") {
      return `[mcp_servers.nbase]\ncommand = "${escapedCmd}"\nargs = ["--url", "${url}"]`;
    }
    if (agent === "opencode") {
      return `{\n  "mcp": {\n    "nbase": {\n      "type": "local",\n      "command": ["${escapedCmd}", "--url", "${url}"]\n    }\n  }\n}`;
    }
    return `{\n  "mcpServers": {\n    "nbase": {\n      "command": "${escapedCmd}",\n      "args": ["--url", "${url}"]\n    }\n  }\n}`;
  })();

  const activeHint = AGENTS.find((a) => a.id === agent)?.fileHint || "";

  async function copy() {
    try {
      await navigator.clipboard.writeText(snippet);
      onNotify(`Copied ${agent} Agent Memory config!`);
    } catch {
      onNotify("Could not access clipboard.");
    }
  }

  return (
    <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
      <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
        <div>
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            Agent Memory & MCP Setup (Coding Agents)
          </h3>
          <p className="text-[11px] text-slate-500">
            19 MCP tools: <code className="font-mono">nbase_remember</code>,{" "}
            <code className="font-mono">nbase_recall</code>,{" "}
            <code className="font-mono">nbase_list_memories</code>,{" "}
            <code className="font-mono">nbase_forget</code> &amp; Hybrid/BM25 search.
          </p>
        </div>
        <div className="flex items-center gap-2">
          <button
            type="button"
            onClick={() => setWinPath((v) => !v)}
            className="rounded border border-slate-300 bg-white px-2.5 py-1 text-[11px] font-semibold text-slate-700 hover:bg-slate-50"
          >
            {winPath ? "Windows Path" : "Linux / PATH"}
          </button>
          <button
            type="button"
            onClick={() => void copy()}
            className="rounded bg-[#0b3c78] px-3 py-1 text-[11px] font-bold text-white hover:bg-[#092f5e]"
          >
            Copy Config
          </button>
        </div>
      </div>

      <div className="mb-2 flex flex-wrap gap-1.5">
        {AGENTS.map((a) => (
          <button
            key={a.id}
            type="button"
            onClick={() => setAgent(a.id)}
            className={`rounded border px-2.5 py-1 text-[11px] font-semibold ${
              agent === a.id
                ? "border-[#0b3c78] bg-[#0b3c78] text-white"
                : "border-slate-200 bg-white text-slate-700 hover:bg-slate-50"
            }`}
          >
            {a.label}
          </button>
        ))}
      </div>

      <p className="mb-1.5 font-mono text-[11px] text-slate-500">File: {activeHint}</p>
      <pre className="overflow-auto rounded border border-slate-200 bg-slate-50 p-3 font-mono text-xs text-slate-800">
        {snippet}
      </pre>
    </section>
  );
}
