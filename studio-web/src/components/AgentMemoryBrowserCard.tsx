import { useCallback, useEffect, useRef, useState } from "react";
import { CopyCheck, Download, RefreshCw, Trash2, Upload } from "lucide-react";

interface MemoryItem {
  id: number;
  text?: string;
  metadata?: Record<string, unknown>;
}

export function AgentMemoryBrowserCard({
  baseUrl,
  apiKey,
  onNotify,
}: {
  baseUrl: string;
  apiKey?: string;
  onNotify: (msg: string, kind?: "ok" | "err") => void;
}) {
  const [items, setItems] = useState<MemoryItem[]>([]);
  const [category, setCategory] = useState("");
  const [agentId, setAgentId] = useState("");
  const [loading, setLoading] = useState(false);
  const [dupIds, setDupIds] = useState<Set<number>>(new Set());
  const [showDupesOnly, setShowDupesOnly] = useState(false);
  const fileRef = useRef<HTMLInputElement | null>(null);

  const url = (baseUrl || "http://127.0.0.1:1307").replace(/\/+$/, "");

  const load = useCallback(async () => {
    setLoading(true);
    try {
      const headers: Record<string, string> = { "Content-Type": "application/json" };
      if (apiKey && apiKey.trim()) headers["Authorization"] = `Bearer ${apiKey.trim()}`;
      const filters: Record<string, string> = { kind: "agent_memory" };
      if (category.trim()) filters["category"] = category.trim();
      if (agentId.trim()) filters["agent_id"] = agentId.trim();
      const res = await fetch(`${url}/api/search/metadata`, {
        method: "POST",
        headers,
        body: JSON.stringify({ filters, limit: 50, offset: 0, include_meta: true, include_text: true }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data = await res.json();
      setItems(Array.isArray(data.results) ? data.results : []);
      setDupIds(new Set());
      setShowDupesOnly(false);
    } catch (e) {
      onNotify(e instanceof Error ? e.message : "Failed to load memories", "err");
    } finally {
      setLoading(false);
    }
  }, [url, apiKey, category, agentId, onNotify]);

  useEffect(() => {
    void load();
  }, [load]);

  function exportJsonl() {
    const lines = items.map((m) => JSON.stringify({ id: m.id, text: m.text || "", metadata: m.metadata || {} }));
    const blob = new Blob([lines.join("\n") + (lines.length ? "\n" : "")], { type: "application/x-ndjson" });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(blob);
    a.download = "nbase-agent-memories.jsonl";
    a.click();
    URL.revokeObjectURL(a.href);
    onNotify(`Exported ${items.length} memories to nbase-agent-memories.jsonl`);
  }

  async function importJsonl(file: File) {
    try {
      const text = await file.text();
      const lines = text.split(/\r?\n/).map((l) => l.trim()).filter(Boolean);
      const headers: Record<string, string> = { "Content-Type": "application/json" };
      if (apiKey && apiKey.trim()) headers["Authorization"] = `Bearer ${apiKey.trim()}`;
      let ok = 0;
      for (const line of lines) {
        const rec = JSON.parse(line) as { id?: number; text?: string };
        if (typeof rec.id !== "number" || typeof rec.text !== "string") continue;
        const r = await fetch(`${url}/api/vectors/text`, {
          method: "POST",
          headers,
          body: JSON.stringify({ items: [{ id: rec.id, text: rec.text }] }),
        });
        if (r.ok) ok++;
      }
      onNotify(`Imported ${ok}/${lines.length} memory text records.`);
      await load();
    } catch (e) {
      onNotify(e instanceof Error ? e.message : "Import failed", "err");
    }
  }

  function findDuplicates() {
    const groups = new Map<string, number[]>();
    for (const m of items) {
      const norm = (m.text || "").trim().toLowerCase().replace(/\s+/g, " ");
      if (!norm) continue;
      const arr = groups.get(norm) ?? [];
      arr.push(m.id);
      groups.set(norm, arr);
    }
    const ids = new Set<number>();
    let groupCount = 0;
    for (const arr of groups.values()) {
      if (arr.length > 1) {
        groupCount++;
        for (const id of arr) ids.add(id);
      }
    }
    setDupIds(ids);
    if (ids.size === 0) {
      setShowDupesOnly(false);
      onNotify("No duplicate memories found in current view.");
    } else {
      setShowDupesOnly((prev) => !prev);
      onNotify(`Found ${ids.size} memories across ${groupCount} duplicate group(s).`);
    }
  }

  async function forget(id: number) {
    try {
      const headers: Record<string, string> = { "Content-Type": "application/json" };
      if (apiKey && apiKey.trim()) headers["Authorization"] = `Bearer ${apiKey.trim()}`;
      const res = await fetch(`${url}/api/vectors/${id}`, { method: "DELETE", headers });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setItems((prev) => prev.filter((x) => x.id !== id));
      setDupIds((prev) => {
        if (!prev.has(id)) return prev;
        const next = new Set(prev);
        next.delete(id);
        return next;
      });
      onNotify(`Forgot memory #${id}`);
    } catch (e) {
      onNotify(e instanceof Error ? e.message : "Delete failed", "err");
    }
  }

  return (
    <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
      <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
        <div>
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            Agent Memory Browser ({items.length})
          </h3>
          <p className="text-[11px] text-slate-500">
            Inspect stored <code className="font-mono">kind=agent_memory</code> records, filter by category/agent_id, or forget entries.
          </p>
        </div>
        <div className="flex flex-wrap items-center gap-1.5">
          <input
            value={category}
            onChange={(e) => setCategory(e.target.value)}
            placeholder="category..."
            className="w-28 rounded border border-slate-300 px-2 py-1 font-mono text-[11px]"
          />
          <input
            value={agentId}
            onChange={(e) => setAgentId(e.target.value)}
            placeholder="agent_id..."
            className="w-28 rounded border border-slate-300 px-2 py-1 font-mono text-[11px]"
          />
          <button
            type="button"
            onClick={findDuplicates}
            disabled={items.length < 2}
            className={`inline-flex items-center gap-1 rounded border px-2 py-1 text-[11px] font-semibold disabled:opacity-50 ${
              showDupesOnly
                ? "border-amber-400 bg-amber-50 text-amber-800"
                : "border-slate-300 bg-white text-slate-700 hover:bg-slate-50"
            }`}
          >
            <CopyCheck className="h-3 w-3" />
            {showDupesOnly ? `Dupes (${dupIds.size})` : "Dupes"}
          </button>
          <button
            type="button"
            onClick={exportJsonl}
            disabled={items.length === 0}
            className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-2 py-1 text-[11px] font-semibold text-slate-700 hover:bg-slate-50 disabled:opacity-50"
          >
            <Download className="h-3 w-3" />
            Export
          </button>
          <button
            type="button"
            onClick={() => fileRef.current?.click()}
            className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-2 py-1 text-[11px] font-semibold text-slate-700 hover:bg-slate-50"
          >
            <Upload className="h-3 w-3" />
            Import
          </button>
          <input
            ref={fileRef}
            type="file"
            accept=".jsonl,.ndjson,.txt"
            className="hidden"
            onChange={(e) => {
              const f = e.target.files?.[0];
              if (f) void importJsonl(f);
              e.target.value = "";
            }}
          />
          <button
            type="button"
            disabled={loading}
            onClick={() => void load()}
            className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-2.5 py-1 text-[11px] font-semibold text-slate-700 hover:bg-slate-50"
          >
            <RefreshCw className={`h-3 w-3 ${loading ? "animate-spin" : ""}`} />
            Refresh
          </button>
        </div>
      </div>

      {items.length === 0 ? (
        <p className="rounded border border-dashed border-slate-200 bg-slate-50 p-3 text-center text-[11px] text-slate-500">
          No agent memories matched. Use MCP <code className="font-mono">nbase_remember</code> or SDK <code className="font-mono">remember()</code> to store memories.
        </p>
      ) : (
        <div className="space-y-2">
          {(showDupesOnly ? items.filter((m) => dupIds.has(m.id)) : items).map((m) => (
            <div
              key={m.id}
              className={`flex items-start justify-between gap-2 rounded border p-2.5 ${
                dupIds.has(m.id) ? "border-amber-300 bg-amber-50/70" : "border-slate-200 bg-slate-50"
              }`}
            >
              <div className="min-w-0 flex-1">
                <div className="mb-1 flex flex-wrap items-center gap-1.5 font-mono text-[10px]">
                  <span className="rounded bg-[#0b3c78] px-1.5 py-0.5 font-bold text-white">#{m.id}</span>
                  {m.metadata?.category ? (
                    <span className="rounded border border-slate-300 bg-white px-1.5 py-0.5 text-slate-700">
                      cat: {String(m.metadata.category)}
                    </span>
                  ) : null}
                  {m.metadata?.agent_id ? (
                    <span className="rounded border border-slate-300 bg-white px-1.5 py-0.5 text-slate-700">
                      agent: {String(m.metadata.agent_id)}
                    </span>
                  ) : null}
                  {m.metadata?.importance ? (
                    <span className="rounded border border-amber-200 bg-amber-50 px-1.5 py-0.5 text-amber-800">
                      imp: {String(m.metadata.importance)}
                    </span>
                  ) : null}
                </div>
                <p className="break-words text-xs text-slate-800">{m.text || "(no text)"}</p>
              </div>
              <button
                type="button"
                onClick={() => void forget(m.id)}
                className="rounded border border-rose-200 bg-white p-1.5 text-rose-600 hover:bg-rose-50"
                title="Forget memory"
              >
                <Trash2 className="h-3.5 w-3.5" />
              </button>
            </div>
          ))}
        </div>
      )}
    </section>
  );
}
