import React from "react";
import { Check, Copy } from "lucide-react";
import { API_PRESETS } from "../lib/helpers";

interface ApiExplorerPageProps {
  collection: string;
  reqMethod: string;
  reqPath: string;
  reqScopeCol: boolean;
  reqBody: string;
  reqOutput: string;
  reqStatus: string;
  copiedKey: string;
  onMethodChange: (m: string) => void;
  onPathChange: (p: string) => void;
  onScopeColChange: (v: boolean) => void;
  onBodyChange: (b: string) => void;
  onSubmit: (e: React.FormEvent) => void;
  onCopy: (key: string, text: string) => void;
}

export function ApiExplorerPage(props: ApiExplorerPageProps) {
  const {
    collection,
    reqMethod,
    reqPath,
    reqScopeCol,
    reqBody,
    reqOutput,
    reqStatus,
    copiedKey,
    onMethodChange,
    onPathChange,
    onScopeColChange,
    onBodyChange,
    onSubmit,
    onCopy,
  } = props;

  return (
    <div className="space-y-4">
      <div className="flex flex-wrap gap-1.5">
        {API_PRESETS.map((p) => (
          <button
            key={p.label}
            type="button"
            onClick={() => {
              onMethodChange(p.method);
              onPathChange(p.path);
              onBodyChange(p.body || "");
            }}
            className="rounded border border-slate-300 bg-white px-2.5 py-1 text-xs font-semibold text-slate-700 hover:border-[#0b3c78] hover:text-[#0b3c78]"
          >
            <span className="mr-1 font-mono text-[10px] text-slate-400">{p.method}</span>
            {p.label}
          </button>
        ))}
      </div>
      <form
        onSubmit={onSubmit}
        className="space-y-3 rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs"
      >
        <div className="flex flex-wrap gap-2">
          <select
            value={reqMethod}
            onChange={(e) => onMethodChange(e.target.value)}
            className="rounded border border-slate-300 px-3 py-1.5 text-xs font-bold"
          >
            {["GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"].map((m) => (
              <option key={m}>{m}</option>
            ))}
          </select>
          <input
            value={reqPath}
            onChange={(e) => onPathChange(e.target.value)}
            className="min-w-[200px] flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
          />
          <button
            type="submit"
            className="rounded bg-[#0b3c78] px-4 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
          >
            Send Request
          </button>
        </div>
        <label className="inline-flex items-center gap-2 text-xs text-slate-600">
          <input
            type="checkbox"
            checked={reqScopeCol}
            onChange={(e) => onScopeColChange(e.target.checked)}
          />
          Scope `/api/*` and `/stats` to active collection (`{collection}`)
        </label>
        <textarea
          value={reqBody}
          onChange={(e) => onBodyChange(e.target.value)}
          rows={4}
          placeholder='{"query":[0.1,0.2,0.3],"k":5}'
          className="w-full rounded border border-slate-300 p-3 font-mono text-xs"
        />
        <div className="flex items-center justify-between text-[11px] font-bold uppercase text-slate-500">
          <span>Response</span>
          <div className="flex items-center gap-3">
            <span className="font-mono normal-case">{reqStatus}</span>
            {reqOutput && (
              <button
                type="button"
                onClick={() => onCopy("api-resp", reqOutput)}
                className="inline-flex items-center gap-1 hover:text-slate-800"
              >
                {copiedKey === "api-resp" ? (
                  <Check className="h-3.5 w-3.5 text-emerald-600" />
                ) : (
                  <Copy className="h-3.5 w-3.5" />
                )}{" "}
                Copy
              </button>
            )}
          </div>
        </div>
        <pre className="max-h-96 overflow-auto rounded bg-slate-900 p-4 font-mono text-xs text-slate-100">
          {reqOutput || "Send a request to inspect live output."}
        </pre>
      </form>
    </div>
  );
}
