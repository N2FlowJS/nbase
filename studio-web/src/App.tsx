import React, { useCallback, useEffect, useState } from "react";
import {
  Activity,
  Check,
  Code2,
  Copy,
  Database,
  Download,
  Edit3,
  Layers,
  Menu,
  Moon,
  Plus,
  RefreshCw,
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
  { label: "Search", method: "POST", path: "/api/search", body: '{\n  "query": [0.1, 0.2, 0.3],\n  "k": 5,\n  "includeMetadata": true,\n  "includeText": true\n}' },
  { label: "Save", method: "POST", path: "/api/admin/save" },
  { label: "Check Update", method: "GET", path: "/api/admin/update?tag=latest" },
];

function generateRandomVector(dim: number): string {
  const safeDim = dim > 0 && dim <= 65536 ? dim : 3;
  const arr = Array.from({ length: safeDim }, () => Number((Math.random() * 2 - 1).toFixed(4)));
  const norm = Math.sqrt(arr.reduce((s, v) => s + v * v, 0)) || 1;
  return JSON.stringify(arr.map((v) => Number((v / norm).toFixed(4))));
}

const VALID_PAGES: Page[] = ["overview", "collections", "vectors", "search", "api", "settings"];

function pageFromHash(): Page {
  const h = window.location.hash.replace(/^#\/?/, "").toLowerCase();
  return (VALID_PAGES.includes(h as Page) ? h : "overview") as Page;
}

export default function App() {
  const [page, setPage] = useState<Page>(pageFromHash);
  const [dark, setDark] = useState<boolean>(() => localStorage.getItem("nbase-theme") === "dark");
  const [mobileNavOpen, setMobileNavOpen] = useState(false);
  const [baseUrl, setBaseUrl] = useState<string>(() => localStorage.getItem("nbase-url") || window.location.origin);
  const [apiKey, setApiKey] = useState<string>(() => sessionStorage.getItem("nbase-api-key") || "");
  const [collection, setCollection] = useState<string>(() => localStorage.getItem("nbase-collection") || "default");
  const [refreshSec, setRefreshSec] = useState<number>(() => Number(localStorage.getItem("nbase-refresh-sec") || "30"));

  const [connected, setConnected] = useState(false);
  const [connError, setConnError] = useState("");
  const [health, setHealth] = useState<HealthInfo | null>(null);
  const [stats, setStats] = useState<StatsInfo | null>(null);
  const [collections, setCollections] = useState<CollectionInfo[]>([]);
  const [metricsRaw, setMetricsRaw] = useState("");
  const [metricsFilter, setMetricsFilter] = useState("");
  const [toast, setToast] = useState<{ msg: string; kind: "ok" | "err" } | null>(null);
  const [copiedKey, setCopiedKey] = useState("");

  // Vectors state
  const [vectors, setVectors] = useState<VectorRecord[]>([]);
  const [vecTotal, setVecTotal] = useState(0);
  const [vecOffset, setVecOffset] = useState(0);
  const [selectedIds, setSelectedIds] = useState<string[]>([]);
  const [vecLookupId, setVecLookupId] = useState("");
  const [vecIdInput, setVecIdInput] = useState("1");
  const [vecJsonInput, setVecJsonInput] = useState("[0.1, 0.2, 0.3]");
  const [vecMetaInput, setVecMetaInput] = useState("");
  const [vecTextInput, setVecTextInput] = useState("");
  const [importOpen, setImportOpen] = useState(false);
  const [importText, setImportText] = useState("");
  const [importing, setImporting] = useState(false);

  // Collections create form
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
    setToast({ msg, kind });
    setTimeout(() => setToast((cur) => (cur?.msg === msg ? null : cur)), 3400);
  };

  const copyText = async (key: string, text: string) => {
    try {
      await navigator.clipboard.writeText(text);
      setCopiedKey(key);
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
    } catch (err) {
      setConnected(false);
      setConnError(err instanceof Error ? err.message : "Connection failed");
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
    setMobileNavOpen(false);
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
    showToast(`Loaded vector #${v.id} into form`);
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
      setUpdateStatus(
        info.update_available
          ? `Update available: v${info.current} → v${info.latest} (${info.asset_name})`
          : `Current v${info.current} · Release v${info.latest} (${info.asset_name || "no asset"})`
      );
    } catch (err) {
      setUpdateInfo(null);
      setUpdateStatus(err instanceof Error ? err.message : "Update check failed");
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
      setReqStatus(`OK · ${(performance.now() - t0).toFixed(1)} ms`);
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
    showToast("Connection settings saved");
    loadAll();
  };

  const navItems: Array<{ id: Page; label: string; icon: React.ReactNode }> = [
    { id: "overview", label: "Overview", icon: <Activity className="h-4 w-4" /> },
    { id: "collections", label: "Collections", icon: <Layers className="h-4 w-4" /> },
    { id: "vectors", label: "Vectors", icon: <Database className="h-4 w-4" /> },
    { id: "search", label: "Search", icon: <Search className="h-4 w-4" /> },
    { id: "api", label: "API Explorer", icon: <Code2 className="h-4 w-4" /> },
    { id: "settings", label: "Settings", icon: <Settings className="h-4 w-4" /> },
  ];

  const metricsList = parseMetrics(metricsRaw).filter((m) =>
    !metricsFilter.trim() || m.name.toLowerCase().includes(metricsFilter.trim().toLowerCase())
  );

  const allSelected = vectors.length > 0 && vectors.every((v) => selectedIds.includes(String(v.id)));
  const toggleSelectAll = () => {
    setSelectedIds(allSelected ? [] : vectors.map((v) => String(v.id)));
  };
  const toggleSelectId = (id: string) => {
    setSelectedIds((cur) => (cur.includes(id) ? cur.filter((x) => x !== id) : [...cur, id]));
  };

  const sidebarContent = (
    <>
      <div className="mb-5 flex items-center justify-between px-1">
        <div className="flex items-center gap-2.5">
          <img src="./logo.svg" alt="nbase" className="h-8 w-8 rounded-lg" />
          <div className="font-bold tracking-tight text-slate-900">
            nbase <span className="font-normal text-slate-400">studio</span>
          </div>
        </div>
        <button
          className="rounded p-1 text-slate-400 hover:bg-slate-100 md:hidden"
          onClick={() => setMobileNavOpen(false)}
          aria-label="Close navigation"
        >
          <X className="h-4 w-4" />
        </button>
      </div>

      <label className="mb-1 px-1 text-[11px] font-semibold uppercase tracking-wider text-slate-400">
        Collection
      </label>
      <select
        value={collection}
        onChange={(e) => {
          setCollection(e.target.value);
          localStorage.setItem("nbase-collection", e.target.value);
          setVecOffset(0);
        }}
        className="mb-5 w-full rounded-lg border border-slate-200 bg-slate-50 px-2.5 py-2 text-sm font-medium focus:border-brand-500 focus:outline-none"
      >
        {(collections.length ? collections : [{ name: "default", dim: stats?.dim || 0 }]).map((c) => (
          <option key={c.name} value={c.name}>
            {c.name} {c.dim ? `(${c.dim}d)` : ""}
          </option>
        ))}
      </select>

      <nav className="flex flex-1 flex-col gap-1">
        {navItems.map((item) => (
          <button
            key={item.id}
            onClick={() => navigate(item.id)}
            className={`flex items-center gap-2.5 rounded-lg px-3 py-2 text-sm font-medium transition ${
              page === item.id
                ? "bg-brand-50 text-brand-600"
                : "text-slate-600 hover:bg-slate-100 hover:text-slate-900"
            }`}
          >
            {item.icon}
            <span>{item.label}</span>
            {item.id === "vectors" && stats && (
              <span className="ml-auto rounded-full bg-slate-100 px-2 py-0.5 text-xs text-slate-500">
                {stats.active_vectors}
              </span>
            )}
            {item.id === "collections" && collections.length > 0 && (
              <span className="ml-auto rounded-full bg-slate-100 px-2 py-0.5 text-xs text-slate-500">
                {collections.length}
              </span>
            )}
          </button>
        ))}
      </nav>

      <div className="mt-4 border-t border-slate-100 pt-3 text-xs text-slate-400">
        {health ? `v${health.version} · ${health.simd}` : "Disconnected"}
      </div>
    </>
  );

  return (
    <div className="flex min-h-screen bg-slate-50 text-slate-900">
      {/* Desktop Sidebar */}
      <aside className="hidden w-60 shrink-0 flex-col border-r border-slate-200 bg-white p-4 md:flex">
        {sidebarContent}
      </aside>

      {/* Mobile Drawer */}
      {mobileNavOpen && (
        <div className="fixed inset-0 z-40 flex md:hidden">
          <div className="fixed inset-0 bg-slate-900/40" onClick={() => setMobileNavOpen(false)} />
          <aside className="relative z-50 flex w-64 flex-col bg-white p-4 shadow-xl">
            {sidebarContent}
          </aside>
        </div>
      )}

      {/* Main Content */}
      <main className="flex flex-1 flex-col overflow-x-hidden">
        <header className="flex items-center justify-between border-b border-slate-200 bg-white px-4 py-3.5 sm:px-6">
          <div className="flex items-center gap-2 text-sm">
            <button
              className="rounded-lg border border-slate-200 p-1.5 text-slate-600 md:hidden"
              onClick={() => setMobileNavOpen(true)}
              aria-label="Open navigation"
            >
              <Menu className="h-4 w-4" />
            </button>
            <span className="text-slate-400">{collection}</span>
            <span className="text-slate-300">/</span>
            <span className="font-semibold capitalize text-slate-800">{page}</span>
          </div>
          <div className="flex items-center gap-3">
            <span
              className={`flex items-center gap-1.5 rounded-full px-2.5 py-1 text-xs font-medium ${
                connected ? "bg-emerald-50 text-emerald-700" : "bg-rose-50 text-rose-700"
              }`}
            >
              <span className={`h-2 w-2 rounded-full ${connected ? "bg-emerald-500" : "bg-rose-500"}`} />
              {connected ? "Connected" : connError || "Disconnected"}
            </span>
            <button
              onClick={() => setDark((d) => !d)}
              className="rounded-lg border border-slate-200 p-1.5 text-slate-600 hover:bg-slate-50"
              title={dark ? "Switch to light mode" : "Switch to dark mode"}
              aria-label="Toggle theme"
            >
              {dark ? <Sun className="h-4 w-4" /> : <Moon className="h-4 w-4" />}
            </button>
            <button
              onClick={() => {
                loadAll();
                if (page === "vectors") loadVectors(vecOffset);
              }}
              className="rounded-lg border border-slate-200 p-1.5 text-slate-600 hover:bg-slate-50"
              title="Refresh"
            >
              <RefreshCw className="h-4 w-4" />
            </button>
          </div>
        </header>

        <div className="mx-auto w-full max-w-6xl space-y-6 p-4 sm:p-6">
          {page === "overview" && (
            <>
              <div className="grid grid-cols-1 gap-4 sm:grid-cols-2 lg:grid-cols-4">
                {[
                  { label: "Active Vectors", value: stats?.active_vectors ?? "—", sub: `Slots: ${stats?.total_slots ?? "—"} · Tombstones: ${stats?.tombstones ?? 0}` },
                  { label: "Dimensions", value: stats?.dim ?? "—", sub: `Metric: ${stats?.metric ?? "—"}` },
                  { label: "Memory Footprint", value: stats ? formatBytes(stats.memory_bytes) : "—", sub: stats?.mmap_backed ? "mmap-backed" : "in-memory" },
                  { label: "Text Documents", value: stats?.text_docs ?? "—", sub: `HNSW: ${stats?.hnsw_enabled ? `L${stats.hnsw_max_level} (${stats.hnsw_active_nodes})` : "off"}` },
                ].map((card) => (
                  <div key={card.label} className="rounded-xl border border-slate-200 bg-white p-4 shadow-sm">
                    <div className="text-xs font-medium uppercase tracking-wide text-slate-400">{card.label}</div>
                    <div className="mt-2 text-2xl font-bold text-slate-900">{String(card.value)}</div>
                    <div className="mt-1 text-xs text-slate-500">{card.sub}</div>
                  </div>
                ))}
              </div>

              <div className="grid grid-cols-1 gap-4 lg:grid-cols-2">
                <div className="rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                  <h2 className="mb-3 text-sm font-semibold text-slate-900">Latency & Cache (Live)</h2>
                  <div className="grid grid-cols-3 gap-3 text-center">
                    <div className="rounded-lg bg-slate-50 p-3">
                      <div className="text-xs text-slate-400">p50</div>
                      <div className="font-mono text-sm font-semibold">{formatMicros(stats?.search_p50_us)}</div>
                    </div>
                    <div className="rounded-lg bg-slate-50 p-3">
                      <div className="text-xs text-slate-400">p95</div>
                      <div className="font-mono text-sm font-semibold">{formatMicros(stats?.search_p95_us)}</div>
                    </div>
                    <div className="rounded-lg bg-slate-50 p-3">
                      <div className="text-xs text-slate-400">p99</div>
                      <div className="font-mono text-sm font-semibold">{formatMicros(stats?.search_p99_us)}</div>
                    </div>
                  </div>
                  <div className="mt-4 flex flex-wrap items-center gap-2 text-xs text-slate-600">
                    <input
                      type="number"
                      min={0}
                      value={cacheCap}
                      onChange={(e) => setCacheCap(Number(e.target.value))}
                      className="w-24 rounded-lg border border-slate-200 px-2.5 py-1.5 text-sm"
                    />
                    <button onClick={() => handleApplyCache(false)} className="rounded-lg border border-slate-200 px-3 py-1.5 font-medium hover:bg-slate-50">
                      Set cache
                    </button>
                    <button onClick={() => handleApplyCache(true)} className="rounded-lg border border-slate-200 px-3 py-1.5 font-medium hover:bg-slate-50">
                      Clear
                    </button>
                    <span className="ml-auto font-mono">
                      {stats?.cache_hits ?? 0} hits / {stats?.cache_misses ?? 0} misses
                    </span>
                  </div>
                </div>

                <div className="rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                  <h2 className="mb-3 text-sm font-semibold text-slate-900">Administration & GitHub Updates</h2>
                  <div className="mb-4 grid grid-cols-2 gap-2 sm:grid-cols-4">
                    {(["save", "checkpoint", "compact", "rebuild"] as const).map((act) => (
                      <button
                        key={act}
                        onClick={() => handleAdmin(act)}
                        className="rounded-lg border border-slate-200 bg-slate-50 px-3 py-2 text-xs font-semibold capitalize text-slate-700 hover:bg-slate-100"
                      >
                        {act}
                      </button>
                    ))}
                  </div>
                  <div className="flex flex-wrap items-center gap-2">
                    <input
                      value={updateTag}
                      onChange={(e) => setUpdateTag(e.target.value)}
                      placeholder={`latest or v${health?.version || "1.27.0"}`}
                      className="w-40 rounded-lg border border-slate-200 px-2.5 py-1.5 text-sm"
                    />
                    <button onClick={handleCheckUpdate} className="rounded-lg border border-slate-200 px-3 py-1.5 text-xs font-medium hover:bg-slate-50">
                      Check update
                    </button>
                    {updateInfo?.asset_name && (
                      <button onClick={handleInstallUpdate} className="rounded-lg bg-brand-500 px-3 py-1.5 text-xs font-medium text-white hover:bg-brand-600">
                        Install v{updateInfo.latest}
                      </button>
                    )}
                  </div>
                  <div className="mt-2 text-xs text-slate-500">{updateStatus}</div>
                </div>
              </div>

              <div className="rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
                  <h2 className="text-sm font-semibold text-slate-900">Prometheus Metrics (`/metrics`)</h2>
                  <input
                    value={metricsFilter}
                    onChange={(e) => setMetricsFilter(e.target.value)}
                    placeholder="Filter metric…"
                    className="w-48 rounded-lg border border-slate-200 px-2.5 py-1 text-xs"
                  />
                </div>
                {metricsList.length === 0 ? (
                  <p className="text-xs text-slate-400">No metrics matched.</p>
                ) : (
                  <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-3 lg:grid-cols-4">
                    {metricsList.slice(0, 24).map((m) => (
                      <div key={m.name} className="rounded-lg border border-slate-100 bg-slate-50 px-3.5 py-2.5">
                        <div className="truncate font-mono text-[11px] text-slate-500" title={m.name}>
                          {m.name}
                        </div>
                        <div className="mt-0.5 font-mono text-sm font-semibold text-slate-800">{m.value}</div>
                      </div>
                    ))}
                  </div>
                )}
              </div>
            </>
          )}

          {page === "collections" && (
            <div className="space-y-4">
              <form onSubmit={handleCreateCollection} className="flex flex-wrap items-end gap-3 rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Name</label>
                  <input
                    required
                    pattern="[A-Za-z0-9_-]{1,64}"
                    value={newColName}
                    onChange={(e) => setNewColName(e.target.value)}
                    placeholder="e.g. qwen3"
                    className="rounded-lg border border-slate-200 px-3 py-2 text-sm"
                  />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Dimension</label>
                  <input
                    required
                    type="number"
                    min={1}
                    max={65536}
                    value={newColDim}
                    onChange={(e) => setNewColDim(Number(e.target.value))}
                    className="w-28 rounded-lg border border-slate-200 px-3 py-2 text-sm"
                  />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Metric</label>
                  <select
                    value={newColMetric}
                    onChange={(e) => setNewColMetric(e.target.value)}
                    className="rounded-lg border border-slate-200 px-3 py-2 text-sm"
                  >
                    {METRICS.map((m) => (
                      <option key={m} value={m}>
                        {m}
                      </option>
                    ))}
                  </select>
                </div>
                <button type="submit" className="inline-flex items-center gap-1.5 rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600">
                  <Plus className="h-4 w-4" /> Create collection
                </button>
              </form>

              <div className="overflow-x-auto rounded-xl border border-slate-200 bg-white shadow-sm">
                <table className="w-full text-left text-sm">
                  <thead className="border-b border-slate-200 bg-slate-50 text-xs uppercase text-slate-500">
                    <tr>
                      <th className="px-4 py-3">Name</th>
                      <th className="px-4 py-3">Dim</th>
                      <th className="px-4 py-3">Metric</th>
                      <th className="px-4 py-3">Vectors</th>
                      <th className="px-4 py-3">Memory</th>
                      <th className="px-4 py-3">State</th>
                      <th className="px-4 py-3 text-right">Actions</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-slate-100">
                    {collections.map((c) => (
                      <tr key={c.name} className="hover:bg-slate-50">
                        <td className="px-4 py-3 font-medium">
                          {c.name}
                          {c.is_default && (
                            <span className="ml-2 rounded bg-slate-100 px-1.5 py-0.5 text-[10px] uppercase text-slate-500">
                              default
                            </span>
                          )}
                        </td>
                        <td className="px-4 py-3 font-mono">{c.dim}</td>
                        <td className="px-4 py-3">{c.metric}</td>
                        <td className="px-4 py-3 font-mono">{c.count}</td>
                        <td className="px-4 py-3 font-mono">{formatBytes(c.memory_bytes)}</td>
                        <td className="px-4 py-3">
                          <span className={`rounded-full px-2 py-0.5 text-xs ${c.loaded !== false ? "bg-emerald-50 text-emerald-700" : "bg-amber-50 text-amber-700"}`}>
                            {c.loaded !== false ? "loaded" : "unloaded"}
                          </span>
                        </td>
                        <td className="px-4 py-3 text-right">
                          <button
                            onClick={() => {
                              setCollection(c.name);
                              localStorage.setItem("nbase-collection", c.name);
                              setPage("vectors");
                              window.location.hash = "vectors";
                            }}
                            className="mr-2 rounded border border-slate-200 px-2.5 py-1 text-xs font-medium hover:bg-slate-100"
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
              <form onSubmit={handleAddVector} className="grid grid-cols-1 gap-3 rounded-xl border border-slate-200 bg-white p-5 shadow-sm md:grid-cols-2">
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">ID (uint64)</label>
                  <input value={vecIdInput} onChange={(e) => setVecIdInput(e.target.value)} className="w-full rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" required />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Text (optional, BM25)</label>
                  <input value={vecTextInput} onChange={(e) => setVecTextInput(e.target.value)} className="w-full rounded-lg border border-slate-200 px-3 py-2 text-sm" />
                </div>
                <div>
                  <div className="mb-1 flex items-center justify-between">
                    <label className="text-xs font-medium text-slate-500">Vector JSON ({stats?.dim ?? "?"}d)</label>
                    <button
                      type="button"
                      onClick={() => setVecJsonInput(generateRandomVector(stats?.dim || 3))}
                      className="inline-flex items-center gap-1 text-[11px] font-medium text-brand-600 hover:underline"
                    >
                      <Shuffle className="h-3 w-3" /> Random {stats?.dim || 3}d
                    </button>
                  </div>
                  <input value={vecJsonInput} onChange={(e) => setVecJsonInput(e.target.value)} className="w-full rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" required />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Metadata JSON (optional)</label>
                  <input value={vecMetaInput} onChange={(e) => setVecMetaInput(e.target.value)} placeholder='{"category":"docs"}' className="w-full rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" />
                </div>
                <div className="flex flex-wrap items-center gap-2 md:col-span-2">
                  <button type="submit" className="inline-flex items-center gap-1.5 rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600">
                    <Upload className="h-4 w-4" /> Upsert vector
                  </button>
                  <label className="inline-flex cursor-pointer items-center gap-1.5 rounded-lg border border-slate-200 px-4 py-2 text-sm font-medium hover:bg-slate-50">
                    <Upload className="h-4 w-4" /> Import NDJSON
                    <input type="file" accept=".ndjson,.jsonl,.txt" onChange={handleImportFile} className="hidden" />
                  </label>
                  <button type="button" onClick={handleExport} className="inline-flex items-center gap-1.5 rounded-lg border border-slate-200 px-4 py-2 text-sm font-medium hover:bg-slate-50">
                    <Download className="h-4 w-4" /> Export NDJSON
                  </button>
                </div>
              </form>

              {importOpen && (
                <div className="space-y-3 rounded-xl border border-brand-500/30 bg-white p-5 shadow-sm">
                  <div className="flex items-center justify-between">
                    <h3 className="text-sm font-semibold text-slate-900">Import NDJSON into "{collection}"</h3>
                    <button onClick={() => setImportOpen(false)} className="text-slate-400 hover:text-slate-600">
                      <X className="h-4 w-4" />
                    </button>
                  </div>
                  <textarea
                    rows={5}
                    value={importText}
                    onChange={(e) => setImportText(e.target.value)}
                    placeholder='{"id":1,"vector":[0.1,0.2,0.3],"text":"hello","metadata":{"tag":"a"}}'
                    className="w-full rounded-lg border border-slate-200 p-3 font-mono text-xs"
                  />
                  <button
                    disabled={importing}
                    onClick={handleImportSubmit}
                    className="rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600 disabled:opacity-50"
                  >
                    {importing ? "Importing…" : "Run Import"}
                  </button>
                </div>
              )}

              <div className="flex flex-wrap items-center gap-2">
                <form onSubmit={handleLookupVector} className="flex items-center gap-2">
                  <input
                    value={vecLookupId}
                    onChange={(e) => setVecLookupId(e.target.value)}
                    placeholder="Lookup by ID…"
                    className="w-40 rounded-lg border border-slate-200 bg-white px-3 py-1.5 font-mono text-xs"
                  />
                  <button type="submit" className="rounded-lg border border-slate-200 bg-white px-3 py-1.5 text-xs font-medium hover:bg-slate-50">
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
                    className="ml-auto inline-flex items-center gap-1.5 rounded-lg border border-rose-200 bg-rose-50 px-3 py-1.5 text-xs font-semibold text-rose-700 hover:bg-rose-100"
                  >
                    <Trash2 className="h-3.5 w-3.5" /> Delete {selectedIds.length} selected
                  </button>
                )}
              </div>

              <div className="overflow-x-auto rounded-xl border border-slate-200 bg-white shadow-sm">
                <table className="w-full text-left text-sm">
                  <thead className="border-b border-slate-200 bg-slate-50 text-xs uppercase text-slate-500">
                    <tr>
                      <th className="w-10 px-4 py-3">
                        <input type="checkbox" checked={allSelected} onChange={toggleSelectAll} />
                      </th>
                      <th className="px-4 py-3">ID</th>
                      <th className="px-4 py-3">Vector preview</th>
                      <th className="px-4 py-3">Metadata</th>
                      <th className="px-4 py-3">Text</th>
                      <th className="px-4 py-3 text-right">Actions</th>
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
                            <td className="px-4 py-3">
                              <input
                                type="checkbox"
                                checked={selectedIds.includes(idStr)}
                                onChange={() => toggleSelectId(idStr)}
                              />
                            </td>
                            <td className="px-4 py-3 font-mono font-medium">{idStr}</td>
                            <td className="max-w-xs truncate px-4 py-3 font-mono text-xs text-slate-500">
                              {v.vector ? `[${v.vector.slice(0, 5).map((x) => x.toFixed(3)).join(", ")}${v.vector.length > 5 ? ", …" : ""}]` : "—"}
                            </td>
                            <td className="max-w-xs truncate px-4 py-3 font-mono text-xs text-slate-600">
                              {v.metadata ? JSON.stringify(v.metadata) : "—"}
                            </td>
                            <td className="max-w-xs truncate px-4 py-3 text-xs text-slate-600">{v.text || "—"}</td>
                            <td className="px-4 py-3 text-right whitespace-nowrap">
                              <button
                                onClick={() => handleEditVector(v)}
                                className="mr-1.5 rounded border border-slate-200 p-1 text-slate-600 hover:bg-slate-100"
                                title="Load into upsert form"
                              >
                                <Edit3 className="h-3.5 w-3.5" />
                              </button>
                              <button
                                onClick={() => handleDeleteVector(v.id)}
                                className="rounded border border-rose-200 p-1 text-rose-600 hover:bg-rose-50"
                                title="Delete vector"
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
                <div className="flex items-center justify-between border-t border-slate-100 px-4 py-2.5 text-xs text-slate-500">
                  <span>
                    Showing {vectors.length} of {vecTotal}
                  </span>
                  <div className="flex gap-2">
                    <button disabled={vecOffset === 0} onClick={() => setVecOffset((o) => Math.max(0, o - 20))} className="rounded border border-slate-200 px-2.5 py-1 disabled:opacity-40">
                      Prev
                    </button>
                    <button disabled={vecOffset + 20 >= vecTotal} onClick={() => setVecOffset((o) => o + 20)} className="rounded border border-slate-200 px-2.5 py-1 disabled:opacity-40">
                      Next
                    </button>
                  </div>
                </div>
              </div>
            </div>
          )}

          {page === "search" && (
            <div className="space-y-4">
              <form onSubmit={handleSearch} className="space-y-3 rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <div className="flex flex-wrap items-center gap-2">
                  {(["vector", "text", "hybrid", "similar"] as const).map((m) => (
                    <button
                      type="button"
                      key={m}
                      onClick={() => setSearchMode(m)}
                      className={`rounded-lg px-3 py-1.5 text-xs font-semibold capitalize ${
                        searchMode === m ? "bg-brand-500 text-white" : "border border-slate-200 text-slate-600 hover:bg-slate-50"
                      }`}
                    >
                      {m === "similar" ? "Similar by ID" : m}
                    </button>
                  ))}
                  {(searchMode === "vector" || searchMode === "hybrid") && (
                    <button
                      type="button"
                      onClick={() => setSearchVec(generateRandomVector(stats?.dim || 3))}
                      className="ml-auto inline-flex items-center gap-1 rounded-lg border border-slate-200 px-2.5 py-1 text-xs font-medium text-brand-600 hover:bg-slate-50"
                    >
                      <Shuffle className="h-3.5 w-3.5" /> Random {stats?.dim || 3}d
                    </button>
                  )}
                </div>
                {(searchMode === "vector" || searchMode === "hybrid") && (
                  <input value={searchVec} onChange={(e) => setSearchVec(e.target.value)} placeholder={`Query vector (${stats?.dim ?? "?"}d JSON)`} className="w-full rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" required />
                )}
                {(searchMode === "text" || searchMode === "hybrid") && (
                  <input value={searchText} onChange={(e) => setSearchText(e.target.value)} placeholder="BM25 text query…" className="w-full rounded-lg border border-slate-200 px-3 py-2 text-sm" required />
                )}
                {searchMode === "similar" && (
                  <input value={searchSimilarId} onChange={(e) => setSearchSimilarId(e.target.value)} placeholder="Reference vector ID (uint64)" className="w-full rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" required />
                )}
                <div className="grid grid-cols-1 gap-3 md:grid-cols-2">
                  <input
                    value={searchFilter}
                    onChange={(e) => setSearchFilter(e.target.value)}
                    placeholder='Optional metadata filter JSON, e.g. {"tag":"docs"}'
                    className="rounded-lg border border-slate-200 px-3 py-2 font-mono text-xs"
                  />
                  <input
                    type="number"
                    step="any"
                    value={searchMaxDist}
                    onChange={(e) => setSearchMaxDist(e.target.value)}
                    placeholder="Optional maxDistance threshold"
                    className="rounded-lg border border-slate-200 px-3 py-2 font-mono text-xs"
                  />
                </div>
                <div className="flex flex-wrap items-center gap-3">
                  <label className="text-xs text-slate-500">
                    Top K:{" "}
                    <input type="number" min={1} max={1000} value={searchK} onChange={(e) => setSearchK(Number(e.target.value))} className="ml-1 w-20 rounded border border-slate-200 px-2 py-1 text-sm" />
                  </label>
                  {searchMode === "hybrid" && (
                    <label className="text-xs text-slate-500">
                      Alpha:{" "}
                      <input type="number" step="0.1" min={0} max={1} value={searchAlpha} onChange={(e) => setSearchAlpha(Number(e.target.value))} className="ml-1 w-20 rounded border border-slate-200 px-2 py-1 text-sm" />
                    </label>
                  )}
                  <button type="submit" className="ml-auto inline-flex items-center gap-1.5 rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600">
                    <Search className="h-4 w-4" /> Run search
                  </button>
                </div>
              </form>

              <div className="rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <div className="mb-3 flex items-center justify-between text-xs text-slate-500">
                  <span>{searchResults.length} results</span>
                  <div className="flex items-center gap-3">
                    {searchMs !== null && <span>{searchMs.toFixed(1)} ms</span>}
                    {searchResults.length > 0 && (
                      <button
                        onClick={() => copyText("search-json", JSON.stringify(searchResults, null, 2))}
                        className="inline-flex items-center gap-1 text-slate-500 hover:text-slate-800"
                      >
                        {copiedKey === "search-json" ? <Check className="h-3.5 w-3.5 text-emerald-600" /> : <Copy className="h-3.5 w-3.5" />}
                        Copy JSON
                      </button>
                    )}
                  </div>
                </div>
                <div className="space-y-2">
                  {searchResults.map((r, i) => (
                    <div key={`${r.id}-${i}`} className="rounded-lg border border-slate-100 bg-slate-50 p-3 text-sm">
                      <div className="flex items-center justify-between">
                        <span className="font-mono font-semibold">#{String(r.id)}</span>
                        <span className="font-mono text-xs text-brand-600">
                          {r.distance !== undefined ? `dist: ${r.distance.toFixed(5)}` : r.score !== undefined ? `score: ${r.score.toFixed(5)}` : ""}
                        </span>
                      </div>
                      {r.text && <p className="mt-1 text-xs text-slate-700">{r.text}</p>}
                      {r.metadata && <pre className="mt-1 overflow-x-auto font-mono text-[11px] text-slate-500">{JSON.stringify(r.metadata)}</pre>}
                    </div>
                  ))}
                </div>
              </div>
            </div>
          )}

          {page === "api" && (
            <div className="space-y-4">
              <div className="flex flex-wrap gap-2">
                {API_PRESETS.map((p) => (
                  <button
                    key={p.label}
                    type="button"
                    onClick={() => {
                      setReqMethod(p.method);
                      setReqPath(p.path);
                      setReqBody(p.body || "");
                    }}
                    className="rounded-lg border border-slate-200 bg-white px-2.5 py-1 text-xs font-medium text-slate-600 hover:border-brand-500 hover:text-brand-600"
                  >
                    <span className="mr-1 font-mono text-[10px] text-slate-400">{p.method}</span>
                    {p.label}
                  </button>
                ))}
              </div>
              <form onSubmit={handleExplorerSend} className="space-y-3 rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <div className="flex flex-wrap gap-2">
                  <select value={reqMethod} onChange={(e) => setReqMethod(e.target.value)} className="rounded-lg border border-slate-200 px-3 py-2 text-sm font-semibold">
                    {["GET", "HEAD", "POST", "PUT", "PATCH", "DELETE"].map((m) => (
                      <option key={m}>{m}</option>
                    ))}
                  </select>
                  <input value={reqPath} onChange={(e) => setReqPath(e.target.value)} className="min-w-[200px] flex-1 rounded-lg border border-slate-200 px-3 py-2 font-mono text-sm" />
                  <button type="submit" className="rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600">
                    Send
                  </button>
                </div>
                <label className="inline-flex items-center gap-2 text-xs text-slate-500">
                  <input type="checkbox" checked={reqScopeCol} onChange={(e) => setReqScopeCol(e.target.checked)} />
                  Scope `/api/*` and `/stats` to active collection (`{collection}`)
                </label>
                <textarea value={reqBody} onChange={(e) => setReqBody(e.target.value)} rows={4} placeholder='{"query":[0.1,0.2,0.3],"k":5}' className="w-full rounded-lg border border-slate-200 p-3 font-mono text-xs" />
                <div className="flex items-center justify-between text-xs text-slate-400">
                  <span>Response</span>
                  <div className="flex items-center gap-3">
                    <span>{reqStatus}</span>
                    {reqOutput && (
                      <button
                        type="button"
                        onClick={() => copyText("api-resp", reqOutput)}
                        className="inline-flex items-center gap-1 hover:text-slate-700"
                      >
                        {copiedKey === "api-resp" ? <Check className="h-3.5 w-3.5 text-emerald-600" /> : <Copy className="h-3.5 w-3.5" />}
                        Copy
                      </button>
                    )}
                  </div>
                </div>
                <pre className="max-h-96 overflow-auto rounded-lg bg-slate-900 p-4 font-mono text-xs text-slate-100">
                  {reqOutput || "Send a request to inspect live output."}
                </pre>
              </form>
            </div>
          )}

          {page === "settings" && (
            <div className="grid grid-cols-1 gap-4 lg:grid-cols-2">
              <form onSubmit={saveSettings} className="space-y-4 rounded-xl border border-slate-200 bg-white p-5 shadow-sm">
                <h2 className="text-sm font-semibold text-slate-900">Connection & Polling</h2>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Server URL</label>
                  <input type="url" value={baseUrl} onChange={(e) => setBaseUrl(e.target.value)} className="w-full rounded-lg border border-slate-200 px-3 py-2 text-sm" required />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Bearer API Key (optional, session only)</label>
                  <input type="password" value={apiKey} onChange={(e) => setApiKey(e.target.value)} className="w-full rounded-lg border border-slate-200 px-3 py-2 text-sm" />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-medium text-slate-500">Auto-refresh interval</label>
                  <select
                    value={refreshSec}
                    onChange={(e) => setRefreshSec(Number(e.target.value))}
                    className="w-full rounded-lg border border-slate-200 px-3 py-2 text-sm"
                  >
                    <option value={0}>Manual only (Off)</option>
                    <option value={5}>Every 5 seconds</option>
                    <option value={15}>Every 15 seconds</option>
                    <option value={30}>Every 30 seconds</option>
                    <option value={60}>Every 60 seconds</option>
                  </select>
                </div>
                <button type="submit" className="rounded-lg bg-brand-500 px-4 py-2 text-sm font-medium text-white hover:bg-brand-600">
                  Save & Reconnect
                </button>
              </form>

              <div className="space-y-3 rounded-xl border border-slate-200 bg-white p-5 shadow-sm text-sm">
                <h2 className="text-sm font-semibold text-slate-900">Connected Instance</h2>
                <dl className="grid grid-cols-2 gap-y-2 text-xs">
                  <dt className="text-slate-400">Status</dt>
                  <dd className={connected ? "font-medium text-emerald-700" : "font-medium text-rose-700"}>
                    {connected ? "Online" : "Offline"}
                  </dd>
                  <dt className="text-slate-400">Engine Version</dt>
                  <dd className="font-mono">{health?.version ? `v${health.version}` : "—"}</dd>
                  <dt className="text-slate-400">SIMD Backend</dt>
                  <dd className="font-mono">{health?.simd || "—"}</dd>
                  <dt className="text-slate-400">Collections</dt>
                  <dd className="font-mono">{collections.length}</dd>
                  <dt className="text-slate-400">Active Collection</dt>
                  <dd className="font-mono">{collection} ({stats?.dim ?? "—"}d)</dd>
                  <dt className="text-slate-400">Stack</dt>
                  <dd className="font-mono">React 19 · Vite 8 · TW v4 · TS 7</dd>
                </dl>
              </div>
            </div>
          )}
        </div>
      </main>

      {toast && (
        <div
          className={`fixed bottom-5 right-5 z-50 rounded-lg px-4 py-2.5 text-sm font-medium text-white shadow-lg ${
            toast.kind === "err" ? "bg-rose-600" : "bg-slate-900"
          }`}
        >
          {toast.msg}
        </div>
      )}
    </div>
  );
}
