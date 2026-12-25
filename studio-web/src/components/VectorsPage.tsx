import React from "react";
import { Download, Edit3, Save, Shuffle, Trash2, Upload, X } from "lucide-react";
import { StatsInfo, VectorRecord } from "../lib/api";
import { generateRandomVector } from "../lib/helpers";
import { MetadataView } from "./ui";

interface VectorsPageProps {
  collection: string;
  stats: StatsInfo | null;
  vectors: VectorRecord[];
  vecTotal: number;
  vecOffset: number;
  selectedIds: string[];
  allSelected: boolean;
  vecLookupId: string;
  vecIdInput: string;
  vecJsonInput: string;
  vecMetaInput: string;
  vecTextInput: string;
  importOpen: boolean;
  importText: string;
  importing: boolean;
  onVecIdInputChange: (v: string) => void;
  onVecJsonInputChange: (v: string) => void;
  onVecMetaInputChange: (v: string) => void;
  onVecTextInputChange: (v: string) => void;
  onVecLookupIdChange: (v: string) => void;
  onImportOpenChange: (open: boolean) => void;
  onImportTextChange: (v: string) => void;
  onAddVector: (e: React.FormEvent) => void;
  onImportFile: (e: React.ChangeEvent<HTMLInputElement>) => void;
  onImportSubmit: () => void;
  onExport: () => void;
  onLookupVector: (e: React.FormEvent) => void;
  onClearLookup: () => void;
  onBulkDelete: () => void;
  onToggleSelectAll: () => void;
  onToggleSelectId: (id: string) => void;
  onInspectVector: (v: VectorRecord) => void;
  onEditVector: (v: VectorRecord) => void;
  onDeleteVector: (id: string | number) => void;
  onOffsetChange: (fn: (prev: number) => number) => void;
}

export function VectorsPage(props: VectorsPageProps) {
  const {
    collection,
    stats,
    vectors,
    vecTotal,
    vecOffset,
    selectedIds,
    allSelected,
    vecLookupId,
    vecIdInput,
    vecJsonInput,
    vecMetaInput,
    vecTextInput,
    importOpen,
    importText,
    importing,
    onVecIdInputChange,
    onVecJsonInputChange,
    onVecMetaInputChange,
    onVecTextInputChange,
    onVecLookupIdChange,
    onImportOpenChange,
    onImportTextChange,
    onAddVector,
    onImportFile,
    onImportSubmit,
    onExport,
    onLookupVector,
    onClearLookup,
    onBulkDelete,
    onToggleSelectAll,
    onToggleSelectId,
    onInspectVector,
    onEditVector,
    onDeleteVector,
    onOffsetChange,
  } = props;

  return (
    <div className="space-y-4">
      <form
        onSubmit={onAddVector}
        className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs"
      >
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
            Upsert Vector Record
          </h3>
          <div className="flex flex-wrap gap-1.5">
            <button
              type="submit"
              className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
            >
              <Save className="h-3.5 w-3.5" /> Save Vector
            </button>
            <label className="inline-flex cursor-pointer items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50">
              <Upload className="h-3.5 w-3.5" /> Import NDJSON
              <input
                type="file"
                accept=".ndjson,.jsonl,.txt"
                onChange={onImportFile}
                className="hidden"
              />
            </label>
            <button
              type="button"
              onClick={onExport}
              className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
            >
              <Download className="h-3.5 w-3.5" /> Export
            </button>
          </div>
        </div>
        <div className="grid grid-cols-1 gap-3 p-4 md:grid-cols-2">
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
              ID (uint64)
            </label>
            <input
              value={vecIdInput}
              onChange={(e) => onVecIdInputChange(e.target.value)}
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              required
            />
          </div>
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
              Text (optional, BM25)
            </label>
            <input
              value={vecTextInput}
              onChange={(e) => onVecTextInputChange(e.target.value)}
              className="w-full rounded border border-slate-300 px-3 py-1.5 text-xs"
            />
          </div>
          <div>
            <div className="mb-1 flex items-center justify-between">
              <label className="text-[11px] font-bold uppercase text-slate-500">
                Vector JSON ({stats?.dim ?? "?"}d)
              </label>
              <button
                type="button"
                onClick={() => onVecJsonInputChange(generateRandomVector(stats?.dim || 3))}
                className="inline-flex items-center gap-1 text-[11px] font-semibold text-[#0b3c78] hover:underline"
              >
                <Shuffle className="h-3 w-3" /> Generate {stats?.dim || 3}d
              </button>
            </div>
            <input
              value={vecJsonInput}
              onChange={(e) => onVecJsonInputChange(e.target.value)}
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
              required
            />
          </div>
          <div>
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">
              Metadata JSON (optional)
            </label>
            <input
              value={vecMetaInput}
              onChange={(e) => onVecMetaInputChange(e.target.value)}
              placeholder='{"category":"docs"}'
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
            />
          </div>
        </div>
      </form>

      {importOpen && (
        <div className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs space-y-3">
          <div className="flex items-center justify-between">
            <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
              Import NDJSON into "{collection}"
            </h3>
            <button
              onClick={() => onImportOpenChange(false)}
              className="text-slate-400 hover:text-slate-600"
            >
              <X className="h-4 w-4" />
            </button>
          </div>
          <textarea
            rows={5}
            value={importText}
            onChange={(e) => onImportTextChange(e.target.value)}
            placeholder='{"id":1,"vector":[0.1,0.2,0.3],"text":"hello","metadata":{"tag":"a"}}'
            className="w-full rounded border border-slate-300 p-3 font-mono text-xs"
          />
          <button
            disabled={importing}
            onClick={onImportSubmit}
            className="rounded bg-[#0b3c78] px-4 py-1.5 text-xs font-semibold text-white hover:bg-[#093060] disabled:opacity-50"
          >
            {importing ? "Importing…" : "Run Import"}
          </button>
        </div>
      )}

      <div className="flex flex-wrap items-center gap-2">
        <form onSubmit={onLookupVector} className="flex items-center gap-1.5">
          <input
            value={vecLookupId}
            onChange={(e) => onVecLookupIdChange(e.target.value)}
            placeholder="Lookup by ID…"
            className="w-40 rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
          />
          <button
            type="submit"
            className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold hover:bg-slate-50"
          >
            Find
          </button>
          {vecLookupId && (
            <button
              type="button"
              onClick={onClearLookup}
              className="text-xs text-slate-500 hover:underline"
            >
              Clear
            </button>
          )}
        </form>
        {selectedIds.length > 0 && (
          <button
            onClick={onBulkDelete}
            className="ml-auto inline-flex items-center gap-1 rounded border border-rose-300 bg-rose-50 px-3 py-1.5 text-xs font-semibold text-rose-700 hover:bg-rose-100"
          >
            <Trash2 className="h-3.5 w-3.5" /> Delete {selectedIds.length} selected
          </button>
        )}
      </div>

      <div className="overflow-x-auto rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
        <table className="w-full text-left text-xs">
          <thead className="border-b border-slate-200 bg-slate-50 text-[11px] uppercase text-slate-500">
            <tr>
              <th className="w-10 px-3 py-2.5">
                <input type="checkbox" checked={allSelected} onChange={onToggleSelectAll} />
              </th>
              <th className="px-3 py-2.5">ID</th>
              <th className="px-3 py-2.5">Vector preview</th>
              <th className="px-3 py-2.5">Metadata</th>
              <th className="px-3 py-2.5">Text</th>
              <th className="px-3 py-2.5 text-right">Actions</th>
            </tr>
          </thead>
          <tbody className="divide-y divide-slate-100">
            {vectors.length === 0 ? (
              <tr>
                <td colSpan={6} className="px-4 py-6 text-center text-slate-400">
                  No vectors stored in "{collection}" yet.
                </td>
              </tr>
            ) : (
              vectors.map((v) => {
                const idStr = String(v.id);
                return (
                  <tr key={idStr} className="hover:bg-slate-50">
                    <td className="px-3 py-2">
                      <input
                        type="checkbox"
                        checked={selectedIds.includes(idStr)}
                        onChange={() => onToggleSelectId(idStr)}
                      />
                    </td>
                    <td className="px-3 py-2 font-mono font-semibold">
                      <button
                        type="button"
                        onClick={() => onInspectVector(v)}
                        className="text-[#0b3c78] hover:underline"
                        title="Inspect full JSON"
                      >
                        {idStr}
                      </button>
                    </td>
                    <td className="max-w-xs truncate px-3 py-2 font-mono text-slate-500">
                      {v.vector
                        ? `[${v.vector.slice(0, 5).map((x) => x.toFixed(3)).join(", ")}${
                            v.vector.length > 5 ? ", …" : ""
                          }]`
                        : "—"}
                    </td>
                    <td className="max-w-md px-3 py-2">
                      {v.metadata ? <MetadataView metadata={v.metadata} compact /> : "—"}
                    </td>
                    <td className="max-w-xs truncate px-3 py-2 text-slate-600">{v.text || "—"}</td>
                    <td className="px-3 py-2 text-right whitespace-nowrap">
                      <button
                        onClick={() => onEditVector(v)}
                        className="mr-1 rounded border border-slate-300 bg-white p-1 text-slate-600 hover:bg-slate-100"
                        title="Edit"
                      >
                        <Edit3 className="h-3.5 w-3.5" />
                      </button>
                      <button
                        onClick={() => onDeleteVector(v.id)}
                        className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50"
                        title="Delete"
                      >
                        <Trash2 className="h-3.5 w-3.5" />
                      </button>
                    </td>
                  </tr>
                );
              })
            )}
          </tbody>
        </table>
        <div className="flex items-center justify-between border-t border-slate-100 px-4 py-2 text-[11px] text-slate-500">
          <span>
            Showing {vectors.length} of {vecTotal}
          </span>
          <div className="flex gap-1.5">
            <button
              disabled={vecOffset === 0}
              onClick={() => onOffsetChange((o) => Math.max(0, o - 20))}
              className="rounded border border-slate-300 bg-white px-2.5 py-1 font-semibold disabled:opacity-40"
            >
              Prev
            </button>
            <button
              disabled={vecOffset + 20 >= vecTotal}
              onClick={() => onOffsetChange((o) => o + 20)}
              className="rounded border border-slate-300 bg-white px-2.5 py-1 font-semibold disabled:opacity-40"
            >
              Next
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
