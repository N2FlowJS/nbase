import React from "react";
import { Save } from "lucide-react";
import { formatBytes, formatMicros, HealthInfo, StatsInfo, UpdateInfo } from "../lib/api";
import { Button, ProgressBar, SectionCard, StatCard } from "./ui";

export function OverviewPage({
  health,
  stats,
  cacheCap,
  onCacheCapChange,
  onApplyCache,
  onAdmin,
  updateTag,
  onUpdateTagChange,
  updateInfo,
  updateStatus,
  onCheckUpdate,
  onInstallUpdate,
  metricsFilter,
  onMetricsFilterChange,
  metricsList,
}: {
  health: HealthInfo | null;
  stats: StatsInfo | null;
  cacheCap: number;
  onCacheCapChange: (v: number) => void;
  onApplyCache: (clear: boolean) => void;
  onAdmin: (action: "save" | "checkpoint" | "compact" | "rebuild") => void;
  updateTag: string;
  onUpdateTagChange: (v: string) => void;
  updateInfo: UpdateInfo | null;
  updateStatus: string;
  onCheckUpdate: () => void;
  onInstallUpdate: () => void;
  metricsFilter: string;
  onMetricsFilterChange: (v: string) => void;
  metricsList: Array<{ name: string; value: string }>;
}) {
  const hits = stats?.cache_hits ?? 0;
  const misses = stats?.cache_misses ?? 0;
  const hitPct = hits + misses > 0 ? Math.round((hits / (hits + misses)) * 100) : 0;
  const active = stats?.active_vectors ?? 0;
  const slots = stats?.total_slots ?? 0;
  const slotPct = slots > 0 ? Math.min(100, Math.round((active / slots) * 100)) : 0;

  return (
    <div className="space-y-5">
      <div className="grid grid-cols-2 gap-3 lg:grid-cols-4">
        <StatCard
          label="Active Vectors"
          value={stats?.active_vectors ?? "—"}
          sub={`Slots: ${stats?.total_slots ?? "—"} · Tombstones: ${stats?.tombstones ?? 0}`}
        />
        <StatCard label="Dimensions" value={stats?.dim ?? "—"} sub={`Metric: ${stats?.metric ?? "—"}`} />
        <StatCard
          label="Memory Footprint"
          value={stats ? formatBytes(stats.memory_bytes) : "—"}
          sub={stats?.mmap_backed ? "mmap-backed" : "in-memory"}
        />
        <StatCard
          label="Text Documents"
          value={stats?.text_docs ?? "—"}
          sub={`HNSW: ${stats?.hnsw_enabled ? `L${stats.hnsw_max_level} (${stats.hnsw_active_nodes})` : "off"}`}
        />
      </div>

      <SectionCard
        title="Persistence, Cache & Latency"
        actions={
          <>
            <Button variant="primary" onClick={() => onAdmin("save")}>
              <Save className="h-3.5 w-3.5" /> Save Snapshot
            </Button>
            <Button onClick={() => onAdmin("checkpoint")}>Checkpoint</Button>
            <Button onClick={() => onAdmin("compact")}>Compact</Button>
            <Button onClick={() => onAdmin("rebuild")}>Rebuild HNSW</Button>
          </>
        }
        bodyClassName="grid grid-cols-1 gap-4 p-4 md:grid-cols-2"
      >
        <div className="grid grid-cols-3 gap-2.5 text-center">
          {[
            { label: "p50 Latency", value: formatMicros(stats?.search_p50_us) },
            { label: "p95 Latency", value: formatMicros(stats?.search_p95_us) },
            { label: "p99 Latency", value: formatMicros(stats?.search_p99_us) },
          ].map((lat) => (
            <div key={lat.label} className="rounded border border-slate-200 bg-slate-50 p-2.5">
              <div className="text-[10px] font-bold uppercase text-slate-500">{lat.label}</div>
              <div className="mt-0.5 font-mono text-sm font-bold text-slate-900">{lat.value}</div>
            </div>
          ))}
        </div>
        <div className="flex flex-wrap items-center gap-2">
          <label className="text-[11px] font-bold uppercase text-slate-500">Cache entries:</label>
          <input
            type="number"
            min={0}
            value={cacheCap}
            onChange={(e) => onCacheCapChange(Number(e.target.value))}
            className="w-24 rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs"
          />
          <Button onClick={() => onApplyCache(false)}>Apply</Button>
          <Button onClick={() => onApplyCache(true)}>Clear</Button>
          <span className="ml-auto font-mono text-xs text-slate-500">
            {hits} hits / {misses} misses
          </span>
        </div>
        <div className="grid grid-cols-1 gap-3 border-t border-slate-100 pt-3 sm:grid-cols-2 md:col-span-2">
          <ProgressBar label="Cache Hit Rate" valueLabel={`${hitPct}%`} percent={hitPct} />
          <ProgressBar
            label={`Slot Utilization (${active}/${slots})`}
            valueLabel={`${slotPct}%`}
            percent={slotPct}
            barClassName="bg-emerald-600"
          />
        </div>
      </SectionCard>

      <SectionCard
        title="GitHub Release Updates (SHA-256 Verified)"
        actions={
          <>
            <Button onClick={onCheckUpdate}>✓ Check Update</Button>
            {updateInfo?.asset_name && (
              <Button variant="primary" onClick={onInstallUpdate}>
                Install v{updateInfo.latest}
              </Button>
            )}
          </>
        }
      >
        <div className="flex flex-wrap items-center gap-3">
          <div className="min-w-[200px] flex-1">
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Release Tag</label>
            <input
              value={updateTag}
              onChange={(e) => onUpdateTagChange(e.target.value)}
              placeholder={`latest or v${health?.version || "1.29.0"}`}
              className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
            />
          </div>
          <div className="min-w-[240px] flex-[2]">
            <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Status</label>
            <div className="rounded border border-slate-200 bg-slate-50 px-3 py-1.5 font-mono text-xs text-slate-700">
              {updateStatus}
            </div>
          </div>
        </div>
      </SectionCard>

      <SectionCard
        title="Prometheus Metrics (/metrics)"
        actions={
          <input
            value={metricsFilter}
            onChange={(e) => onMetricsFilterChange(e.target.value)}
            placeholder="Filter metric…"
            className="w-48 rounded border border-slate-300 px-2.5 py-1 text-xs"
          />
        }
      >
        {metricsList.length === 0 ? (
          <p className="text-xs text-slate-400">No metrics matched.</p>
        ) : (
          <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-3 lg:grid-cols-4">
            {metricsList.slice(0, 24).map((m) => (
              <div key={m.name} className="rounded border border-slate-200 bg-slate-50 px-3 py-2">
                <div className="truncate font-mono text-[11px] text-slate-500" title={m.name}>
                  {m.name}
                </div>
                <div className="mt-0.5 font-mono text-sm font-bold text-slate-900">{m.value}</div>
              </div>
            ))}
          </div>
        )}
      </SectionCard>
    </div>
  );
}
