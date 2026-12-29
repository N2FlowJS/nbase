import React from "react";
import { Check, Copy, Search, Shuffle, Sparkles } from "lucide-react";
import { StatsInfo, VectorRecord } from "../lib/api";
import { EmbeddingModelConfig } from "../lib/embeddings";
import { generateRandomVector } from "../lib/helpers";
import { Button, MetadataView } from "./ui";

export type SearchMode = "vector" | "text" | "hybrid" | "similar";
export type SearchEngineMode = "auto" | "exact" | "hnsw";
export type SearchRerankMethod = "off" | "standard" | "diversity" | "weighted";
export type SearchMetric =
  | ""
  | "euclidean"
  | "squared_euclidean"
  | "cosine"
  | "inner_product"
  | "manhattan"
  | "chebyshev"
  | "hamming";

const SEARCH_METRIC_OPTIONS: Array<{ value: SearchMetric; label: string }> = [
  { value: "", label: "Collection default" },
  { value: "euclidean", label: "euclidean" },
  { value: "squared_euclidean", label: "squared_euclidean" },
  { value: "cosine", label: "cosine" },
  { value: "inner_product", label: "inner_product" },
  { value: "manhattan", label: "manhattan" },
  { value: "chebyshev", label: "chebyshev" },
  { value: "hamming", label: "hamming" },
];

function escapeRegex(s: string): string {
  return s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
}

function highlightText(text: string, query: string): React.ReactNode {
  const q = query.trim();
  if (!q) return text;
  const terms = Array.from(
    new Set(
      q
        .split(/[\s,.;:!?()[\]{}"'`/\\-]+/)
        .map((t) => t.trim())
        .filter((t) => t.length >= 2)
    )
  ).sort((a, b) => b.length - a.length);
  if (terms.length === 0) return text;
  const re = new RegExp(`(${terms.map(escapeRegex).join("|")})`, "giu");
  const parts = text.split(re);
  return parts.map((part, idx) =>
    idx % 2 === 1 ? (
      <mark
        key={idx}
        className="rounded bg-amber-200/90 px-0.5 font-semibold text-slate-900 dark:bg-amber-400/30 dark:text-amber-100"
      >
        {part}
      </mark>
    ) : (
      part
    )
  );
}

interface SearchPageProps {
  stats: StatsInfo | null;
  searchMode: SearchMode;
  searchVec: string;
  searchText: string;
  searchSimilarId: string;
  searchFilter: string;
  searchMaxDist: string;
  searchK: number;
  searchAlpha: number;
  searchMetric: SearchMetric;
  searchEngineMode: SearchEngineMode;
  searchEfSearch: string;
  searchSkipCache: boolean;
  searchRrfK: string;
  searchRerankMethod: SearchRerankMethod;
  searchRerankLambda: string;
  searchRerankWeights: string;
  searchResults: VectorRecord[];
  searchMs: number | null;
  copiedKey: string;
  onModeChange: (m: SearchMode) => void;
  onVecChange: (v: string) => void;
  onTextChange: (v: string) => void;
  onSimilarIdChange: (v: string) => void;
  onFilterChange: (v: string) => void;
  onMaxDistChange: (v: string) => void;
  onKChange: (k: number) => void;
  onAlphaChange: (a: number) => void;
  onMetricChange: (m: SearchMetric) => void;
  onEngineModeChange: (m: SearchEngineMode) => void;
  onEfSearchChange: (v: string) => void;
  onSkipCacheChange: (v: boolean) => void;
  onRrfKChange: (v: string) => void;
  onRerankMethodChange: (m: SearchRerankMethod) => void;
  onRerankLambdaChange: (v: string) => void;
  onRerankWeightsChange: (v: string) => void;
  onSubmit: (e: React.FormEvent) => void;
  onCopy: (key: string, text: string) => void;
  onInspect: (v: VectorRecord) => void;
  embeddingModels: EmbeddingModelConfig[];
  activeEmbeddingId: string;
  onSelectActiveEmbedding: (id: string) => void;
  embedInput: string;
  onEmbedInputChange: (v: string) => void;
  embeddingLoading: boolean;
  onEmbedQuery: () => void;
  onOpenEmbeddingConfig: () => void;
}

export function SearchPage(props: SearchPageProps) {
  const {
    stats,
    searchMode,
    searchVec,
    searchText,
    searchSimilarId,
    searchFilter,
    searchMaxDist,
    searchK,
    searchAlpha,
    searchMetric,
    searchEngineMode,
    searchEfSearch,
    searchSkipCache,
    searchRrfK,
    searchRerankMethod,
    searchRerankLambda,
    searchRerankWeights,
    searchResults,
    searchMs,
    copiedKey,
    onModeChange,
    onVecChange,
    onTextChange,
    onSimilarIdChange,
    onFilterChange,
    onMaxDistChange,
    onKChange,
    onAlphaChange,
    onMetricChange,
    onEngineModeChange,
    onEfSearchChange,
    onSkipCacheChange,
    onRrfKChange,
    onRerankMethodChange,
    onRerankLambdaChange,
    onRerankWeightsChange,
    onSubmit,
    onCopy,
    onInspect,
    embeddingModels,
    activeEmbeddingId,
    onSelectActiveEmbedding,
    embedInput,
    onEmbedInputChange,
    embeddingLoading,
    onEmbedQuery,
    onOpenEmbeddingConfig,
  } = props;

  return (
    <div className="space-y-4">
      <form
        onSubmit={onSubmit}
        className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs"
      >
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          <div className="flex flex-wrap gap-1.5">
            {(["vector", "text", "hybrid", "similar"] as const).map((m) => (
              <button
                type="button"
                key={m}
                onClick={() => onModeChange(m)}
                className={`rounded border px-3 py-1 text-xs font-semibold capitalize ${
                  searchMode === m
                    ? "border-[#0b3c78] bg-[#0b3c78] text-white"
                    : "border-slate-300 bg-white text-slate-700 hover:bg-slate-50"
                }`}
              >
                {m === "similar" ? "Similar by ID" : m}
              </button>
            ))}
          </div>
          <button
            type="submit"
            className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3.5 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
          >
            <Search className="h-3.5 w-3.5" /> Run Search
          </button>
        </div>
        <div className="space-y-3 p-4">
          {(searchMode === "vector" || searchMode === "hybrid") && (
            <div className="space-y-2">
              <div className="flex flex-wrap items-center gap-2">
                <select
                  value={activeEmbeddingId}
                  onChange={(e) => onSelectActiveEmbedding(e.target.value)}
                  className="rounded border border-slate-300 bg-white px-2.5 py-1.5 text-xs font-semibold text-slate-700"
                  title="Choose embedding model to convert text into query vector"
                >
                  <option value="">Manual vector JSON</option>
                  {embeddingModels.map((m) => (
                    <option key={m.id} value={m.id}>
                      {m.name} ({m.model})
                    </option>
                  ))}
                </select>
                {activeEmbeddingId ? (
                  <>
                    <input
                      value={embedInput}
                      onChange={(e) => onEmbedInputChange(e.target.value)}
                      placeholder="Type text to embed into query vector…"
                      className="min-w-[200px] flex-1 rounded border border-slate-300 px-3 py-1.5 text-xs"
                    />
                    <button
                      type="button"
                      disabled={embeddingLoading || !embedInput.trim()}
                      onClick={onEmbedQuery}
                      className="inline-flex items-center gap-1 rounded border border-sky-200 bg-sky-50 px-3 py-1.5 text-xs font-semibold text-[#0b3c78] hover:bg-sky-100 disabled:opacity-50"
                    >
                      <Sparkles className="h-3.5 w-3.5" /> {embeddingLoading ? "Embedding…" : "Embed"}
                    </button>
                  </>
                ) : (
                  <button
                    type="button"
                    onClick={onOpenEmbeddingConfig}
                    className="text-[11px] font-semibold text-[#0b3c78] hover:underline"
                  >
                    + Configure embedding models
                  </button>
                )}
              </div>
              <div className="flex gap-2">
                <input value={searchVec} onChange={(e) => onVecChange(e.target.value)} placeholder={`Query vector (${stats?.dim ?? "?"}d JSON)`} className="flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" required={!activeEmbeddingId || !embedInput.trim()} />
                <button
                  type="button"
                  onClick={() => onVecChange(generateRandomVector(stats?.dim || 3))}
                  className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                >
                  <Shuffle className="h-3.5 w-3.5" /> Random
                </button>
              </div>
            </div>
          )}
          {(searchMode === "text" || searchMode === "hybrid") && (
            <input
              value={searchText}
              onChange={(e) => onTextChange(e.target.value)}
              placeholder="BM25 text query…"
              className="w-full rounded border border-slate-300 px-3 py-1.5 text-xs"
              required
            />
          )}
          {searchMode === "similar" && (
            <input
              value={searchSimilarId}
              onChange={(e) => onSimilarIdChange(e.target.value)}
              placeholder="Reference vector ID (uint64)"
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              required
            />
          )}
          <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
            <input
              value={searchFilter}
              onChange={(e) => onFilterChange(e.target.value)}
              placeholder='filters JSON, e.g. {"tag":"docs"}'
              className={`${
                searchMode === "vector" || searchMode === "similar" ? "md:col-span-2" : "md:col-span-3"
              } rounded border border-slate-300 px-3 py-1.5 font-mono text-xs`}
            />
            {(searchMode === "vector" || searchMode === "similar") && (
              <input
                type="number"
                step="any"
                value={searchMaxDist}
                onChange={(e) => onMaxDistChange(e.target.value)}
                placeholder="maxDistance"
                className="rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              />
            )}
            <div className="flex gap-2">
              <input
                type="number"
                min={1}
                max={10000}
                step={1}
                required
                value={searchK}
                onChange={(e) => onKChange(Number(e.target.value))}
                title="Top K (1–10000)"
                aria-label="Top K"
                className="w-full rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs"
              />
              {searchMode === "hybrid" && (
                <input
                  type="number"
                  step="0.1"
                  min={0}
                  max={1}
                  value={searchAlpha}
                  onChange={(e) => onAlphaChange(Number(e.target.value))}
                  title="Alpha"
                  className="w-full rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs"
                />
              )}
            </div>
          </div>
          {searchMode !== "text" && (
            <div className="rounded border border-slate-200 bg-slate-50/70 p-3">
              <div className="mb-2 text-[11px] font-bold uppercase tracking-wide text-slate-500">
                Advanced search options
              </div>
              <div
                className={`grid grid-cols-1 gap-3 sm:grid-cols-2 ${
                  searchMode === "hybrid" ? "lg:grid-cols-5" : "lg:grid-cols-4"
                }`}
              >
                <label className="block">
                  <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                    Engine mode
                  </span>
                  <select
                    value={searchEngineMode}
                    onChange={(e) => onEngineModeChange(e.target.value as SearchEngineMode)}
                    title="Search engine mode"
                    className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
                  >
                    <option value="auto">auto</option>
                    <option value="exact">exact</option>
                    <option value="hnsw">hnsw</option>
                  </select>
                </label>
                <label className="block">
                  <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                    Metric override
                  </span>
                  <select
                    value={searchMetric}
                    onChange={(e) => onMetricChange(e.target.value as SearchMetric)}
                    title="Distance metric override (collection default omits the field)"
                    className="w-full rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
                  >
                    {SEARCH_METRIC_OPTIONS.map((m) => (
                      <option key={m.value || "default"} value={m.value}>
                        {m.label}
                      </option>
                    ))}
                  </select>
                </label>
                <label className="block">
                  <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                    efSearch
                  </span>
                  <input
                    type="number"
                    min={1}
                    max={100000}
                    step={1}
                    value={searchEfSearch}
                    onChange={(e) => onEfSearchChange(e.target.value)}
                    placeholder="1–100000"
                    title="efSearch (1–100000)"
                    className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                </label>
                {searchMode === "hybrid" && (
                  <label className="block">
                    <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                      RRF K
                    </span>
                    <input
                      type="number"
                      min={0}
                      step="any"
                      value={searchRrfK}
                      onChange={(e) => onRrfKChange(e.target.value)}
                      placeholder="default 60"
                      title="RRF K (> 0)"
                      className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                    />
                  </label>
                )}
                <label className="flex items-center gap-2 self-end rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700">
                  <input
                    type="checkbox"
                    checked={searchSkipCache}
                    onChange={(e) => onSkipCacheChange(e.target.checked)}
                    className="h-3.5 w-3.5"
                  />
                  Skip cache
                </label>
              </div>
              {searchMode === "vector" && (
                <div className="mt-3 border-t border-slate-200 pt-3">
                  <div className="mb-2 text-[11px] font-bold uppercase tracking-wide text-slate-500">
                    Reranking (vector search only)
                  </div>
                  <div className="grid min-w-0 grid-cols-1 gap-3 sm:grid-cols-2 lg:grid-cols-3">
                    <label className="block min-w-0">
                      <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                        Method
                      </span>
                      <select
                        value={searchRerankMethod}
                        onChange={(e) => onRerankMethodChange(e.target.value as SearchRerankMethod)}
                        title="Reranking method"
                        className="w-full min-w-0 rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
                      >
                        <option value="off">Off</option>
                        <option value="standard">Standard</option>
                        <option value="diversity">Diversity (MMR)</option>
                        <option value="weighted">Weighted</option>
                      </select>
                    </label>
                    {searchRerankMethod === "diversity" && (
                      <label className="block min-w-0">
                        <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                          Diversity balance
                        </span>
                        <input
                          type="number"
                          min={0}
                          max={1}
                          step="0.05"
                          value={searchRerankLambda}
                          onChange={(e) => onRerankLambdaChange(e.target.value)}
                          placeholder="0..1 (default 0.5)"
                          title="Rerank lambda (0-1)"
                          className="w-full min-w-0 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                        />
                      </label>
                    )}
                    {searchRerankMethod === "weighted" && (
                      <label className="block min-w-0 sm:col-span-2">
                        <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                          Rerank weights JSON
                        </span>
                        <input
                          value={searchRerankWeights}
                          onChange={(e) => onRerankWeightsChange(e.target.value)}
                          placeholder='{"priority": 0.5}'
                          title="Rerank weights JSON"
                          className="w-full min-w-0 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                        />
                      </label>
                    )}
                  </div>
                </div>
              )}
            </div>
          )}
        </div>
      </form>

      <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
        <div className="mb-3 flex items-center justify-between text-xs text-slate-500">
          <span className="font-bold uppercase">{searchResults.length} results</span>
          <div className="flex items-center gap-3">
            {searchMs !== null && <span className="font-mono">{searchMs.toFixed(1)} ms</span>}
            {searchResults.length > 0 && (
              <button
                onClick={() => onCopy("search-json", JSON.stringify(searchResults, null, 2))}
                className="inline-flex items-center gap-1 font-semibold hover:text-slate-800"
              >
                {copiedKey === "search-json" ? (
                  <Check className="h-3.5 w-3.5 text-emerald-600" />
                ) : (
                  <Copy className="h-3.5 w-3.5" />
                )}{" "}
                Copy JSON
              </button>
            )}
          </div>
        </div>
        <div className="space-y-3">
          {searchResults.map((r, i) => (
            <div
              key={`${r.id}-${i}`}
              className="min-w-0 overflow-hidden rounded border border-slate-200 bg-slate-50/80 p-3.5 text-xs space-y-2"
            >
              <div className="flex flex-wrap items-center justify-between gap-2">
                <button
                  type="button"
                  onClick={() => onInspect(r)}
                  className="font-mono text-sm font-bold text-[#0b3c78] hover:underline"
                  title="Inspect full record JSON"
                >
                  #{String(r.id)}
                </button>
                <div className="flex items-center gap-2">
                  <span className="rounded border border-sky-200 bg-sky-50 px-2 py-0.5 font-mono text-[11px] font-bold text-[#0b3c78]">
                    {r.distance !== undefined
                      ? `dist: ${r.distance.toFixed(5)}`
                      : r.score !== undefined
                      ? `score: ${r.score.toFixed(5)}`
                      : ""}
                  </span>
                  <Button size="xs" onClick={() => onInspect(r)}>
                    Inspect
                  </Button>
                </div>
              </div>
              {r.text && (
                <p className="min-w-0 break-words [overflow-wrap:anywhere] text-[12.5px] leading-relaxed text-slate-800">
                  {highlightText(r.text, searchText)}
                </p>
              )}
              {r.metadata && <MetadataView metadata={r.metadata} />}
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
