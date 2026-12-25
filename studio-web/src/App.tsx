import React, { useCallback, useEffect, useState } from "react";
import {
  Activity,
  Check,
  Code2,
  Copy,
  Database,
  Download,
  Edit3,
  ExternalLink,
  Eye,
  EyeOff,
  KeyRound,
  Layers,
  Moon,
  Plus,
  RefreshCw,
  Save,
  Search,
  Settings,
  Shuffle,
  Sun,
  Trash2,
  Upload,
  X,
} from "lucide-react";
import {
  apiRequest,
  CollectionInfo,
  formatBytes,
  formatMicros,
  HealthInfo,
  parseMetrics,
  scopePath,
  StatsInfo,
  UpdateInfo,
  VectorRecord,
} from "./lib/api";

type Page = "overview" | "collections" | "vectors" | "search" | "api" | "settings";

const VALID_PAGES: Page[] = ["overview", "collections", "vectors", "search", "api", "settings"];

function pageFromHash(): Page {
  const h = window.location.hash.replace(/^#\/?/, "").toLowerCase();
  return (VALID_PAGES.includes(h as Page) ? h : "overview") as Page;
}

const METRICS = [
  "cosine",
  "euclidean",
  "inner_product",
  "squared_euclidean",
  "manhattan",
  "chebyshev",
  "hamming",
];

const API_PRESETS: Array<{ label: string; method: string; path: string; body?: string }> = [
  { label: "Health", method: "GET", path: "/health" },
  { label: "Stats", method: "GET", path: "/stats" },
  { label: "Metrics", method: "GET", path: "/metrics" },
  { label: "Collections", method: "GET", path: "/api/collections" },
  { label: "List Vectors", method: "GET", path: "/api/vectors?limit=10&includeMetadata=true&includeText=true" },
  {
    label: "Search",
    method: "POST",
    path: "/api/search",
    body: '{\n  "query": [0.1, 0.2, 0.3],\n  "k": 5,\n  "includeMetadata": true,\n  "includeText": true\n}',
  },
  { label: "Save", method: "POST", path: "/api/admin/save" },
  { label: "Check Update", method: "GET", path: "/api/admin/update?tag=latest" },
];

function generateRandomVector(dim: number): string {
  const safeDim = dim > 0 && dim <= 65536 ? dim : 3;
  const arr = Array.from({ length: safeDim }, () => Number((Math.random() * 2 - 1).toFixed(4)));
  const norm = Math.sqrt(arr.reduce((s, v) => s + v * v, 0)) || 1;
  return JSON.stringify(arr.map((v) => Number((v / norm).toFixed(4))));
}

function generateToken(): string {
  const bytes = new Uint8Array(24);
  crypto.getRandomValues(bytes);
  return Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
}

export default function App() {
  const [page, setPage] = useState<Page>(pageFromHash);
  const [dark, setDark] = useState<boolean>(() => localStorage.getItem("nbase-theme") === "dark");
  const [baseUrl, setBaseUrl] = useState<string>(() => localStorage.getItem("nbase-url") || window.location.origin);
  const [apiKey, setApiKey] = useState<string>(() => sessionStorage.getItem("nbase-api-key") || "");
  const [showKey, setShowKey] = useState(false);
  const [collection, setCollection] = useState<string>(() => localStorage.getItem("nbase-collection") || "default");
  const [refreshSec, setRefreshSec] = useState<number>(() => Number(localStorage.getItem("nbase-refresh-sec") || "30"));

  const [connected, setConnected] = useState(false);
  const [connError, setConnError] = useState("");
  const [health, setHealth] = useState<HealthInfo | null>(null);
  const [stats, setStats] = useState<StatsInfo | null>(null);
  const [collections, setCollections] = useState<CollectionInfo[]>([]);
  const [metricsRaw, setMetricsRaw] = useState("");
  const [metricsFilter, setMetricsFilter] = useState("");
  const [statusMsg, setStatusMsg] = useState("Ready.");
  const [toast, setToast] = useState<{ msg: string; kind: "ok" | "err" } | null>(null);
  const [copiedKey, setCopiedKey] = useState("");

  // Vectors state
  const [vectors, setVectors] = useState<VectorRecord[]>([]);
  const [vecTotal, setVecTotal] = useState(0);
  const [vecOffset, setVecOffset] = useState(0);
  const [selectedIds, setSelectedIds] = useState<string[]>([]);
  const [inspectVec, setInspectVec] = useState<VectorRecord | null>(null);
  const [vecLookupId, setVecLookupId] = useState("");
  const [vecIdInput, setVecIdInput] = useState("1");
  const [vecJsonInput, setVecJsonInput] = useState("[0.1, 0.2, 0.3]");
  const [vecMetaInput, setVecMetaInput] = useState("");
  const [vecTextInput, setVecTextInput] = useState("");
  const [importOpen, setImportOpen] = useState(false);
  const [importText, setImportText] = useState("");
  const [importing, setImporting] = useState(false);

  // Collections create form
  const [colFilter, setColFilter] = useState("");
  const [newColName, setNewColName] = useState("");
  const [newColDim, setNewColDim] = useState(1024);
  const [newColMetric, setNewColMetric] = useState("cosine");

  // Search state
  const [searchMode, setSearchMode] = useState<"vector" | "text" | "hybrid" | "similar">("vector");
  const [searchVec, setSearchVec] = useState("[0.1, 0.2, 0.3]");
  const [searchText, setSearchText] = useState("");
  const [searchSimilarId, setSearchSimilarId] = useState("");
  const [searchFilter, setSearchFilter] = useState("");
  const [searchMaxDist, setSearchMaxDist] = useState("");
  const [searchK, setSearchK] = useState(10);
  const [searchAlpha, setSearchAlpha] = useState(0.5);
  const [searchResults, setSearchResults] = useState<VectorRecord[]>([]);
  const [searchMs, setSearchMs] = useState<number | null>(null);

  // Admin & Updater state
  const [cacheCap, setCacheCap] = useState(0);
  const [updateTag, setUpdateTag] = useState("latest");
  const [updateInfo, setUpdateInfo] = useState<UpdateInfo | null>(null);
  const [updateStatus, setUpdateStatus] = useState("Not checked yet");

  // API explorer state
  const [reqMethod, setReqMethod] = useState("GET");
  const [reqPath, setReqPath] = useState("/stats");
  const [reqScopeCol, setReqScopeCol] = useState(true);
  const [reqBody, setReqBody] = useState("");
  const [reqOutput, setReqOutput] = useState("");
  const [reqStatus, setReqStatus] = useState("");

  const showToast = (msg: string, kind: "ok" | "err" = "ok") => {
    setStatusMsg(msg);
    setToast({ msg, kind });
    setTimeout(() => setToast((cur) => (cur?.msg === msg ? null : cur)), 3200);
  };

  const copyText = async (key: string, text: string) => {
    try {
      await navigator.clipboard.writeText(text);
      setCopiedKey(key);
      setStatusMsg("Copied to clipboard.");
      setTimeout(() => setCopiedKey((c) => (c === key ? "" : c)), 1500);
    } catch {
      showToast("Clipboard permission denied", "err");
    }
  };

  const api = useCallback(
    <T = unknown,>(path: string, opts?: RequestInit & { responseType?: "json" | "text" }) =>
      apiRequest<T>(baseUrl, apiKey, scopePath(path, collection), opts),
    [baseUrl, apiKey, collection]
  );

  const loadAll = useCallback(async () => {
    try {
      const [h, colRes] = await Promise.all([
        apiRequest<HealthInfo>(baseUrl, apiKey, "/health"),
        apiRequest<{ collections: CollectionInfo[] }>(baseUrl, apiKey, "/api/collections"),
      ]);
      setHealth(h);
      const list = Array.isArray(colRes?.collections) ? colRes.collections : [];
      setCollections(list);
      const active = list.some((c) => c.name === collection) ? collection : "default";
      if (active !== collection) setCollection(active);

      const [st, mx] = await Promise.all([
        apiRequest<StatsInfo>(baseUrl, apiKey, scopePath("/stats", active)),
        apiRequest<string>(baseUrl, apiKey, "/metrics", { responseType: "text" }).catch(() => ""),
      ]);
      setStats(st);
      setCacheCap(st.cache_capacity || 0);
      setMetricsRaw(mx);
      setConnected(true);
      setConnError("");
      setStatusMsg(`Connected to ${baseUrl} · active collection "${active}" (${st.active_vectors} vectors).`);
    } catch (err) {
      setConnected(false);
      const msg = err instanceof Error ? err.message : "Connection failed";
      setConnError(msg);
      setStatusMsg(`Connection error: ${msg}`);
    }
  }, [baseUrl, apiKey, collection]);

  const loadVectors = useCallback(
    async (offset = vecOffset) => {
      try {
        const res = await api<{ results?: VectorRecord[]; total?: number }>(
          `/api/vectors?offset=${offset}&limit=20&includeVectors=true&includeMetadata=true&includeText=true`
        );
        setVectors(Array.isArray(res.results) ? res.results : []);
        setVecTotal(Number(res.total || 0));
        setSelectedIds([]);
      } catch (err) {
        showToast(err instanceof Error ? err.message : "Failed to load vectors", "err");
      }
    },
    [api, vecOffset]
  );

  useEffect(() => {
    const onHash = () => setPage(pageFromHash());
    window.addEventListener("hashchange", onHash);
    return () => window.removeEventListener("hashchange", onHash);
  }, []);

  useEffect(() => {
    document.documentElement.classList.toggle("dark", dark);
    localStorage.setItem("nbase-theme", dark ? "dark" : "light");
  }, [dark]);

  const navigate = (next: Page) => {
    setPage(next);
    window.location.hash = next;
  };

  useEffect(() => {
    loadAll();
    if (refreshSec <= 0) return;
    const timer = setInterval(loadAll, refreshSec * 1000);
    return () => clearInterval(timer);
  }, [loadAll, refreshSec]);

  useEffect(() => {
    if (page === "vectors" && connected) {
      loadVectors(vecOffset);
    }
  }, [page, connected, collection, vecOffset, loadVectors]);

  const handleCreateCollection = async (e: React.FormEvent) => {
    e.preventDefault();
    try {
      const name = newColName.trim();
      await apiRequest(baseUrl, apiKey, "/api/collections", {
        method: "POST",
        body: JSON.stringify({ name, dim: Number(newColDim), metric: newColMetric }),
      });
      showToast(`Created collection "${name}" (${newColDim}d)`);
      setCollection(name);
      localStorage.setItem("nbase-collection", name);
      setNewColName("");
      await loadAll();
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Failed to create collection", "err");
    }
  };

  const handleDeleteCollection = async (name: string) => {
    if (name === "default") return;
    if (!window.confirm(`Delete collection "${name}" permanently?`)) return;
    try {
      await apiRequest(baseUrl, apiKey, `/api/collections/${encodeURIComponent(name)}`, { method: "DELETE" });
      showToast(`Deleted collection "${name}"`);
      if (collection === name) {
        setCollection("default");
        localStorage.setItem("nbase-collection", "default");
      }
      await loadAll();
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Failed to delete collection", "err");
    }
  };

  const handleAddVector = async (e: React.FormEvent) => {
    e.preventDefault();
    try {
      const payload: Record<string, unknown> = {
        id: Number(vecIdInput),
        vector: JSON.parse(vecJsonInput),
      };
      if (vecMetaInput.trim()) payload.metadata = JSON.parse(vecMetaInput);
      if (vecTextInput.trim()) payload.text = vecTextInput;
      await api("/api/vectors/upsert", { method: "POST", body: JSON.stringify(payload) });
      showToast(`Saved vector #${vecIdInput}`);
      await Promise.all([loadAll(), loadVectors(vecOffset)]);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Invalid vector/metadata JSON", "err");
    }
  };

  const handleLookupVector = async (e: React.FormEvent) => {
    e.preventDefault();
    const id = vecLookupId.trim();
    if (!id) {
      await loadVectors(0);
      return;
    }
    try {
      const rec = await api<VectorRecord>(
        `/api/vectors/${encodeURIComponent(id)}?includeVectors=true&includeMetadata=true&includeText=true`
      );
      setVectors([rec]);
      setVecTotal(1);
      setSelectedIds([]);
    } catch (err) {
      showToast(err instanceof Error ? err.message : `Vector #${id} not found`, "err");
    }
  };

  const handleEditVector = (v: VectorRecord) => {
    setVecIdInput(String(v.id));
    setVecJsonInput(v.vector ? JSON.stringify(v.vector) : "[]");
    setVecMetaInput(v.metadata ? JSON.stringify(v.metadata) : "");
    setVecTextInput(v.text || "");
    window.scrollTo({ top: 0, behavior: "smooth" });
    showToast(`Loaded vector #${v.id} into editor`);
  };

  const handleDeleteVector = async (id: string | number) => {
    try {
      await api(`/api/vectors/${encodeURIComponent(String(id))}`, { method: "DELETE" });
      showToast(`Deleted vector #${id}`);
      await Promise.all([loadAll(), loadVectors(vecOffset)]);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Failed to delete vector", "err");
    }
  };

  const handleBulkDelete = async () => {
    if (selectedIds.length === 0) return;
    if (!window.confirm(`Delete ${selectedIds.length} selected vector(s)?`)) return;
    try {
      await api("/api/vectors/delete-batch", {
        method: "POST",
        body: JSON.stringify({ ids: selectedIds.map((id) => Number(id)) }),
      });
      showToast(`Deleted ${selectedIds.length} vector(s)`);
      setSelectedIds([]);
      await Promise.all([loadAll(), loadVectors(vecOffset)]);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Bulk delete failed", "err");
    }
  };

  const handleImportSubmit = async () => {
    if (!importText.trim()) return;
    setImporting(true);
    try {
      const res = await api<{ imported?: number; failed?: number }>("/api/vectors/import", {
        method: "POST",
        headers: { "Content-Type": "application/x-ndjson" },
        body: importText,
      });
      showToast(`Imported ${res.imported ?? 0} record(s)${res.failed ? `, ${res.failed} failed` : ""}`);
      setImportText("");
      setImportOpen(false);
      await Promise.all([loadAll(), loadVectors(0)]);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Import failed", "err");
    } finally {
      setImporting(false);
    }
  };

  const handleImportFile = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    if (!file) return;
    const text = await file.text();
    setImportText(text);
    setImportOpen(true);
    e.target.value = "";
  };

  const handleExport = async () => {
    try {
      const ndjson = await api<string>(
        "/api/vectors/export?includeVectors=true&includeMetadata=true&includeText=true",
        { responseType: "text" }
      );
      const blob = new Blob([ndjson], { type: "application/x-ndjson" });
      const a = document.createElement("a");
      a.href = URL.createObjectURL(blob);
      a.download = `nbase-${collection}.ndjson`;
      a.click();
      URL.revokeObjectURL(a.href);
      showToast(`Exported nbase-${collection}.ndjson`);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Export failed", "err");
    }
  };

  const handleSearch = async (e: React.FormEvent) => {
    e.preventDefault();
    const t0 = performance.now();
    try {
      const extra: Record<string, unknown> = {
        k: Number(searchK),
        includeMetadata: true,
        includeText: true,
      };
      if (searchFilter.trim()) extra.filter = JSON.parse(searchFilter);
      if (searchMaxDist.trim()) extra.maxDistance = Number(searchMaxDist);

      let res: { results?: VectorRecord[] };
      if (searchMode === "vector") {
        res = await api("/api/search", {
          method: "POST",
          body: JSON.stringify({ query: JSON.parse(searchVec), ...extra }),
        });
      } else if (searchMode === "text") {
        res = await api("/api/search/text", {
          method: "POST",
          body: JSON.stringify({ query: searchText, ...extra }),
        });
      } else if (searchMode === "similar") {
        res = await api(`/api/vectors/${encodeURIComponent(searchSimilarId.trim())}/similar`, {
          method: "POST",
          body: JSON.stringify(extra),
        });
      } else {
        res = await api("/api/search/hybrid", {
          method: "POST",
          body: JSON.stringify({
            query: JSON.parse(searchVec),
            text: searchText,
            alpha: Number(searchAlpha),
            ...extra,
          }),
        });
      }
      setSearchMs(performance.now() - t0);
      setSearchResults(Array.isArray(res?.results) ? res.results : []);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Search failed", "err");
    }
  };

  const handleAdmin = async (action: "save" | "checkpoint" | "compact" | "rebuild") => {
    try {
      await api(`/api/admin/${action}`, { method: "POST" });
      showToast(`Action "${action}" succeeded`);
      await loadAll();
    } catch (err) {
      showToast(err instanceof Error ? err.message : `Failed: ${action}`, "err");
    }
  };

  const handleApplyCache = async (clear: boolean) => {
    try {
      await api("/api/admin/cache", {
        method: "POST",
        body: JSON.stringify({ max_entries: Number(cacheCap), clear }),
      });
      showToast(clear ? "Cache cleared" : `Cache capacity set to ${cacheCap}`);
      await loadAll();
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Cache update failed", "err");
    }
  };

  const handleCheckUpdate = async () => {
    const tag = updateTag.trim() || "latest";
    setUpdateStatus(`Checking ${tag}…`);
    try {
      const info = await apiRequest<UpdateInfo>(
        baseUrl,
        apiKey,
        `/api/admin/update?tag=${encodeURIComponent(tag)}`
      );
      setUpdateInfo(info);
      const msg = info.update_available
        ? `Update available: v${info.current} → v${info.latest} (${info.asset_name})`
        : `Current v${info.current} · Release v${info.latest} (${info.asset_name || "no asset"})`;
      setUpdateStatus(msg);
      setStatusMsg(msg);
    } catch (err) {
      setUpdateInfo(null);
      const msg = err instanceof Error ? err.message : "Update check failed";
      setUpdateStatus(msg);
      setStatusMsg(msg);
    }
  };

  const handleInstallUpdate = async () => {
    const tag = updateTag.trim() || "latest";
    if (!window.confirm(`Download, verify SHA-256 and install release ${tag}?`)) return;
    try {
      const res = await apiRequest<{ message?: string }>(baseUrl, apiKey, "/api/admin/update", {
        method: "POST",
        body: JSON.stringify({ tag }),
      });
      setUpdateStatus(res.message || "Update started in background");
      showToast(res.message || "Update started");
    } catch (err) {
      setUpdateStatus(err instanceof Error ? err.message : "Install failed");
    }
  };

  const handleExplorerSend = async (e: React.FormEvent) => {
    e.preventDefault();
    const targetPath = reqScopeCol ? scopePath(reqPath, collection) : reqPath;
    const t0 = performance.now();
    try {
      const raw = await apiRequest<string>(baseUrl, apiKey, targetPath, {
        method: reqMethod,
        body: reqMethod === "GET" || reqMethod === "HEAD" ? undefined : reqBody || undefined,
        responseType: "text",
      });
      setReqStatus(`200 OK · ${(performance.now() - t0).toFixed(1)} ms`);
      try {
        setReqOutput(JSON.stringify(JSON.parse(raw), null, 2));
      } catch {
        setReqOutput(raw);
      }
    } catch (err) {
      setReqStatus(`Error · ${(performance.now() - t0).toFixed(1)} ms`);
      setReqOutput(err instanceof Error ? err.message : String(err));
    }
  };

  const saveSettings = (e: React.FormEvent) => {
    e.preventDefault();
    localStorage.setItem("nbase-url", baseUrl);
    localStorage.setItem("nbase-refresh-sec", String(refreshSec));
    sessionStorage.setItem("nbase-api-key", apiKey);
    showToast("Configuration saved & reconnecting…");
    loadAll();
  };

  const navItems: Array<{ id: Page; label: string; icon: React.ReactNode }> = [
    { id: "overview", label: "Overview", icon: <Activity className="h-3.5 w-3.5" /> },
    { id: "collections", label: `Collections (${collections.length || 1})`, icon: <Layers className="h-3.5 w-3.5" /> },
    { id: "vectors", label: `Vectors (${stats?.active_vectors ?? 0})`, icon: <Database className="h-3.5 w-3.5" /> },
    { id: "search", label: "Search", icon: <Search className="h-3.5 w-3.5" /> },
    { id: "api", label: "API Explorer", icon: <Code2 className="h-3.5 w-3.5" /> },
    { id: "settings", label: "Configuration", icon: <Settings className="h-3.5 w-3.5" /> },
  ];

  const metricsList = parseMetrics(metricsRaw).filter(
    (m) => !metricsFilter.trim() || m.name.toLowerCase().includes(metricsFilter.trim().toLowerCase())
  );

  const allSelected = vectors.length > 0 && vectors.every((v) => selectedIds.includes(String(v.id)));
  const toggleSelectAll = () => setSelectedIds(allSelected ? [] : vectors.map((v) => String(v.id)));
  const toggleSelectId = (id: string) =>
    setSelectedIds((cur) => (cur.includes(id) ? cur.filter((x) => x !== id) : [...cur, id]));

  const pageMeta: Record<Page, { title: string; subtitle: string }> = {
    overview: {
      title: "Engine Overview & Administration",
      subtitle: "Live metrics, cache tuning, WAL persistence, and GitHub Release updates in one console.",
    },
    collections: {
      title: "Multi-Collection Management",
      subtitle: "Create, inspect, and delete isolated collections with independent vector dimensions and metrics.",
    },
    vectors: {
      title: `Vector Records — ${collection}`,
      subtitle: `Upsert, inspect, import/export NDJSON, and manage vectors inside "${collection}" (${stats?.dim ?? "—"}d).`,
    },
    search: {
      title: "Vector, Full-Text & Hybrid Search",
      subtitle: "Run dense HNSW queries, BM25 text search, RRF hybrid ranking, or similarity lookup by ID.",
    },
    api: {
      title: "Interactive REST API Explorer",
      subtitle: "Send authenticated live requests directly to the connected nbased instance.",
    },
    settings: {
      title: "Connection, Token & Runtime Config",
      subtitle: "Manage endpoint URL, Bearer API token, polling interval, and instance details.",
    },
  };

  return (
    <div className="flex min-h-screen flex-col">
      {/* Top Dual-Tone Brand Stripe */}
      <div className="flex h-1 w-full">
        <div className="w-3/4 bg-[#0b3c78]" />
        <div className="w-1/4 bg-[#dc2626]" />
      </div>

      {/* Corporate Header */}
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
              onChange={(e) => {
                setCollection(e.target.value);
                localStorage.setItem("nbase-collection", e.target.value);
                setVecOffset(0);
              }}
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
              onClick={() => setDark((d) => !d)}
              className="rounded border border-slate-300 bg-white p-1.5 text-slate-600 hover:bg-slate-50"
              title={dark ? "Switch to light mode" : "Switch to dark mode"}
              aria-label="Toggle theme"
            >
              {dark ? <Sun className="h-3.5 w-3.5" /> : <Moon className="h-3.5 w-3.5" />}
            </button>

            <button
              onClick={() => {
                loadAll();
                if (page === "vectors") loadVectors(vecOffset);
              }}
              className="rounded border border-slate-300 bg-white p-1.5 text-slate-600 hover:bg-slate-50"
              title="Refresh"
              aria-label="Refresh"
            >
              <RefreshCw className="h-3.5 w-3.5" />
            </button>
          </div>
        </div>
      </header>

      {/* Horizontal Tab Bar */}
      <nav className="border-b border-slate-200 bg-slate-50/70">
        <div className="mx-auto flex max-w-6xl gap-1.5 overflow-x-auto px-5 py-2.5">
          {navItems.map((item) => {
            const active = page === item.id;
            return (
              <button
                key={item.id}
                onClick={() => navigate(item.id)}
                className={`inline-flex shrink-0 items-center gap-1.5 rounded border px-4 py-1.5 text-xs font-semibold transition ${
                  active
                    ? "border-[#0b3c78] bg-[#0b3c78] text-white shadow-sm"
                    : "border-slate-300 bg-white text-slate-700 hover:border-slate-400 hover:bg-slate-100"
                }`}
              >
                {item.icon}
                {item.label}
              </button>
            );
          })}
        </div>
      </nav>

      {/* Main Content */}
      <main className="mx-auto w-full max-w-6xl flex-1 space-y-5 px-5 py-5">
        <div>
          <h2 className="text-lg font-bold text-[#0b3c78]">{pageMeta[page].title}</h2>
          <p className="text-xs text-slate-500">{pageMeta[page].subtitle}</p>
        </div>

        {page === "overview" && (
          <div className="space-y-5">
            {/* Summary Strip */}
            <div className="grid grid-cols-2 gap-3 lg:grid-cols-4">
              {[
                { label: "Active Vectors", value: stats?.active_vectors ?? "—", sub: `Slots: ${stats?.total_slots ?? "—"} · Tombstones: ${stats?.tombstones ?? 0}` },
                { label: "Dimensions", value: stats?.dim ?? "—", sub: `Metric: ${stats?.metric ?? "—"}` },
                { label: "Memory Footprint", value: stats ? formatBytes(stats.memory_bytes) : "—", sub: stats?.mmap_backed ? "mmap-backed" : "in-memory" },
                { label: "Text Documents", value: stats?.text_docs ?? "—", sub: `HNSW: ${stats?.hnsw_enabled ? `L${stats.hnsw_max_level} (${stats.hnsw_active_nodes})` : "off"}` },
              ].map((card) => (
                <div key={card.label} className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-3.5 shadow-xs">
                  <div className="text-[11px] font-bold uppercase tracking-wide text-slate-500">{card.label}</div>
                  <div className="mt-1 font-mono text-2xl font-bold text-slate-900">{String(card.value)}</div>
                  <div className="mt-0.5 text-[11px] text-slate-500">{card.sub}</div>
                </div>
              ))}
            </div>

            {/* Section Card: Persistence & Cache */}
            <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
                  Persistence, Cache & Latency
                </h3>
                <div className="flex flex-wrap gap-1.5">
                  <button
                    onClick={() => handleAdmin("save")}
                    className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
                  >
                    <Save className="h-3.5 w-3.5" /> Save Snapshot
                  </button>
                  <button
                    onClick={() => handleAdmin("checkpoint")}
                    className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                  >
                    Checkpoint
                  </button>
                  <button
                    onClick={() => handleAdmin("compact")}
                    className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                  >
                    Compact
                  </button>
                  <button
                    onClick={() => handleAdmin("rebuild")}
                    className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                  >
                    Rebuild HNSW
                  </button>
                </div>
              </div>
              <div className="grid grid-cols-1 gap-4 p-4 md:grid-cols-2">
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
                    onChange={(e) => setCacheCap(Number(e.target.value))}
                    className="w-24 rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs"
                  />
                  <button onClick={() => handleApplyCache(false)} className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50">
                    Apply
                  </button>
                  <button onClick={() => handleApplyCache(true)} className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50">
                    Clear
                  </button>
                  <span className="ml-auto font-mono text-xs text-slate-500">
                    {stats?.cache_hits ?? 0} hits / {stats?.cache_misses ?? 0} misses
                  </span>
                </div>
                <div className="md:col-span-2 grid grid-cols-1 gap-3 sm:grid-cols-2 border-t border-slate-100 pt-3">
                  {(() => {
                    const hits = stats?.cache_hits ?? 0;
                    const misses = stats?.cache_misses ?? 0;
                    const hitPct = hits + misses > 0 ? Math.round((hits / (hits + misses)) * 100) : 0;
                    const active = stats?.active_vectors ?? 0;
                    const slots = stats?.total_slots ?? 0;
                    const slotPct = slots > 0 ? Math.min(100, Math.round((active / slots) * 100)) : 0;
                    return (
                      <>
                        <div>
                          <div className="mb-1 flex justify-between text-[11px] font-semibold text-slate-500">
                            <span>Cache Hit Rate</span>
                            <span className="font-mono">{hitPct}%</span>
                          </div>
                          <div className="h-2 w-full overflow-hidden rounded bg-slate-200">
                            <div className="h-full bg-[#0b3c78] transition-all" style={{ width: `${hitPct}%` }} />
                          </div>
                        </div>
                        <div>
                          <div className="mb-1 flex justify-between text-[11px] font-semibold text-slate-500">
                            <span>Slot Utilization ({active}/{slots})</span>
                            <span className="font-mono">{slotPct}%</span>
                          </div>
                          <div className="h-2 w-full overflow-hidden rounded bg-slate-200">
                            <div className="h-full bg-emerald-600 transition-all" style={{ width: `${slotPct}%` }} />
                          </div>
                        </div>
                      </>
                    );
                  })()}
                </div>
              </div>
            </section>

            {/* Section Card: GitHub Release Updates */}
            <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
                  GitHub Release Updates (SHA-256 Verified)
                </h3>
                <div className="flex gap-1.5">
                  <button
                    onClick={handleCheckUpdate}
                    className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                  >
                    ✓ Check Update
                  </button>
                  {updateInfo?.asset_name && (
                    <button
                      onClick={handleInstallUpdate}
                      className="rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]"
                    >
                      Install v{updateInfo.latest}
                    </button>
                  )}
                </div>
              </div>
              <div className="flex flex-wrap items-center gap-3 p-4">
                <div className="flex-1 min-w-[200px]">
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Release Tag</label>
                  <input
                    value={updateTag}
                    onChange={(e) => setUpdateTag(e.target.value)}
                    placeholder={`latest or v${health?.version || "1.27.0"}`}
                    className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                </div>
                <div className="flex-[2] min-w-[240px]">
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Status</label>
                  <div className="rounded border border-slate-200 bg-slate-50 px-3 py-1.5 font-mono text-xs text-slate-700">
                    {updateStatus}
                  </div>
                </div>
              </div>
            </section>

            {/* Section Card: Prometheus Metrics */}
            <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
                  Prometheus Metrics (`/metrics`)
                </h3>
                <input
                  value={metricsFilter}
                  onChange={(e) => setMetricsFilter(e.target.value)}
                  placeholder="Filter metric…"
                  className="w-48 rounded border border-slate-300 px-2.5 py-1 text-xs"
                />
              </div>
              <div className="p-4">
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
              </div>
            </section>
          </div>
        )}

        {page === "collections" && (
          <div className="space-y-4">
            <form onSubmit={handleCreateCollection} className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex items-center justify-between border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">Create New Collection</h3>
                <button type="submit" className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]">
                  <Plus className="h-3.5 w-3.5" /> Create Collection
                </button>
              </div>
              <div className="grid grid-cols-1 gap-3 p-4 sm:grid-cols-3">
                <div>
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Name</label>
                  <input
                    required
                    pattern="[A-Za-z0-9_-]{1,64}"
                    value={newColName}
                    onChange={(e) => setNewColName(e.target.value)}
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
                    onChange={(e) => setNewColDim(Number(e.target.value))}
                    className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                </div>
                <div>
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Metric</label>
                  <select
                    value={newColMetric}
                    onChange={(e) => setNewColMetric(e.target.value)}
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
                  onChange={(e) => setColFilter(e.target.value)}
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
                  {collections
                    .filter((c) => !colFilter.trim() || c.name.toLowerCase().includes(colFilter.trim().toLowerCase()))
                    .map((c) => (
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
                        <span className={`rounded border px-2 py-0.5 text-[10px] font-bold uppercase ${c.loaded !== false ? "border-emerald-300 bg-emerald-50 text-emerald-700" : "border-amber-300 bg-amber-50 text-amber-700"}`}>
                          {c.loaded !== false ? "loaded" : "unloaded"}
                        </span>
                      </td>
                      <td className="px-4 py-2.5 text-right">
                        <button
                          onClick={() => {
                            setCollection(c.name);
                            localStorage.setItem("nbase-collection", c.name);
                            navigate("vectors");
                          }}
                          className="mr-1.5 rounded border border-slate-300 bg-white px-2.5 py-1 text-xs font-semibold text-slate-700 hover:bg-slate-100"
                        >
                          Open
                        </button>
                        {!c.is_default && (
                          <button
                            onClick={() => handleDeleteCollection(c.name)}
                            className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50"
                            title="Delete collection"
                          >
                            <Trash2 className="h-3.5 w-3.5" />
                          </button>
                        )}
                      </td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          </div>
        )}

        {page === "vectors" && (
          <div className="space-y-4">
            <form onSubmit={handleAddVector} className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">Upsert Vector Record</h3>
                <div className="flex flex-wrap gap-1.5">
                  <button type="submit" className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]">
                    <Save className="h-3.5 w-3.5" /> Save Vector
                  </button>
                  <label className="inline-flex cursor-pointer items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50">
                    <Upload className="h-3.5 w-3.5" /> Import NDJSON
                    <input type="file" accept=".ndjson,.jsonl,.txt" onChange={handleImportFile} className="hidden" />
                  </label>
                  <button type="button" onClick={handleExport} className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50">
                    <Download className="h-3.5 w-3.5" /> Export
                  </button>
                </div>
              </div>
              <div className="grid grid-cols-1 gap-3 p-4 md:grid-cols-2">
                <div>
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">ID (uint64)</label>
                  <input value={vecIdInput} onChange={(e) => setVecIdInput(e.target.value)} className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" required />
                </div>
                <div>
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Text (optional, BM25)</label>
                  <input value={vecTextInput} onChange={(e) => setVecTextInput(e.target.value)} className="w-full rounded border border-slate-300 px-3 py-1.5 text-xs" />
                </div>
                <div>
                  <div className="mb-1 flex items-center justify-between">
                    <label className="text-[11px] font-bold uppercase text-slate-500">Vector JSON ({stats?.dim ?? "?"}d)</label>
                    <button
                      type="button"
                      onClick={() => setVecJsonInput(generateRandomVector(stats?.dim || 3))}
                      className="inline-flex items-center gap-1 text-[11px] font-semibold text-[#0b3c78] hover:underline"
                    >
                      <Shuffle className="h-3 w-3" /> Generate {stats?.dim || 3}d
                    </button>
                  </div>
                  <input value={vecJsonInput} onChange={(e) => setVecJsonInput(e.target.value)} className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" required />
                </div>
                <div>
                  <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Metadata JSON (optional)</label>
                  <input value={vecMetaInput} onChange={(e) => setVecMetaInput(e.target.value)} placeholder='{"category":"docs"}' className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" />
                </div>
              </div>
            </form>

            {importOpen && (
              <div className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs space-y-3">
                <div className="flex items-center justify-between">
                  <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">Import NDJSON into "{collection}"</h3>
                  <button onClick={() => setImportOpen(false)} className="text-slate-400 hover:text-slate-600">
                    <X className="h-4 w-4" />
                  </button>
                </div>
                <textarea
                  rows={5}
                  value={importText}
                  onChange={(e) => setImportText(e.target.value)}
                  placeholder='{"id":1,"vector":[0.1,0.2,0.3],"text":"hello","metadata":{"tag":"a"}}'
                  className="w-full rounded border border-slate-300 p-3 font-mono text-xs"
                />
                <button
                  disabled={importing}
                  onClick={handleImportSubmit}
                  className="rounded bg-[#0b3c78] px-4 py-1.5 text-xs font-semibold text-white hover:bg-[#093060] disabled:opacity-50"
                >
                  {importing ? "Importing…" : "Run Import"}
                </button>
              </div>
            )}

            <div className="flex flex-wrap items-center gap-2">
              <form onSubmit={handleLookupVector} className="flex items-center gap-1.5">
                <input
                  value={vecLookupId}
                  onChange={(e) => setVecLookupId(e.target.value)}
                  placeholder="Lookup by ID…"
                  className="w-40 rounded border border-slate-300 bg-white px-2.5 py-1.5 font-mono text-xs"
                />
                <button type="submit" className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold hover:bg-slate-50">
                  Find
                </button>
                {vecLookupId && (
                  <button
                    type="button"
                    onClick={() => {
                      setVecLookupId("");
                      loadVectors(0);
                    }}
                    className="text-xs text-slate-500 hover:underline"
                  >
                    Clear
                  </button>
                )}
              </form>
              {selectedIds.length > 0 && (
                <button
                  onClick={handleBulkDelete}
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
                      <input type="checkbox" checked={allSelected} onChange={toggleSelectAll} />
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
                              onChange={() => toggleSelectId(idStr)}
                            />
                          </td>
                          <td className="px-3 py-2 font-mono font-semibold">
                            <button
                              type="button"
                              onClick={() => setInspectVec(v)}
                              className="text-[#0b3c78] hover:underline"
                              title="Inspect full JSON"
                            >
                              {idStr}
                            </button>
                          </td>
                          <td className="max-w-xs truncate px-3 py-2 font-mono text-slate-500">
                            {v.vector ? `[${v.vector.slice(0, 5).map((x) => x.toFixed(3)).join(", ")}${v.vector.length > 5 ? ", …" : ""}]` : "—"}
                          </td>
                          <td className="max-w-xs truncate px-3 py-2 font-mono text-slate-600">
                            {v.metadata ? JSON.stringify(v.metadata) : "—"}
                          </td>
                          <td className="max-w-xs truncate px-3 py-2 text-slate-600">{v.text || "—"}</td>
                          <td className="px-3 py-2 text-right whitespace-nowrap">
                            <button onClick={() => handleEditVector(v)} className="mr-1 rounded border border-slate-300 bg-white p-1 text-slate-600 hover:bg-slate-100" title="Edit">
                              <Edit3 className="h-3.5 w-3.5" />
                            </button>
                            <button onClick={() => handleDeleteVector(v.id)} className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50" title="Delete">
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
                  <button disabled={vecOffset === 0} onClick={() => setVecOffset((o) => Math.max(0, o - 20))} className="rounded border border-slate-300 bg-white px-2.5 py-1 font-semibold disabled:opacity-40">
                    Prev
                  </button>
                  <button disabled={vecOffset + 20 >= vecTotal} onClick={() => setVecOffset((o) => o + 20)} className="rounded border border-slate-300 bg-white px-2.5 py-1 font-semibold disabled:opacity-40">
                    Next
                  </button>
                </div>
              </div>
            </div>
          </div>
        )}

        {page === "search" && (
          <div className="space-y-4">
            <form onSubmit={handleSearch} className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <div className="flex flex-wrap gap-1.5">
                  {(["vector", "text", "hybrid", "similar"] as const).map((m) => (
                    <button
                      type="button"
                      key={m}
                      onClick={() => setSearchMode(m)}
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
                <button type="submit" className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3.5 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]">
                  <Search className="h-3.5 w-3.5" /> Run Search
                </button>
              </div>
              <div className="space-y-3 p-4">
                {(searchMode === "vector" || searchMode === "hybrid") && (
                  <div className="flex gap-2">
                    <input value={searchVec} onChange={(e) => setSearchVec(e.target.value)} placeholder={`Query vector (${stats?.dim ?? "?"}d JSON)`} className="flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" required />
                    <button
                      type="button"
                      onClick={() => setSearchVec(generateRandomVector(stats?.dim || 3))}
                      className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                    >
                      <Shuffle className="h-3.5 w-3.5" /> Random
                    </button>
                  </div>
                )}
                {(searchMode === "text" || searchMode === "hybrid") && (
                  <input value={searchText} onChange={(e) => setSearchText(e.target.value)} placeholder="BM25 text query…" className="w-full rounded border border-slate-300 px-3 py-1.5 text-xs" required />
                )}
                {searchMode === "similar" && (
                  <input value={searchSimilarId} onChange={(e) => setSearchSimilarId(e.target.value)} placeholder="Reference vector ID (uint64)" className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" required />
                )}
                <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
                  <input
                    value={searchFilter}
                    onChange={(e) => setSearchFilter(e.target.value)}
                    placeholder='Filter JSON, e.g. {"tag":"docs"}'
                    className="md:col-span-2 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                  <input
                    type="number"
                    step="any"
                    value={searchMaxDist}
                    onChange={(e) => setSearchMaxDist(e.target.value)}
                    placeholder="maxDistance"
                    className="rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                  />
                  <div className="flex gap-2">
                    <input type="number" min={1} max={1000} value={searchK} onChange={(e) => setSearchK(Number(e.target.value))} title="Top K" className="w-full rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs" />
                    {searchMode === "hybrid" && (
                      <input type="number" step="0.1" min={0} max={1} value={searchAlpha} onChange={(e) => setSearchAlpha(Number(e.target.value))} title="Alpha" className="w-full rounded border border-slate-300 px-2.5 py-1.5 font-mono text-xs" />
                    )}
                  </div>
                </div>
              </div>
            </form>

            <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
              <div className="mb-3 flex items-center justify-between text-xs text-slate-500">
                <span className="font-bold uppercase">{searchResults.length} results</span>
                <div className="flex items-center gap-3">
                  {searchMs !== null && <span className="font-mono">{searchMs.toFixed(1)} ms</span>}
                  {searchResults.length > 0 && (
                    <button onClick={() => copyText("search-json", JSON.stringify(searchResults, null, 2))} className="inline-flex items-center gap-1 font-semibold hover:text-slate-800">
                      {copiedKey === "search-json" ? <Check className="h-3.5 w-3.5 text-emerald-600" /> : <Copy className="h-3.5 w-3.5" />} Copy JSON
                    </button>
                  )}
                </div>
              </div>
              <div className="space-y-2">
                {searchResults.map((r, i) => (
                  <div key={`${r.id}-${i}`} className="rounded border border-slate-200 bg-slate-50 p-3 text-xs">
                    <div className="flex items-center justify-between">
                      <span className="font-mono font-bold text-slate-800">#{String(r.id)}</span>
                      <span className="font-mono font-semibold text-[#0b3c78]">
                        {r.distance !== undefined ? `dist: ${r.distance.toFixed(5)}` : r.score !== undefined ? `score: ${r.score.toFixed(5)}` : ""}
                      </span>
                    </div>
                    {r.text && <p className="mt-1 text-slate-700">{r.text}</p>}
                    {r.metadata && <pre className="mt-1 overflow-x-auto font-mono text-[11px] text-slate-500">{JSON.stringify(r.metadata)}</pre>}
                  </div>
                ))}
              </div>
            </section>
          </div>
        )}

        {page === "api" && (
          <div className="space-y-4">
            <div className="flex flex-wrap gap-1.5">
              {API_PRESETS.map((p) => (
                <button
                  key={p.label}
                  type="button"
                  onClick={() => {
                    setReqMethod(p.method);
                    setReqPath(p.path);
                    setReqBody(p.body || "");
                  }}
                  className="rounded border border-slate-300 bg-white px-2.5 py-1 text-xs font-semibold text-slate-700 hover:border-[#0b3c78] hover:text-[#0b3c78]"
                >
                  <span className="mr-1 font-mono text-[10px] text-slate-400">{p.method}</span>
                  {p.label}
                </button>
              ))}
            </div>
            <form onSubmit={handleExplorerSend} className="space-y-3 rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
              <div className="flex flex-wrap gap-2">
                <select value={reqMethod} onChange={(e) => setReqMethod(e.target.value)} className="rounded border border-slate-300 px-3 py-1.5 text-xs font-bold">
                  {["GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"].map((m) => (
                    <option key={m}>{m}</option>
                  ))}
                </select>
                <input value={reqPath} onChange={(e) => setReqPath(e.target.value)} className="min-w-[200px] flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs" />
                <button type="submit" className="rounded bg-[#0b3c78] px-4 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]">
                  Send Request
                </button>
              </div>
              <label className="inline-flex items-center gap-2 text-xs text-slate-600">
                <input type="checkbox" checked={reqScopeCol} onChange={(e) => setReqScopeCol(e.target.checked)} />
                Scope `/api/*` and `/stats` to active collection (`{collection}`)
              </label>
              <textarea value={reqBody} onChange={(e) => setReqBody(e.target.value)} rows={4} placeholder='{"query":[0.1,0.2,0.3],"k":5}' className="w-full rounded border border-slate-300 p-3 font-mono text-xs" />
              <div className="flex items-center justify-between text-[11px] font-bold uppercase text-slate-500">
                <span>Response</span>
                <div className="flex items-center gap-3">
                  <span className="font-mono normal-case">{reqStatus}</span>
                  {reqOutput && (
                    <button type="button" onClick={() => copyText("api-resp", reqOutput)} className="inline-flex items-center gap-1 hover:text-slate-800">
                      {copiedKey === "api-resp" ? <Check className="h-3.5 w-3.5 text-emerald-600" /> : <Copy className="h-3.5 w-3.5" />} Copy
                    </button>
                  )}
                </div>
              </div>
              <pre className="max-h-96 overflow-auto rounded bg-slate-900 p-4 font-mono text-xs text-slate-100">
                {reqOutput || "Send a request to inspect live output."}
              </pre>
            </form>
          </div>
        )}

        {page === "settings" && (
          <div className="space-y-4">
            {/* Reference-inspired Token & Secret Card */}
            <form onSubmit={saveSettings} className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xs">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-slate-100 px-4 py-3">
                <h3 className="text-xs font-bold uppercase tracking-wide text-slate-800">
                  <KeyRound className="mr-1.5 inline h-3.5 w-3.5 text-[#0b3c78]" />
                  Token & Connection
                </h3>
                <button type="submit" className="inline-flex items-center gap-1 rounded bg-[#0b3c78] px-3 py-1.5 text-xs font-semibold text-white hover:bg-[#093060]">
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
                      onChange={(e) => setApiKey(e.target.value)}
                      placeholder="Leave empty if server authentication is disabled"
                      className="min-w-[220px] flex-1 rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                    />
                    <button
                      type="button"
                      onClick={() => setShowKey((s) => !s)}
                      className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                    >
                      {showKey ? <EyeOff className="h-3.5 w-3.5" /> : <Eye className="h-3.5 w-3.5" />}
                      {showKey ? "Hide" : "Show"}
                    </button>
                    <button
                      type="button"
                      onClick={() => setApiKey(generateToken())}
                      className="rounded border border-sky-200 bg-sky-50 px-3 py-1.5 text-xs font-semibold text-[#0b3c78] hover:bg-sky-100"
                    >
                      Generate
                    </button>
                    <button
                      type="button"
                      onClick={() => copyText("api-key", apiKey)}
                      disabled={!apiKey}
                      className="rounded border border-slate-300 bg-white px-3 py-1.5 text-xs font-semibold text-slate-700 hover:bg-slate-50 disabled:opacity-40"
                    >
                      {copiedKey === "api-key" ? "Copied" : "Copy"}
                    </button>
                  </div>
                </div>

                <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
                  <div className="md:col-span-2">
                    <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">NBASE_SERVER_URL</label>
                    <input
                      type="url"
                      value={baseUrl}
                      onChange={(e) => setBaseUrl(e.target.value)}
                      className="w-full rounded border border-slate-300 px-3 py-1.5 font-mono text-xs"
                      required
                    />
                  </div>
                  <div>
                    <label className="mb-1 block text-[11px] font-bold uppercase text-slate-500">Polling (ms / sec)</label>
                    <select
                      value={refreshSec}
                      onChange={(e) => setRefreshSec(Number(e.target.value))}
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

            {/* Instance Info Card */}
            <section className="rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white p-4 shadow-xs">
              <h3 className="mb-3 text-xs font-bold uppercase tracking-wide text-slate-800">Connected Instance Summary</h3>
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
          </div>
        )}
      </main>

      {/* Bottom Status Bar */}
      <footer className="border-t border-slate-200 bg-white px-5 py-2 text-[11px] text-slate-500">
        <div className="mx-auto flex max-w-6xl items-center justify-between gap-3">
          <span className="truncate font-mono">{statusMsg}</span>
          <span className="shrink-0 font-mono text-slate-400">
            nbase {health?.version ? `v${health.version}` : ""} · React 19 · Vite 8 · TW v4 · TS 7
          </span>
        </div>
      </footer>

      {inspectVec && (
        <div className="fixed inset-0 z-50 flex items-center justify-center bg-slate-900/50 p-4" onClick={() => setInspectVec(null)}>
          <div className="w-full max-w-2xl rounded border border-slate-200 border-l-4 border-l-[#0b3c78] bg-white shadow-xl" onClick={(e) => e.stopPropagation()}>
            <div className="flex items-center justify-between border-b border-slate-100 px-4 py-3">
              <h3 className="font-mono text-sm font-bold text-[#0b3c78]">Vector #{String(inspectVec.id)}</h3>
              <div className="flex items-center gap-1.5">
                <button
                  onClick={() => copyText("modal-vec", JSON.stringify(inspectVec, null, 2))}
                  className="inline-flex items-center gap-1 rounded border border-slate-300 bg-white px-2.5 py-1 text-xs font-semibold text-slate-700 hover:bg-slate-50"
                >
                  {copiedKey === "modal-vec" ? <Check className="h-3 w-3 text-emerald-600" /> : <Copy className="h-3 w-3" />}
                  Copy JSON
                </button>
                <button
                  onClick={() => {
                    setSearchMode("similar");
                    setSearchSimilarId(String(inspectVec.id));
                    setInspectVec(null);
                    navigate("search");
                  }}
                  className="rounded border border-sky-200 bg-sky-50 px-2.5 py-1 text-xs font-semibold text-[#0b3c78] hover:bg-sky-100"
                >
                  Find Similar
                </button>
                <button
                  onClick={() => {
                    handleEditVector(inspectVec);
                    setInspectVec(null);
                  }}
                  className="rounded bg-[#0b3c78] px-2.5 py-1 text-xs font-semibold text-white hover:bg-[#093060]"
                >
                  Edit
                </button>
                <button onClick={() => setInspectVec(null)} className="rounded p-1 text-slate-400 hover:bg-slate-100 hover:text-slate-700">
                  <X className="h-4 w-4" />
                </button>
              </div>
            </div>
            <pre className="max-h-[65vh] overflow-auto bg-slate-900 p-4 font-mono text-xs text-slate-100">
              {JSON.stringify(inspectVec, null, 2)}
            </pre>
          </div>
        </div>
      )}

      {toast && (
        <div
          className={`fixed bottom-10 right-5 z-50 rounded px-4 py-2 text-xs font-semibold text-white shadow-lg ${
            toast.kind === "err" ? "bg-rose-600" : "bg-[#0b3c78]"
          }`}
        >
          {toast.msg}
        </div>
      )}
    </div>
  );
}
