import { useState } from "react";

type AgentId = "vscode" | "antigravity" | "claude" | "cursor" | "codex" | "opencode";

const AGENTS: Array<{ id: AgentId; label: string; fileHint: string }> = [
  { id: "vscode", label: "VS Code Copilot", fileHint: "~/.config/Code/User/mcp.json | %APPDATA%\\Code\\User\\mcp.json" },
  { id: "antigravity", label: "Antigravity", fileHint: "~/.gemini/antigravity/mcp_config.json" },
  { id: "claude", label: "Claude Code", fileHint: "~/.claude.json" },
  { id: "cursor", label: "Cursor", fileHint: "~/.cursor/mcp.json" },
  { id: "codex", label: "Codex", fileHint: "~/.codex/config.toml" },
  { id: "opencode", label: "OpenCode", fileHint: "~/.config/opencode/opencode.jsonc" },
];

export function AgentMemorySetupCard({
  baseUrl,
  apiKey,
  onNotify,
}: {
  baseUrl: string;
  apiKey?: string;
  onNotify: (msg: string, kind?: "ok" | "err") => void;
}) {
  const [agent, setAgent] = useState<AgentId>("vscode");
  const [winPath, setWinPath] = useState(false);
  const [busy, setBusy] = useState(false);
  const [status, setStatus] = useState<{ ok: boolean; text: string } | null>(null);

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
      onNotify("Could not access clipboard.", "err");
    }
  }

  async function applyInstall(target: AgentId | "all") {
    setBusy(true);
    setStatus(null);
    try {
      const headers: Record<string, string> = { "Content-Type": "application/json" };
      if (apiKey && apiKey.trim()) headers["Authorization"] = `Bearer ${apiKey.trim()}`;
      const res = await fetch(`${url}/api/admin/mcp/install`, {
        method: "POST",
        headers,
        body: JSON.stringify({ agent: target, url }),
      });
      const data = await res.json();
      if (target === "all" && Array.isArray(data.results)) {
        const okCount = data.results.filter((r: { ok?: boolean }) => r.ok).length;
        const msg = `Installed nbase MCP into ${okCount}/${data.results.length} coding agents (backup saved as .bak).`;
        setStatus({ ok: okCount > 0, text: msg });
        onNotify(msg, okCount > 0 ? "ok" : "err");
      } else if (res.ok && data.success) {
        const msg = `Installed: ${data.path}`;
        setStatus({ ok: true, text: msg });
        onNotify(data.message || msg, "ok");
      } else {
        const msg = data.message || data.error || `Install failed (HTTP ${res.status})`;
        setStatus({ ok: false, text: msg });
        onNotify(msg, "err");
      }
    } catch (e) {
      const msg = e instanceof Error ? e.message : "Network error";
      setStatus({ ok: false, text: msg });
      onNotify(msg, "err");
    } finally {
      setBusy(false);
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
            20 MCP tools: <code className="font-mono">nbase_remember</code>,{" "}
            <code className="font-mono">nbase_patch_memory</code>,{" "}
            <code className="font-mono">nbase_recall</code>,{" "}
            <code className="font-mono">nbase_list_memories</code>,{" "}
            <code className="font-mono">nbase_forget</code> &amp; Hybrid/BM25 search.
            Click <b>Apply &amp; Install</b> to write config automatically (with <code className="font-mono">.bak</code> backup).
          </p>
        </div>
        <div className="flex flex-wrap items-center gap-2">
          <button
            type="button"
            disabled={busy}
            onClick={() => void applyInstall(agent)}
            className="rounded bg-[#0b3c78] px-3 py-1 text-[11px] font-bold text-white hover:bg-[#092f5e] disabled:opacity-60"
          >
            {busy ? "Installing..." : "Apply & Install"}
          </button>
          <button
            type="button"
            disabled={busy}
            onClick={() => void applyInstall("all")}
            className="rounded border border-[#0b3c78] bg-white px-2.5 py-1 text-[11px] font-bold text-[#0b3c78] hover:bg-slate-50 disabled:opacity-60"
          >
            Install All
          </button>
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
            className="rounded border border-slate-300 bg-white px-2.5 py-1 text-[11px] font-semibold text-slate-700 hover:bg-slate-50"
          >
            Copy Config
          </button>
        </div>
      </div>

      {status && (
        <div
          className={`mb-2 rounded border px-3 py-1.5 font-mono text-[11px] ${
            status.ok
              ? "border-emerald-200 bg-emerald-50 text-emerald-800"
              : "border-rose-200 bg-rose-50 text-rose-800"
          }`}
        >
          {status.text}
        </div>
      )}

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

      <p className="mb-1.5 font-mono text-[11px] text-slate-500">Target: {activeHint}</p>
      <pre className="overflow-auto rounded border border-slate-200 bg-slate-50 p-3 font-mono text-xs text-slate-800">
        {snippet}
      </pre>
    </section>
  );
}
