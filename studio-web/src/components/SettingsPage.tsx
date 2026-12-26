import React from "react";
import { Check, Eye, EyeOff, KeyRound } from "lucide-react";
import { CollectionInfo, HealthInfo } from "../lib/api";
import { EmbeddingModelConfig } from "../lib/embeddings";
import { generateToken } from "../lib/helpers";
import { AgentMemoryBrowserCard } from "./AgentMemoryBrowserCard";
import { AgentMemorySetupCard } from "./AgentMemorySetupCard";
import { EmbeddingModelsCard } from "./EmbeddingModelsCard";

interface SettingsPageProps {
  apiKey: string;
  showKey: boolean;
  baseUrl: string;
  refreshSec: number;
  copiedKey: string;
  health: HealthInfo | null;
  collections: CollectionInfo[];
  onApiKeyChange: (k: string) => void;
  onToggleShowKey: () => void;
  onBaseUrlChange: (url: string) => void;
  onRefreshSecChange: (sec: number) => void;
  onCopy: (key: string, text: string) => void;
  onSave: (e: React.FormEvent) => void;
  embeddingModels: EmbeddingModelConfig[];
  activeEmbeddingId: string;
  onChangeEmbeddingModels: (next: EmbeddingModelConfig[]) => void;
  onSelectActiveEmbedding: (id: string) => void;
  onNotify: (msg: string, kind?: "ok" | "err") => void;
}

export function SettingsPage(props: SettingsPageProps) {
  const {
    apiKey,
    showKey,
    baseUrl,
    refreshSec,
    copiedKey,
    health,
    collections,
    onApiKeyChange,
    onToggleShowKey,
    onBaseUrlChange,
    onRefreshSecChange,
    onCopy,
    onSave,
    embeddingModels,
    activeEmbeddingId,
    onChangeEmbeddingModels,
    onSelectActiveEmbedding,
    onNotify,
  } = props;

  return (
    <div className="space-y-4">
      <form
        onSubmit={onSave}
        className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs"
      >
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            <KeyRound className="mr-1.5 inline h-3.5 w-3.5 text-[#0b3c78]" />
            Token & Connection
          </h3>
          <button
            type="submit"
            className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
          >
            <Check className="h-3.5 w-3.5" /> Save & Reconnect
          </button>
        </div>
        <div className="space-y-4 p-4">
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
              NBASE_API_KEY (Bearer Token, session only)
            </label>
            <div className="flex flex-wrap gap-1.5">
              <input
                type={showKey ? "text" : "password"}
                value={apiKey}
                onChange={(e) => onApiKeyChange(e.target.value)}
                placeholder="Leave empty if server authentication is disabled"
                className="min-w-[220px] flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              />
              <button
                type="button"
                onClick={onToggleShowKey}
                className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
              >
                {showKey ? <EyeOff className="h-3.5 w-3.5" /> : <Eye className="h-3.5 w-3.5" />}
                {showKey ? "Hide" : "Show"}
              </button>
              <button
                type="button"
                onClick={() => onApiKeyChange(generateToken())}
                className="rounded border border-sky-200 bg-sky-50 px-3 py-1.5 text-xs font-semibold text-[#0b3c78] hover:bg-sky-100"
              >
                Generate
              </button>
              <button
                type="button"
                onClick={() => onCopy("api-key", apiKey)}
                disabled={!apiKey}
                className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50 disabled:opacity-40"
              >
                {copiedKey === "api-key" ? "Copied" : "Copy"}
              </button>
            </div>
          </div>

          <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
            <div className="md:col-span-2">
              <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                NBASE_SERVER_URL
              </label>
              <input
                type="url"
                value={baseUrl}
                onChange={(e) => onBaseUrlChange(e.target.value)}
                className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                required
              />
            </div>
            <div>
              <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                Polling (ms / sec)
              </label>
              <select
                value={refreshSec}
                onChange={(e) => onRefreshSecChange(Number(e.target.value))}
                className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              >
                <option value={0}>Manual only (Off)</option>
                <option value={5}>5000 ms (5s)</option>
                <option value={15}>15000 ms (15s)</option>
                <option value={30}>30000 ms (30s)</option>
                <option value={60}>60000 ms (60s)</option>
              </select>
            </div>
          </div>
        </div>
      </form>

      <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
        <h3 className="mb-3 text-xs font-bold uppercase tracking-wide text-slate-800">
          Connected Instance Summary
        </h3>
        <dl className="grid grid-cols-2 gap-y-2 text-xs sm:grid-cols-3">
          <div>
            <dt className="text-[11px] uppercase text-slate-400">Engine Version</dt>
            <dd className="font-mono font-bold">{health?.version ? `v${health.version}` : "—"}</dd>
          </div>
          <div>
            <dt className="text-[11px] uppercase text-slate-400">SIMD Backend</dt>
            <dd className="font-mono font-bold">{health?.simd || "—"}</dd>
          </div>
          <div>
            <dt className="text-[11px] uppercase text-slate-400">Collections</dt>
            <dd className="font-mono font-bold">{collections.length}</dd>
          </div>
        </dl>
      </section>

      <EmbeddingModelsCard
        models={embeddingModels}
        activeId={activeEmbeddingId}
        onChangeModels={onChangeEmbeddingModels}
        onSelectActive={onSelectActiveEmbedding}
        onNotify={onNotify}
      />

      <AgentMemorySetupCard baseUrl={baseUrl} apiKey={apiKey} onNotify={onNotify} />

      <AgentMemoryBrowserCard baseUrl={baseUrl} apiKey={apiKey} onNotify={onNotify} />
    </div>
  );
}
