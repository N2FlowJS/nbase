import React from "react";
import { X } from "lucide-react";

export function SectionCard({
  title,
  actions,
  children,
  className = "",
  bodyClassName = "p-4",
}: {
  title?: React.ReactNode;
  actions?: React.ReactNode;
  children: React.ReactNode;
  className?: string;
  bodyClassName?: string;
}) {
  return (
    <section
      className={`rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs ${className}`}
    >
      {(title || actions) && (
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          {title && (
            <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">{title}</h3>
          )}
          {actions && <div className="flex flex-wrap items-center gap-1.5">{actions}</div>}
        </div>
      )}
      <div className={bodyClassName}>{children}</div>
    </section>
  );
}

export function Button({
  variant = "secondary",
  size = "sm",
  className = "",
  type = "button",
  ...props
}: React.ButtonHTMLAttributes<HTMLButtonElement> & {
  variant?: "primary" | "secondary" | "danger" | "subtle";
  size?: "xs" | "sm" | "md";
}) {
  const variants = {
    primary: "border border-[#0b3c78] bg-[#0b3c78] text-white hover:bg-[#093060]",
    secondary: "border border-slate-300 bg-white text-slate-700 hover:bg-slate-50",
    danger: "border border-rose-300 bg-rose-50 text-rose-700 hover:bg-rose-100",
    subtle: "border border-sky-200 bg-sky-50 text-[#0b3c78] hover:bg-sky-100",
  };
  const sizes = {
    xs: "px-2.5 py-1 text-[11px]",
    sm: "px-3 py-1.5 text-xs",
    md: "px-4 py-2 text-xs",
  };
  return (
    <button
      type={type}
      className={`inline-flex items-center gap-1.5 rounded font-semibold transition disabled:opacity-40 ${variants[variant]} ${sizes[size]} ${className}`}
      {...props}
    />
  );
}

export function StatCard({
  label,
  value,
  sub,
}: {
  label: string;
  value: string | number;
  sub?: string;
}) {
  return (
    <div className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-3.5 shadow-xs">
      <div className="text-[11px] font-bold uppercase tracking-wide text-slate-500">{label}</div>
      <div className="mt-1 font-mono text-2xl font-bold text-slate-900">{String(value)}</div>
      {sub && <div className="mt-0.5 text-[11px] text-slate-500">{sub}</div>}
    </div>
  );
}

export function StatusBadge({
  tone = "ok",
  children,
}: {
  tone?: "ok" | "err" | "warn" | "neutral";
  children: React.ReactNode;
}) {
  const styles = {
    ok: "border-emerald-300 bg-emerald-50 text-emerald-700",
    err: "border-rose-300 bg-rose-50 text-rose-700",
    warn: "border-amber-300 bg-amber-50 text-amber-700",
    neutral: "border-slate-200 bg-slate-100 text-slate-600",
  };
  return (
    <span
      className={`inline-flex items-center gap-1.5 rounded border px-2 py-0.5 text-[10px] font-bold uppercase tracking-wide ${styles[tone]}`}
    >
      {children}
    </span>
  );
}

export function ProgressBar({
  label,
  valueLabel,
  percent,
  barClassName = "bg-[#0b3c78]",
}: {
  label: string;
  valueLabel: string;
  percent: number;
  barClassName?: string;
}) {
  const clamped = Math.max(0, Math.min(100, percent));
  return (
    <div>
      <div className="mb-1 flex justify-between text-[11px] font-semibold text-slate-500">
        <span>{label}</span>
        <span className="font-mono">{valueLabel}</span>
      </div>
      <div className="h-2 w-full overflow-hidden rounded bg-slate-200">
        <div className={`h-full transition-all ${barClassName}`} style={{ width: `${clamped}%` }} />
      </div>
    </div>
  );
}

export function FieldLabel({ children }: { children: React.ReactNode }) {
  return (
    <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">{children}</label>
  );
}

export function tryParseNestedJson(value: unknown): unknown | null {
  if (typeof value !== "string") return null;
  const trimmed = value.trim();
  if (
    !(trimmed.startsWith("{") && trimmed.endsWith("}")) &&
    !(trimmed.startsWith("[") && trimmed.endsWith("]"))
  ) {
    return null;
  }
  try {
    return JSON.parse(trimmed);
  } catch {
    return null;
  }
}

export function MetadataView({
  metadata,
  compact = false,
}: {
  metadata: Record<string, unknown>;
  compact?: boolean;
}) {
  const entries = Object.entries(metadata);
  if (entries.length === 0) return <span className="text-slate-400">—</span>;

  const scalarEntries: Array<[string, unknown]> = [];
  const nestedEntries: Array<[string, unknown]> = [];

  for (const [k, v] of entries) {
    const parsed = tryParseNestedJson(v);
    if (parsed !== null || (v !== null && typeof v === "object")) {
      nestedEntries.push([k, parsed !== null ? parsed : v]);
    } else {
      scalarEntries.push([k, v]);
    }
  }

  return (
    <div className="min-w-0 space-y-1.5">
      {scalarEntries.length > 0 && (
        <div className="flex min-w-0 flex-wrap gap-1.5">
          {scalarEntries.map(([k, v]) => (
            <span
              key={k}
              className="inline-flex min-w-0 max-w-full items-center gap-1 rounded border border-slate-200 bg-white px-2 py-0.5 text-[11px]"
            >
              <span className="shrink-0 font-semibold text-slate-500">{k}:</span>
              <span className="min-w-0 truncate font-mono text-slate-800" title={String(v)}>
                {String(v)}
              </span>
            </span>
          ))}
        </div>
      )}
      {!compact &&
        nestedEntries.map(([k, parsed]) => (
          <details key={k} className="min-w-0 rounded border border-slate-200 bg-white">
            <summary className="cursor-pointer select-none px-2.5 py-1 text-[11px] font-semibold text-[#0b3c78] hover:bg-slate-50">
              {k} <span className="font-normal text-slate-400">(JSON object — click to expand)</span>
            </summary>
            <pre className="max-h-48 overflow-auto border-t border-slate-100 bg-slate-900 p-2.5 font-mono text-[11px] text-slate-100">
              {JSON.stringify(parsed, null, 2)}
            </pre>
          </details>
        ))}
      {compact && nestedEntries.length > 0 && (
        <div className="text-[10px] font-semibold text-slate-400">
          +{nestedEntries.map(([k]) => k).join(", ")} (click ID to inspect)
        </div>
      )}
    </div>
  );
}

export function Modal({
  title,
  actions,
  onClose,
  children,
}: {
  title: React.ReactNode;
  actions?: React.ReactNode;
  onClose: () => void;
  children: React.ReactNode;
}) {
  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-slate-900/50 p-4"
      onClick={onClose}
    >
      <div
        className="w-full max-w-2xl rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xl"
        onClick={(e) => e.stopPropagation()}
      >
        <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
          <h3 className="font-mono text-sm font-bold text-[#0b3c78]">{title}</h3>
          <div className="flex items-center gap-1.5">
            {actions}
            <button
              type="button"
              onClick={onClose}
              className="rounded p-1 text-slate-400 hover:bg-slate-100 hover:text-slate-700"
              aria-label="Close modal"
            >
              <X className="h-4 w-4" />
            </button>
          </div>
        </div>
        {children}
      </div>
    </div>
  );
}
