import React, { useState } from "react";
import { Check, Edit3, FlaskConical, Plus, Trash2 } from "lucide-react";
import { EmbeddingModelConfig, fetchEmbedding } from "../lib/embeddings";

interface EmbeddingModelsCardProps {
  models: EmbeddingModelConfig[];
  activeId: string;
  onChangeModels: (next: EmbeddingModelConfig[]) => void;
  onSelectActive: (id: string) => void;
  onNotify: (msg: string, kind?: "ok" | "err") => void;
}

export function EmbeddingModelsCard({
  models,
  activeId,
  onChangeModels,
  onSelectActive,
  onNotify,
}: EmbeddingModelsCardProps) {
  const [editingId, setEditingId] = useState<string | null>(null);
  const [name, setName] = useState("");
  const [baseUrl, setBaseUrl] = useState("http://127.0.0.1:12434/engines/llama.cpp/v1");
  const [model, setModel] = useState("ai/qwen3-embedding");
  const [apiKey, setApiKey] = useState("");
  const [dimensions, setDimensions] = useState("");
  const [testingId, setTestingId] = useState<string | null>(null);

  const resetForm = () => {
    setEditingId(null);
    setName("");
    setBaseUrl("http://127.0.0.1:12434/engines/llama.cpp/v1");
    setModel("ai/qwen3-embedding");
    setApiKey("");
    setDimensions("");
  };

  const handleSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    const dimNum = dimensions.trim() ? Number(dimensions) : undefined;
    if (dimNum !== undefined && (!Number.isFinite(dimNum) || dimNum <= 0)) {
      onNotify("Dimensions must be a positive integer", "err");
      return;
    }
    const entry: EmbeddingModelConfig = {
      id: editingId || `emb-${Date.now()}`,
      name: name.trim() || model.trim(),
      baseUrl: baseUrl.trim(),
      model: model.trim(),
      apiKey: apiKey.trim() || undefined,
      dimensions: dimNum,
    };
    const next = editingId
      ? models.map((m) => (m.id === editingId ? entry : m))
      : [...models, entry];
    onChangeModels(next);
    if (!activeId) onSelectActive(entry.id);
    onNotify(editingId ? `Updated model "${entry.name}"` : `Added model "${entry.name}"`);
    resetForm();
  };

  const handleEdit = (m: EmbeddingModelConfig) => {
    setEditingId(m.id);
    setName(m.name);
    setBaseUrl(m.baseUrl);
    setModel(m.model);
    setApiKey(m.apiKey || "");
    setDimensions(m.dimensions ? String(m.dimensions) : "");
  };

  const handleDelete = (m: EmbeddingModelConfig) => {
    if (!window.confirm(`Remove embedding model "${m.name}"?`)) return;
    const next = models.filter((x) => x.id !== m.id);
    onChangeModels(next);
    if (activeId === m.id) onSelectActive(next[0]?.id || "");
    if (editingId === m.id) resetForm();
    onNotify(`Removed model "${m.name}"`);
  };

  const handleTest = async (m: EmbeddingModelConfig) => {
    setTestingId(m.id);
    try {
      const { vector, ms } = await fetchEmbedding(m, "hello nbase");
      onNotify(`"${m.name}" OK · ${vector.length}d · ${ms.toFixed(0)} ms`);
    } catch (err) {
      onNotify(err instanceof Error ? err.message : "Embedding test failed", "err");
    } finally {
      setTestingId(null);
    }
  };

  return (
    <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
      <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
        <div>
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            Embedding Models (OpenAI-Compatible `/embeddings`)
          </h3>
          <p className="text-[11px] text-slate-500">
            Save multiple local or remote servers (Docker Model Runner, Ollama, vLLM, OpenAI) and pick one in Search.
          </p>
        </div>
      </div>

      <div className="space-y-4 p-4">
        <form onSubmit={handleSubmit} className="grid grid-cols-1 gap-3 rounded border border-slate-200 bg-slate-50/70 p-3 md:grid-cols-6">
          <div className="md:col-span-2">
            <label className="mb-1 block text-[10px] font-bold uppercase text-slate-500">Display Name</label>
            <input
              value={name}
              onChange={(e) => setName(e.target.value)}
              placeholder="Qwen3 Local"
              className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 text-xs"
            />
          </div>
          <div className="md:col-span-2">
            <label className="mb-1 block text-[10px] font-bold uppercase text-slate-500">Model ID</label>
            <input
              value={model}
              onChange={(e) => setModel(e.target.value)}
              placeholder="ai/qwen3-embedding"
              className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
              required
            />
          </div>
          <div className="md:col-span-2">
            <label className="mb-1 block text-[10px] font-bold uppercase text-slate-500">Dimensions (optional)</label>
            <input
              type="number"
              min={1}
              value={dimensions}
              onChange={(e) => setDimensions(e.target.value)}
              placeholder="Auto"
              className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
            />
          </div>
          <div className="md:col-span-4">
            <label className="mb-1 block text-[10px] font-bold uppercase text-slate-500">Server Base URL</label>
            <input
              type="url"
              value={baseUrl}
              onChange={(e) => setBaseUrl(e.target.value)}
              placeholder="http://127.0.0.1:12434/engines/llama.cpp/v1"
              className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
              required
            />
          </div>
          <div className="md:col-span-2">
            <label className="mb-1 block text-[10px] font-bold uppercase text-slate-500">API Key (optional)</label>
            <input
              type="password"
              value={apiKey}
              onChange={(e) => setApiKey(e.target.value)}
              placeholder="Empty for local"
              className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
            />
          </div>
          <div className="flex flex-wrap items-center gap-2 md:col-span-6">
            <button
              type="submit"
              className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
            >
              {editingId ? <Check className="h-3.5 w-3.5" /> : <Plus className="h-3.5 w-3.5" />}
              {editingId ? "Update Model" : "Add Model"}
            </button>
            {editingId && (
              <button
                type="button"
                onClick={resetForm}
                className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
              >
                Cancel
              </button>
            )}
          </div>
        </form>

        <div className="overflow-x-auto rounded border border-slate-200">
          <table className="w-full text-left text-xs">
            <thead className="border-b border-slate-200 bg-slate-50 text-[11px] uppercase text-slate-500">
              <tr>
                <th className="px-3 py-2">Default</th>
                <th className="px-3 py-2">Name / Model</th>
                <th className="px-3 py-2">Server URL</th>
                <th className="px-3 py-2">Dim</th>
                <th className="px-3 py-2 text-right">Actions</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100">
              {models.length === 0 ? (
                <tr>
                  <td colSpan={5} className="px-4 py-5 text-center text-slate-400">
                    No embedding models configured yet. Add one above to embed search queries directly.
                  </td>
                </tr>
              ) : (
                models.map((m) => (
                  <tr key={m.id} className="hover:bg-slate-50">
                    <td className="px-3 py-2">
                      <input
                        type="radio"
                        name="default-emb"
                        checked={activeId === m.id}
                        onChange={() => onSelectActive(m.id)}
                      />
                    </td>
                    <td className="px-3 py-2">
                      <div className="font-semibold text-slate-800">{m.name}</div>
                      <div className="font-mono text-[11px] text-slate-500">{m.model}</div>
                    </td>
                    <td className="max-w-xs truncate px-3 py-2 font-mono text-[11px] text-slate-600" title={m.baseUrl}>
                      {m.baseUrl}
                    </td>
                    <td className="px-3 py-2 font-mono">{m.dimensions || "auto"}</td>
                    <td className="px-3 py-2 text-right whitespace-nowrap">
                      <button
                        type="button"
                        disabled={testingId === m.id}
                        onClick={() => handleTest(m)}
                        className="mr-1 inline-flex items-center gap-1 rounded border border-sky-200 bg-sky-50 px-2 py-1 text-[11px] font-semibold text-[#0b3c78] hover:bg-sky-100 disabled:opacity-50"
                        title="Send test embedding request"
                      >
                        <FlaskConical className="h-3 w-3" /> {testingId === m.id ? "Testing…" : "Test"}
                      </button>
                      <button
                        type="button"
                        onClick={() => handleEdit(m)}
                        className="mr-1 rounded border border-slate-300 bg-white p-1 text-slate-600 hover:bg-slate-100"
                        title="Edit"
                      >
                        <Edit3 className="h-3.5 w-3.5" />
                      </button>
                      <button
                        type="button"
                        onClick={() => handleDelete(m)}
                        className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50"
                        title="Delete"
                      >
                        <Trash2 className="h-3.5 w-3.5" />
                      </button>
                    </td>
                  </tr>
                ))
              )}
            </tbody>
          </table>
        </div>
      </div>
    </section>
  );
}
