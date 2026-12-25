import React from "react";
import { ExternalLink, Moon, RefreshCw, Sun } from "lucide-react";
import { CollectionInfo, HealthInfo, StatsInfo } from "../lib/api";

export function Header({
  health,
  stats,
  baseUrl,
  collection,
  collections,
  connected,
  connError,
  dark,
  onCollectionChange,
  onToggleDark,
  onRefresh,
}: {
  health: HealthInfo | null;
  stats: StatsInfo | null;
  baseUrl: string;
  collection: string;
  collections: CollectionInfo[];
  connected: boolean;
  connError: string;
  dark: boolean;
  onCollectionChange: (name: string) => void;
  onToggleDark: () => void;
  onRefresh: () => void;
}) {
  return (
    <>
      <div className="flex h-1 w-full">
        <div className="w-3/4 bg-[#0b3c78]" />
        <div className="w-1/4 bg-[#dc2626]" />
      </div>
      <header className="border-b border-slate-200 bg-white">
        <div className="mx-auto flex max-w-6xl flex-wrap items-center justify-between gap-3 px-5 py-3.5">
          <div className="flex items-center gap-3">
            <img src="./logo.svg" alt="nbase" className="h-9 w-9 rounded" />
            <div>
              <h1 className="text-base font-bold leading-tight text-[#0b3c78]">nbase Studio</h1>
              <div className="font-mono text-[11px] text-slate-500">
                {health ? `v${health.version}` : "offline"}
                <span className="mx-1.5 text-slate-300">|</span>
                {health?.simd || "—"}
                <span className="mx-1.5 text-slate-300">|</span>
                {baseUrl.replace(/^https?:\/\//, "")}
              </div>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <select
              value={collection}
              onChange={(e) => onCollectionChange(e.target.value)}
              aria-label="Active collection"
              className="rounded border border-slate-300 bg-slate-50 px-2.5 py-1.5 font-mono text-xs font-medium text-slate-800 focus:border-[#0b3c78] focus:outline-none"
            >
              {(collections.length ? collections : [{ name: "default", dim: stats?.dim || 0 }]).map((c) => (
                <option key={c.name} value={c.name}>
                  {c.name} {c.dim ? `(${c.dim}d)` : ""}
                </option>
              ))}
            </select>

            <a
              href={baseUrl}
              target="_blank"
              rel="noreferrer"
              className="inline-flex items-center gap-1.5 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white transition hover:bg-[#093060]"
            >
              <ExternalLink className="h-3.5 w-3.5" /> Open Web UI
            </a>

            <span
              className={`inline-flex items-center gap-1.5 rounded border px-3 py-1.5 text-[11px] font-bold uppercase tracking-wide ${
                connected
                  ? "border-emerald-300 bg-emerald-50 text-emerald-700"
                  : "border-rose-300 bg-rose-50 text-rose-700"
              }`}
            >
              <span className={`inline-block h-2 w-2 rounded-[1px] ${connected ? "bg-emerald-600" : "bg-rose-600"}`} />
              {connected ? "Service Running" : connError ? "Error" : "Offline"}
            </span>

            <button
              onClick={onToggleDark}
              className="rounded border border-slate-300 bg-white p-1.5 text-slate-600 hover:bg-slate-50"
              title={dark ? "Switch to light mode" : "Switch to dark mode"}
              aria-label="Toggle theme"
            >
              {dark ? <Sun className="h-3.5 w-3.5" /> : <Moon className="h-3.5 w-3.5" />}
            </button>

            <button
              onClick={onRefresh}
              className="rounded border border-slate-300 bg-white p-1.5 text-slate-600 hover:bg-slate-50"
              title="Refresh"
              aria-label="Refresh"
            >
              <RefreshCw className="h-3.5 w-3.5" />
            </button>
          </div>
        </div>
      </header>
    </>
  );
}
