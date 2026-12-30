import React from "react";
import { Check, Copy, Search } from "lucide-react";
import { StatsInfo, VectorRecord } from "../lib/api";
import { BatchSearchMode } from "../lib/helpers";
import {
  SearchEngineMode,
  SearchMetric,
} from "./SearchPage";
import { Button, MetadataView } from "./ui";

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

const MODE_LABELS: Record<BatchSearchMode, string> = {
  vector: "Vector",
  radius: "Radius",
  text: "Text (BM25)",
  hybrid: "Hybrid (RRF)",
};

interface BatchSearchPageProps {
  stats: StatsInfo | null;
  mode: BatchSearchMode;
  queriesText: string;
  filterText: string;
  k: string;
  maxResults: string;
  maxDist: string;
  threads: string;
  alpha: string;
  rrfK: string;
  metric: SearchMetric;
  engineMode: SearchEngineMode;
  efSearch: string;
  skipCache: boolean;
  includeMetadata: boolean;
  includeText: boolean;
  includeVectors: boolean;
  results: VectorRecord[][];
  labels: string[];
  ms: number | null;
  copiedKey: string;
  onModeChange: (m: BatchSearchMode) => void;
  onQueriesChange: (v: string) => void;
  onFilterChange: (v: string) => void;
  onKChange: (v: string) => void;
  onMaxResultsChange: (v: string) => void;
  onMaxDistChange: (v: string) => void;
  onThreadsChange: (v: string) => void;
  onAlphaChange: (v: string) => void;
  onRrfKChange: (v: string) => void;
  onMetricChange: (m: SearchMetric) => void;
  onEngineModeChange: (m: SearchEngineMode) => void;
  onEfSearchChange: (v: string) => void;
  onSkipCacheChange: (v: boolean) => void;
  onIncludeMetadataChange: (v: boolean) => void;
  onIncludeTextChange: (v: boolean) => void;
  onIncludeVectorsChange: (v: boolean) => void;
  onSubmit: (e: React.FormEvent) => void;
  onCopy: (key: string, text: string) => void;
  onInspect: (v: VectorRecord) => void;
}

function queryPlaceholder(mode: BatchSearchMode): string {
  if (mode === "text") {
    return "solar battery\nvector database\nhybrid search";
  }
  if (mode === "hybrid") {
    return '[\n  {"query": [0.1, 0.2, 0.3], "text": "solar energy"},\n  {"text": "vector search"}\n]';
  }
  return "[\n  [0.1, 0.2, 0.3],\n  [0.9, 0.1, 0.2]\n]";
}

function queryFormatHint(mode: BatchSearchMode, dim?: number): string {
  const vectorShape = dim ? ` (${dim} dimensions each)` : "";
  if (mode === "text") {
    return "One query per line, or a JSON array of strings. Up to 1,000 queries.";
  }
  if (mode === "hybrid") {
    return `JSON array of {"query": [...], "text": "..."} objects; each item needs a vector query or non-empty text. Up to 1,000 queries.`;
  }
  if (mode === "radius") {
    return `JSON array of query vectors${vectorShape}. Up to 10,000 queries; maxDistance is required.`;
  }
  return `JSON array of query vectors${vectorShape}. Up to 10,000 queries.`;
}

export function BatchSearchPage(props: BatchSearchPageProps) {
  const {
    stats,
    mode,
    queriesText,
    filterText,
    k,
    maxResults,
    maxDist,
    threads,
    alpha,
    rrfK,
    metric,
    engineMode,
    efSearch,
    skipCache,
    includeMetadata,
    includeText,
    includeVectors,
    results,
    labels,
    ms,
    copiedKey,
    onModeChange,
    onQueriesChange,
    onFilterChange,
    onKChange,
    onMaxResultsChange,
    onMaxDistChange,
    onThreadsChange,
    onAlphaChange,
    onRrfKChange,
    onMetricChange,
    onEngineModeChange,
    onEfSearchChange,
    onSkipCacheChange,
    onIncludeMetadataChange,
    onIncludeTextChange,
    onIncludeVectorsChange,
    onSubmit,
    onCopy,
    onInspect,
  } = props;

  const isVectorMode = mode === "vector" || mode === "radius";
  const supportsEngineOptions = mode !== "text";
  const totalHits = results.reduce((sum, group) => sum + group.length, 0);
  const hasSubmitted = ms !== null;

  return (
    <div className="space-y-4">
      <form
        onSubmit={onSubmit}
        className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs"
      >
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          <div className="flex flex-wrap gap-1.5">
            {(["vector", "radius", "text", "hybrid"] as const).map((m) => (
              <button
                type="button"
                key={m}
                onClick={() => onModeChange(m)}
                className={`rounded border px-3 py-1 text-xs font-semibold ${
                  mode === m
                    ? "border-[#0b3c78] bg-[#0b3c78] text-white"
                    : "border-slate-300 bg-white text-slate-700 hover:bg-slate-50"
                }`}
              >
                {MODE_LABELS[m]}
              </button>
            ))}
          </div>
          <Button type="submit" variant="primary">
            <Search className="h-3.5 w-3.5" /> Run Batch Search
          </Button>
        </div>

        <div className="space-y-3 p-4">
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
              Queries ({MODE_LABELS[mode]})
            </label>
            <textarea
              rows={6}
              value={queriesText}
              onChange={(e) => onQueriesChange(e.target.value)}
              placeholder={queryPlaceholder(mode)}
              spellCheck={false}
              className="w-full rounded border border-slate-300 p-3 font-mono text-xs"
            />
            <p className="mt-1 text-[11px] text-slate-500">{queryFormatHint(mode, stats?.dim)}</p>
          </div>

          <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
            <input
              value={filterText}
              onChange={(e) => onFilterChange(e.target.value)}
              placeholder='filters JSON, e.g. {"tag":"docs"}'
              className="rounded border border-slate-300 px-3 py-1.5 font-mono text-xs md:col-span-2"
            />
            {mode === "radius" ? (
              <label className="block">
                <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                  maxResults
                </span>
                <input
                  type="number"
                  min={1}
                  max={10000}
                  step={1}
                  value={maxResults}
                  onChange={(e) => onMaxResultsChange(e.target.value)}
                  placeholder="1..10000 (default 100)"
                  className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                />
              </label>
            ) : (
              <label className="block">
                <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                  k
                </span>
                <input
                  type="number"
                  min={1}
                  max={mode === "vector" ? 1000 : 10000}
                  step={1}
                  value={k}
                  onChange={(e) => onKChange(e.target.value)}
                  placeholder={mode === "vector" ? "1..1000" : "1..10000"}
                  className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                />
              </label>
            )}
            <label className="block">
              <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                threads
              </span>
              <input
                type="number"
                min={0}
                max={64}
                step={1}
                value={threads}
                onChange={(e) => onThreadsChange(e.target.value)}
                placeholder="0 = auto"
                className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              />
            </label>
          </div>

          {isVectorMode && (
            <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
              <label className="block">
                <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                  maxDistance {mode === "radius" ? "(required)" : "(optional)"}
                </span>
                <input
                  type="number"
                  step="any"
                  value={maxDist}
                  onChange={(e) => onMaxDistChange(e.target.value)}
                  placeholder={mode === "radius" ? "e.g. 0.5" : "blank = top-k only"}
                  className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                />
              </label>
            </div>
          )}

          {mode === "hybrid" && (
            <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
              <label className="block">
                <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                  alpha (0..1)
                </span>
                <input
                  type="number"
                  min={0}
                  max={1}
                  step="0.05"
                  value={alpha}
                  onChange={(e) => onAlphaChange(e.target.value)}
                  placeholder="default 0.5"
                  className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                />
              </label>
              <label className="block">
                <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                  rrfK
                </span>
                <input
                  type="number"
                  min={0}
                  step="any"
                  value={rrfK}
                  onChange={(e) => onRrfKChange(e.target.value)}
                  placeholder="default 60"
                  className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                />
              </label>
            </div>
          )}

          {supportsEngineOptions && (
            <div className="rounded border border-slate-200 bg-slate-50/70 p-3">
              <div className="mb-2 text-[11px] font-bold uppercase tracking-wide text-slate-500">
                Advanced batch options
              </div>
              <div className="grid grid-cols-1 gap-3 sm:grid-cols-2 lg:grid-cols-4">
                <label className="block">
                  <span className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
                    Engine mode
                  </span>
                  <select
                    value={engineMode}
                    onChange={(e) => onEngineModeChange(e.target.value as SearchEngineMode)}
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
                    value={metric}
                    onChange={(e) => onMetricChange(e.target.value as SearchMetric)}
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
                    value={efSearch}
                    onChange={(e) => onEfSearchChange(e.target.value)}
                    placeholder="1–100000"
                    className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                </label>
                <label className="flex items-center gap-2 self-end rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700">
                  <input
                    type="checkbox"
                    checked={skipCache}
                    onChange={(e) => onSkipCacheChange(e.target.checked)}
                    className="h-3.5 w-3.5"
                  />
                  Skip cache
                </label>
              </div>
            </div>
          )}

          <div className="flex flex-wrap items-center gap-4 text-xs text-slate-600">
            <span className="text-[11px] font-bold uppercase text-slate-500">Include in results</span>
            <label className="inline-flex items-center gap-1.5">
              <input
                type="checkbox"
                checked={includeMetadata}
                onChange={(e) => onIncludeMetadataChange(e.target.checked)}
                className="h-3.5 w-3.5"
              />
              Metadata
            </label>
            <label className="inline-flex items-center gap-1.5">
              <input
                type="checkbox"
                checked={includeText}
                onChange={(e) => onIncludeTextChange(e.target.checked)}
                className="h-3.5 w-3.5"
              />
              Text
            </label>
            <label className="inline-flex items-center gap-1.5">
              <input
                type="checkbox"
                checked={includeVectors}
                onChange={(e) => onIncludeVectorsChange(e.target.checked)}
                className="h-3.5 w-3.5"
              />
              Vectors
            </label>
          </div>
        </div>
      </form>

      <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 text-xs text-slate-500">
          <span className="font-bold uppercase">
            {results.length} query group{results.length === 1 ? "" : "s"} · {totalHits} total hits
          </span>
          <div className="flex items-center gap-3">
            {ms !== null && <span className="font-mono">{ms.toFixed(1)} ms</span>}
            {results.length > 0 && (
              <button
                type="button"
                onClick={() => onCopy("batch-search-json", JSON.stringify(results, null, 2))}
                className="inline-flex items-center gap-1 font-semibold hover:text-slate-800"
              >
                {copiedKey === "batch-search-json" ? (
                  <Check className="h-3.5 w-3.5 text-emerald-600" />
                ) : (
                  <Copy className="h-3.5 w-3.5" />
                )}{" "}
                Copy JSON
              </button>
            )}
          </div>
        </div>

        {!hasSubmitted ? (
          <p className="rounded border border-dashed border-slate-200 bg-slate-50 p-4 text-center text-xs text-slate-500">
            Submit one or more queries to inspect grouped batch results.
          </p>
        ) : results.length === 0 ? (
          <p className="rounded border border-dashed border-slate-200 bg-slate-50 p-4 text-center text-xs text-slate-500">
            No batch results returned.
          </p>
        ) : (
          <div className="space-y-4">
            {results.map((group, groupIndex) => (
              <div
                key={`${groupIndex}-${labels[groupIndex] || ""}`}
                className="rounded border border-slate-200 bg-slate-50/60"
              >
                <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-200 px-3 py-2">
                  <div className="min-w-0">
                    <span className="mr-2 font-mono text-[11px] font-bold text-[#0b3c78]">
                      Query #{groupIndex + 1}
                    </span>
                    <span className="break-all font-mono text-[11px] text-slate-500">
                      {labels[groupIndex] || "(query)"}
                    </span>
                  </div>
                  <span className="rounded border border-sky-200 bg-sky-50 px-2 py-0.5 font-mono text-[11px] font-bold text-[#0b3c78]">
                    {group.length} hit{group.length === 1 ? "" : "s"}
                  </span>
                </div>
                {group.length === 0 ? (
                  <p className="p-3 text-xs text-slate-500">No matches for this query.</p>
                ) : (
                  <div className="space-y-2 p-3">
                    {group.map((r, i) => (
                      <div
                        key={`${r.id}-${i}`}
                        className="min-w-0 overflow-hidden rounded border border-slate-200 bg-white p-3 text-xs"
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
                          <p className="mt-2 min-w-0 break-words [overflow-wrap:anywhere] text-[12.5px] leading-relaxed text-slate-800">
                            {r.text}
                          </p>
                        )}
                        {r.metadata && (
                          <div className="mt-2">
                            <MetadataView metadata={r.metadata} />
                          </div>
                        )}
                      </div>
                    ))}
                  </div>
                )}
              </div>
            ))}
          </div>
        )}
      </section>
    </div>
  );
}
