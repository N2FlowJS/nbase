import React from "react";

export function Footer({
  statusMsg,
  version,
}: {
  statusMsg: string;
  version?: string;
}) {
  return (
    <footer className="border-t border-slate-200 bg-white px-5 py-2 text-[11px] text-slate-500">
      <div className="mx-auto flex max-w-6xl items-center justify-between gap-3">
        <span className="truncate font-mono">{statusMsg}</span>
        <span className="shrink-0 font-mono text-slate-400">
          nbase {version ? `v${version}` : ""} · React 19 · Vite 8 · TW v4 · TS 7
        </span>
      </div>
    </footer>
  );
}
