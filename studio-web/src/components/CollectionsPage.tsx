import React from "react";
import { Check, Copy, Plus, Trash2 } from "lucide-react";
import { CollectionInfo, formatBytes } from "../lib/api";
import { Button, StatusBadge } from "./ui";

const METRICS = [
  "cosine",
  "euclidean",
  "inner_product",
  "squared_euclidean",
  "manhattan",
  "chebyshev",
  "hamming",
];

export function CollectionsPage({
  collections,
  baseUrl,
  colFilter,
  onColFilterChange,
  newColName,
  onNewColNameChange,
  newColDim,
  onNewColDimChange,
  newColMetric,
  onNewColMetricChange,
  onCreate,
  onOpen,
  onDelete,
  copiedKey,
  onCopy,
}: {
  collections: CollectionInfo[];
  baseUrl: string;
  colFilter: string;
  onColFilterChange: (v: string) => void;
  newColName: string;
  onNewColNameChange: (v: string) => void;
  newColDim: number;
  onNewColDimChange: (v: number) => void;
  newColMetric: string;
  onNewColMetricChange: (v: string) => void;
  onCreate: (e: React.FormEvent) => void;
  onOpen: (name: string) => void;
  onDelete: (name: string) => void;
  copiedKey: string;
  onCopy: (key: string, text: string) => void;
}) {
  const filtered = collections.filter(
    (c) => !colFilter.trim() || c.name.toLowerCase().includes(colFilter.trim().toLowerCase())
  );

  return (
    <div className="space-y-4">
      <form
        onSubmit={onCreate}
        className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs"
      >
        <div className="flex items-center justify-between border-b border-slate-100 px-4 py-3">
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            Create New Collection
          </h3>
          <Button type="submit" variant="primary">
            <Plus className="h-3.5 w-3.5" /> Create Collection
          </Button>
        </div>
        <div className="grid grid-cols-1 gap-3 p-4 sm:grid-cols-3">
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Name</label>
            <input
              required
              pattern="[A-Za-z0-9_-]{1,64}"
              value={newColName}
              onChange={(e) => onNewColNameChange(e.target.value)}
              placeholder="e.g. qwen3"
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
            />
          </div>
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Dimension</label>
            <input
              required
              type="number"
              min={1}
              max={65536}
              value={newColDim}
              onChange={(e) => onNewColDimChange(Number(e.target.value))}
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
            />
          </div>
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Metric</label>
            <select
              value={newColMetric}
              onChange={(e) => onNewColMetricChange(e.target.value)}
              className="w-full rounded border border-slate-300 px-3 py-1.5 text-xs"
            >
              {METRICS.map((m) => (
                <option key={m} value={m}>
                  {m}
                </option>
              ))}
            </select>
          </div>
        </div>
      </form>

      <div className="overflow-x-auto rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-2.5">
          <span className="text-[11px] font-bold uppercase text-slate-500">
            {collections.length} Collection(s)
          </span>
          <input
            value={colFilter}
            onChange={(e) => onColFilterChange(e.target.value)}
            placeholder="Filter collections…"
            className="w-48 rounded border border-slate-300 px-2.5 py-1 text-xs"
          />
        </div>
        <table className="w-full text-left text-xs">
          <thead className="border-b border-slate-200 bg-slate-50 text-[11px] uppercase text-slate-500">
            <tr>
              <th className="px-4 py-2.5">Name</th>
              <th className="px-4 py-2.5">Dim</th>
              <th className="px-4 py-2.5">Metric</th>
              <th className="px-4 py-2.5">Vectors</th>
              <th className="px-4 py-2.5">Memory</th>
              <th className="px-4 py-2.5">State</th>
              <th className="px-4 py-2.5 text-right">Actions</th>
            </tr>
          </thead>
          <tbody className="divide-y divide-slate-100">
            {filtered.map((c) => {
              const curlKey = `curl-${c.name}`;
              const statsUrl =
                c.name === "default"
                  ? `${baseUrl.replace(/\/$/, "")}/stats`
                  : `${baseUrl.replace(/\/$/, "")}/api/collections/${encodeURIComponent(c.name)}/stats`;
              return (
                <tr key={c.name} className="hover:bg-slate-50">
                  <td className="px-4 py-2.5 font-mono font-semibold text-slate-800">
                    {c.name}
                    {c.is_default && (
                      <span className="ml-2 rounded border border-slate-200 bg-slate-100 px-1.5 py-0.5 text-[10px] uppercase text-slate-500">
                        default
                      </span>
                    )}
                  </td>
                  <td className="px-4 py-2.5 font-mono">{c.dim}</td>
                  <td className="px-4 py-2.5">{c.metric}</td>
                  <td className="px-4 py-2.5 font-mono">{c.count}</td>
                  <td className="px-4 py-2.5 font-mono">{formatBytes(c.memory_bytes)}</td>
                  <td className="px-4 py-2.5">
                    <StatusBadge tone={c.loaded !== false ? "ok" : "warn"}>
                      {c.loaded !== false ? "loaded" : "unloaded"}
                    </StatusBadge>
                  </td>
                  <td className="px-4 py-2.5 text-right whitespace-nowrap">
                    <Button
                      size="xs"
                      className="mr-1.5"
                      onClick={() => onCopy(curlKey, `curl -sS "${statsUrl}"`)}
                      title="Copy stats cURL"
                    >
                      {copiedKey === curlKey ? <Check className="h-3 w-3 text-emerald-600" /> : <Copy className="h-3 w-3" />}
                      cURL
                    </Button>
                    <Button size="xs" className="mr-1.5" onClick={() => onOpen(c.name)}>
                      Open
                    </Button>
                    {!c.is_default && (
                      <button
                        onClick={() => onDelete(c.name)}
                        className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50"
                        title="Delete collection"
                      >
                        <Trash2 className="h-3.5 w-3.5" />
                      </button>
                    )}
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>
    </div>
  );
}
