import React, { useCallback, useEffect, useState } from "react";
import {
  Activity,
  Boxes,
  Code2,
  Database,
  Layers,
  Search,
  Settings,
} from "lucide-react";
import { ApiExplorerPage } from "./components/ApiExplorerPage";
import { BatchSearchPage } from "./components/BatchSearchPage";
import { CollectionsPage } from "./components/CollectionsPage";
import { Footer } from "./components/Footer";
import { Header } from "./components/Header";
import { OverviewPage } from "./components/OverviewPage";
import { PageHeading } from "./components/PageHeading";
import {
  SearchEngineMode,
  SearchMetric,
  SearchMode,
  SearchPage,
  SearchRerankMethod,
} from "./components/SearchPage";
import { SettingsPage } from "./components/SettingsPage";
import { TabBar } from "./components/TabBar";
import { Toast } from "./components/Toast";
import { VectorInspectModal } from "./components/VectorInspectModal";
import { VectorsPage } from "./components/VectorsPage";
import {
  apiRequest,
  CollectionInfo,
  HealthInfo,
  parseMetrics,
  scopePath,
  StatsInfo,
  UpdateInfo,
  VectorRecord,
} from "./lib/api";
import {
  EmbeddingModelConfig,
  fetchEmbedding,
  loadActiveEmbeddingId,
  loadEmbeddingModels,
  saveActiveEmbeddingId,
  saveEmbeddingModels,
} from "./lib/embeddings";
import {
  BatchSearchMode,
  Page,
  pageFromHash,
  parseBatchSearchQueries,
  parseMaxDistance,
  parseOptionalIntegerInRange,
  parseOptionalNumberInRange,
  parseOptionalPositiveNumber,
  parseRerankWeights,
  parseSearchFilters,
  previewBatchQuery,
  validateSearchK,
} from "./lib/helpers";
import { useToast } from "./hooks/useToast";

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
  const { statusMsg, setStatusMsg, toast, copiedKey, showToast, copyText } = useToast();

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
  const [searchMode, setSearchMode] = useState<SearchMode>("vector");
  const [searchVec, setSearchVec] = useState("[0.1, 0.2, 0.3]");
  const [searchText, setSearchText] = useState("");
  const [searchSimilarId, setSearchSimilarId] = useState("");
  const [searchFilter, setSearchFilter] = useState("");
  const [searchMaxDist, setSearchMaxDist] = useState("");
  const [searchK, setSearchK] = useState(10);
  const [searchAlpha, setSearchAlpha] = useState(0.5);
  const [searchMetric, setSearchMetric] = useState<SearchMetric>("");
  const [searchEngineMode, setSearchEngineMode] = useState<SearchEngineMode>("auto");
  const [searchEfSearch, setSearchEfSearch] = useState("");
  const [searchSkipCache, setSearchSkipCache] = useState(false);
  const [searchRrfK, setSearchRrfK] = useState("");
  const [searchRerankMethod, setSearchRerankMethod] = useState<SearchRerankMethod>("off");
  const [searchRerankLambda, setSearchRerankLambda] = useState("0.5");
  const [searchRerankWeights, setSearchRerankWeights] = useState("");
  const [searchResults, setSearchResults] = useState<VectorRecord[]>([]);
  const [searchMs, setSearchMs] = useState<number | null>(null);

  // Batch search state
  const [batchMode, setBatchMode] = useState<BatchSearchMode>("vector");
  const [batchQueries, setBatchQueries] = useState("[\n  [0.1, 0.2, 0.3],\n  [0.9, 0.1, 0.2]\n]");
  const [batchFilter, setBatchFilter] = useState("");
  const [batchK, setBatchK] = useState("10");
  const [batchMaxResults, setBatchMaxResults] = useState("100");
  const [batchMaxDist, setBatchMaxDist] = useState("");
  const [batchThreads, setBatchThreads] = useState("");
  const [batchAlpha, setBatchAlpha] = useState("0.5");
  const [batchRrfK, setBatchRrfK] = useState("");
  const [batchMetric, setBatchMetric] = useState<SearchMetric>("");
  const [batchEngineMode, setBatchEngineMode] = useState<SearchEngineMode>("auto");
  const [batchEfSearch, setBatchEfSearch] = useState("");
  const [batchSkipCache, setBatchSkipCache] = useState(false);
  const [batchIncludeMetadata, setBatchIncludeMetadata] = useState(true);
  const [batchIncludeText, setBatchIncludeText] = useState(true);
  const [batchIncludeVectors, setBatchIncludeVectors] = useState(false);
  const [batchResults, setBatchResults] = useState<VectorRecord[][]>([]);
  const [batchLabels, setBatchLabels] = useState<string[]>([]);
  const [batchMs, setBatchMs] = useState<number | null>(null);

  const [embeddingModels, setEmbeddingModels] = useState<EmbeddingModelConfig[]>(loadEmbeddingModels);
  const [activeEmbeddingId, setActiveEmbeddingId] = useState<string>(loadActiveEmbeddingId);
  const [embedInput, setEmbedInput] = useState("");
  const [embeddingLoading, setEmbeddingLoading] = useState(false);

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
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape") {
        setInspectVec(null);
        setImportOpen(false);
      } else if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "k") {
        e.preventDefault();
        setPage("search");
        window.location.hash = "search";
      }
    };
    window.addEventListener("hashchange", onHash);
    window.addEventListener("keydown", onKey);
    return () => {
      window.removeEventListener("hashchange", onHash);
      window.removeEventListener("keydown", onKey);
    };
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

  const handleUpdateEmbeddingModels = (next: EmbeddingModelConfig[]) => {
    setEmbeddingModels(next);
    saveEmbeddingModels(next);
  };

  const handleSelectActiveEmbedding = (id: string) => {
    setActiveEmbeddingId(id);
    saveActiveEmbeddingId(id);
  };

  const handleEmbedQuery = async () => {
    const model = embeddingModels.find((m) => m.id === activeEmbeddingId);
    if (!model) {
      showToast("Select an embedding model first", "err");
      return;
    }
    setEmbeddingLoading(true);
    try {
      const { vector, ms } = await fetchEmbedding(model, embedInput);
      setSearchVec(JSON.stringify(vector));
      showToast(`Embedded ${vector.length}d via "${model.name}" (${ms.toFixed(0)} ms)`);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Embedding failed", "err");
    } finally {
      setEmbeddingLoading(false);
    }
  };

  const handleSearch = async (e: React.FormEvent) => {
    e.preventDefault();
    const t0 = performance.now();
    try {
      const k = validateSearchK(searchK);
      const filters = parseSearchFilters(searchFilter);
      const maxDistance =
        searchMode === "vector" || searchMode === "similar"
          ? parseMaxDistance(searchMaxDist)
          : undefined;
      const extra: Record<string, unknown> = {
        k,
        includeMetadata: true,
        includeText: true,
      };
      if (filters !== undefined) extra.filters = filters;
      if (maxDistance !== undefined) extra.maxDistance = maxDistance;
      if (searchMode !== "text") {
        if (searchMetric) extra.metric = searchMetric;
        extra.mode = searchEngineMode;
        const efSearch = parseOptionalIntegerInRange(searchEfSearch, "efSearch", 1, 100000);
        if (efSearch !== undefined) extra.efSearch = efSearch;
        if (searchSkipCache) extra.skipCache = true;
        if (searchMode === "hybrid") {
          const rrfK = parseOptionalPositiveNumber(searchRrfK, "rrfK");
          if (rrfK !== undefined) extra.rrfK = rrfK;
        }
      }
      if (searchMode === "vector" && searchRerankMethod !== "off") {
        extra.rerank = true;
        extra.rerankingMethod = searchRerankMethod;
        if (searchRerankMethod === "diversity") {
          const lambda = parseOptionalNumberInRange(searchRerankLambda, "rerankLambda", 0, 1);
          if (lambda !== undefined) extra.rerankLambda = lambda;
        } else if (searchRerankMethod === "weighted") {
          extra.rerankWeights = parseRerankWeights(searchRerankWeights);
        }
      }

      let activeQueryVec = searchVec;
      if ((searchMode === "vector" || searchMode === "hybrid") && activeEmbeddingId && embedInput.trim()) {
        const model = embeddingModels.find((m) => m.id === activeEmbeddingId);
        if (model) {
          setEmbeddingLoading(true);
          try {
            const { vector } = await fetchEmbedding(model, embedInput);
            activeQueryVec = JSON.stringify(vector);
            setSearchVec(activeQueryVec);
          } finally {
            setEmbeddingLoading(false);
          }
        }
      }

      let res: { results?: VectorRecord[] };
      if (searchMode === "vector") {
        res = await api("/api/search", {
          method: "POST",
          body: JSON.stringify({ query: JSON.parse(activeQueryVec), ...extra }),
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
            query: JSON.parse(activeQueryVec),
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

  const handleBatchSearch = async (e: React.FormEvent) => {
    e.preventDefault();
    const t0 = performance.now();
    try {
      const queries = parseBatchSearchQueries(batchMode, batchQueries);
      const filters = parseSearchFilters(batchFilter);
      const threads = parseOptionalIntegerInRange(batchThreads, "threads", 0, 64);
      const payload: Record<string, unknown> = {
        queries,
        includeMetadata: batchIncludeMetadata,
        includeText: batchIncludeText,
        includeVectors: batchIncludeVectors,
      };
      if (filters !== undefined) payload.filters = filters;
      if (threads !== undefined) payload.threads = threads;

      let path = "";
      if (batchMode === "text") {
        const k = parseOptionalIntegerInRange(batchK, "k", 1, 10000);
        if (k === undefined) throw new Error("k is required (1..10000).");
        payload.k = k;
        path = "/api/search/text/batch";
      } else if (batchMode === "hybrid") {
        const k = parseOptionalIntegerInRange(batchK, "k", 1, 10000);
        if (k === undefined) throw new Error("k is required (1..10000).");
        payload.k = k;
        const alpha = parseOptionalNumberInRange(batchAlpha, "alpha", 0, 1);
        if (alpha !== undefined) payload.alpha = alpha;
        const rrfK = parseOptionalPositiveNumber(batchRrfK, "rrfK");
        if (rrfK !== undefined) payload.rrfK = rrfK;
        if (batchMetric) payload.metric = batchMetric;
        payload.mode = batchEngineMode;
        const efSearch = parseOptionalIntegerInRange(batchEfSearch, "efSearch", 1, 100000);
        if (efSearch !== undefined) payload.efSearch = efSearch;
        if (batchSkipCache) payload.skipCache = true;
        path = "/api/search/hybrid/batch";
      } else {
        if (batchMode === "radius") {
          const maxResults =
            parseOptionalIntegerInRange(batchMaxResults, "maxResults", 1, 10000) ?? 100;
          payload.maxResults = maxResults;
        } else {
          const k = parseOptionalIntegerInRange(batchK, "k", 1, 1000);
          if (k === undefined) throw new Error("k is required (1..1000).");
          payload.k = k;
        }
        const maxDistance = parseMaxDistance(batchMaxDist);
        if (batchMode === "radius" && maxDistance === undefined) {
          throw new Error("maxDistance is required for radius batch search.");
        }
        if (maxDistance !== undefined) payload.maxDistance = maxDistance;
        if (batchMetric) payload.metric = batchMetric;
        payload.mode = batchEngineMode;
        const efSearch = parseOptionalIntegerInRange(batchEfSearch, "efSearch", 1, 100000);
        if (efSearch !== undefined) payload.efSearch = efSearch;
        if (batchSkipCache) payload.skipCache = true;
        path = batchMode === "radius" ? "/api/search/radius/batch" : "/api/search/batch";
      }

      const res = await api<{ results?: VectorRecord[][] }>(path, {
        method: "POST",
        body: JSON.stringify(payload),
      });
      const groups = Array.isArray(res.results)
        ? res.results.map((group) => (Array.isArray(group) ? group : []))
        : [];
      setBatchResults(groups);
      setBatchLabels(queries.map(previewBatchQuery));
      setBatchMs(performance.now() - t0);
      const totalHits = groups.reduce((sum, group) => sum + group.length, 0);
      showToast(`Batch search completed: ${groups.length} queries, ${totalHits} total hits`);
    } catch (err) {
      showToast(err instanceof Error ? err.message : "Batch search failed", "err");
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
    { id: "batch-search", label: "Batch Search", icon: <Boxes className="h-3.5 w-3.5" /> },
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
    "batch-search": {
      title: "Parallel Batch Search",
      subtitle: "Run multi-query vector, radius, BM25 text, or hybrid RRF batches with grouped results.",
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
      <Header
        health={health}
        stats={stats}
        baseUrl={baseUrl}
        collection={collection}
        collections={collections}
        connected={connected}
        connError={connError}
        dark={dark}
        onCollectionChange={(name) => {
          setCollection(name);
          localStorage.setItem("nbase-collection", name);
          setVecOffset(0);
          setSelectedIds([]);
          setSearchResults([]);
          setSearchMs(null);
          setBatchResults([]);
          setBatchLabels([]);
          setBatchMs(null);
        }}
        onToggleDark={() => setDark((d) => !d)}
        onRefresh={() => {
          loadAll();
          if (page === "vectors") loadVectors(vecOffset);
        }}
      />

      <TabBar items={navItems} active={page} onSelect={navigate} />

      {/* Main Content */}
      <main className="mx-auto w-full max-w-6xl flex-1 space-y-5 px-5 py-5">
        <PageHeading title={pageMeta[page].title} subtitle={pageMeta[page].subtitle} />

        {page === "overview" && (
          <OverviewPage
            health={health}
            stats={stats}
            cacheCap={cacheCap}
            onCacheCapChange={setCacheCap}
            onApplyCache={handleApplyCache}
            onAdmin={handleAdmin}
            updateTag={updateTag}
            onUpdateTagChange={setUpdateTag}
            updateInfo={updateInfo}
            updateStatus={updateStatus}
            onCheckUpdate={handleCheckUpdate}
            onInstallUpdate={handleInstallUpdate}
            metricsFilter={metricsFilter}
            onMetricsFilterChange={setMetricsFilter}
            metricsList={metricsList}
          />
        )}

        {page === "collections" && (
          <CollectionsPage
            collections={collections}
            baseUrl={baseUrl}
            colFilter={colFilter}
            onColFilterChange={setColFilter}
            newColName={newColName}
            onNewColNameChange={setNewColName}
            newColDim={newColDim}
            onNewColDimChange={setNewColDim}
            newColMetric={newColMetric}
            onNewColMetricChange={setNewColMetric}
            onCreate={handleCreateCollection}
            onOpen={(name) => {
              setCollection(name);
              localStorage.setItem("nbase-collection", name);
              setVecOffset(0);
              setSelectedIds([]);
              setSearchResults([]);
              setSearchMs(null);
              setBatchResults([]);
              setBatchLabels([]);
              setBatchMs(null);
              navigate("vectors");
            }}
            onDelete={handleDeleteCollection}
            copiedKey={copiedKey}
            onCopy={copyText}
          />
        )}

        {page === "vectors" && (
          <VectorsPage
            collection={collection}
            stats={stats}
            vectors={vectors}
            vecTotal={vecTotal}
            vecOffset={vecOffset}
            selectedIds={selectedIds}
            allSelected={allSelected}
            vecLookupId={vecLookupId}
            vecIdInput={vecIdInput}
            vecJsonInput={vecJsonInput}
            vecMetaInput={vecMetaInput}
            vecTextInput={vecTextInput}
            importOpen={importOpen}
            importText={importText}
            importing={importing}
            onVecIdInputChange={setVecIdInput}
            onVecJsonInputChange={setVecJsonInput}
            onVecMetaInputChange={setVecMetaInput}
            onVecTextInputChange={setVecTextInput}
            onVecLookupIdChange={setVecLookupId}
            onImportOpenChange={setImportOpen}
            onImportTextChange={setImportText}
            onAddVector={handleAddVector}
            onImportFile={handleImportFile}
            onImportSubmit={handleImportSubmit}
            onExport={handleExport}
            onLookupVector={handleLookupVector}
            onClearLookup={() => {
              setVecLookupId("");
              loadVectors(0);
            }}
            onBulkDelete={handleBulkDelete}
            onToggleSelectAll={toggleSelectAll}
            onToggleSelectId={toggleSelectId}
            onInspectVector={setInspectVec}
            onEditVector={handleEditVector}
            onDeleteVector={handleDeleteVector}
            onOffsetChange={setVecOffset}
          />
        )}

        {page === "search" && (
          <SearchPage
            stats={stats}
            searchMode={searchMode}
            searchVec={searchVec}
            searchText={searchText}
            searchSimilarId={searchSimilarId}
            searchFilter={searchFilter}
            searchMaxDist={searchMaxDist}
            searchK={searchK}
            searchAlpha={searchAlpha}
            searchMetric={searchMetric}
            searchEngineMode={searchEngineMode}
            searchEfSearch={searchEfSearch}
            searchSkipCache={searchSkipCache}
            searchRrfK={searchRrfK}
            searchRerankMethod={searchRerankMethod}
            searchRerankLambda={searchRerankLambda}
            searchRerankWeights={searchRerankWeights}
            searchResults={searchResults}
            searchMs={searchMs}
            copiedKey={copiedKey}
            onModeChange={setSearchMode}
            onVecChange={setSearchVec}
            onTextChange={setSearchText}
            onSimilarIdChange={setSearchSimilarId}
            onFilterChange={setSearchFilter}
            onMaxDistChange={setSearchMaxDist}
            onKChange={setSearchK}
            onAlphaChange={setSearchAlpha}
            onMetricChange={setSearchMetric}
            onEngineModeChange={setSearchEngineMode}
            onEfSearchChange={setSearchEfSearch}
            onSkipCacheChange={setSearchSkipCache}
            onRrfKChange={setSearchRrfK}
            onRerankMethodChange={setSearchRerankMethod}
            onRerankLambdaChange={setSearchRerankLambda}
            onRerankWeightsChange={setSearchRerankWeights}
            onSubmit={handleSearch}
            onCopy={copyText}
            onInspect={setInspectVec}
            embeddingModels={embeddingModels}
            activeEmbeddingId={activeEmbeddingId}
            onSelectActiveEmbedding={handleSelectActiveEmbedding}
            embedInput={embedInput}
            onEmbedInputChange={setEmbedInput}
            embeddingLoading={embeddingLoading}
            onEmbedQuery={handleEmbedQuery}
            onOpenEmbeddingConfig={() => navigate("settings")}
          />
        )}

        {page === "batch-search" && (
          <BatchSearchPage
            stats={stats}
            mode={batchMode}
            queriesText={batchQueries}
            filterText={batchFilter}
            k={batchK}
            maxResults={batchMaxResults}
            maxDist={batchMaxDist}
            threads={batchThreads}
            alpha={batchAlpha}
            rrfK={batchRrfK}
            metric={batchMetric}
            engineMode={batchEngineMode}
            efSearch={batchEfSearch}
            skipCache={batchSkipCache}
            includeMetadata={batchIncludeMetadata}
            includeText={batchIncludeText}
            includeVectors={batchIncludeVectors}
            results={batchResults}
            labels={batchLabels}
            ms={batchMs}
            copiedKey={copiedKey}
            onModeChange={setBatchMode}
            onQueriesChange={setBatchQueries}
            onFilterChange={setBatchFilter}
            onKChange={setBatchK}
            onMaxResultsChange={setBatchMaxResults}
            onMaxDistChange={setBatchMaxDist}
            onThreadsChange={setBatchThreads}
            onAlphaChange={setBatchAlpha}
            onRrfKChange={setBatchRrfK}
            onMetricChange={setBatchMetric}
            onEngineModeChange={setBatchEngineMode}
            onEfSearchChange={setBatchEfSearch}
            onSkipCacheChange={setBatchSkipCache}
            onIncludeMetadataChange={setBatchIncludeMetadata}
            onIncludeTextChange={setBatchIncludeText}
            onIncludeVectorsChange={setBatchIncludeVectors}
            onSubmit={handleBatchSearch}
            onCopy={copyText}
            onInspect={setInspectVec}
          />
        )}

        {page === "api" && (
          <ApiExplorerPage
            collection={collection}
            reqMethod={reqMethod}
            reqPath={reqPath}
            reqScopeCol={reqScopeCol}
            reqBody={reqBody}
            reqOutput={reqOutput}
            reqStatus={reqStatus}
            copiedKey={copiedKey}
            onMethodChange={setReqMethod}
            onPathChange={setReqPath}
            onScopeColChange={setReqScopeCol}
            onBodyChange={setReqBody}
            onSubmit={handleExplorerSend}
            onCopy={copyText}
          />
        )}

        {page === "settings" && (
          <SettingsPage
            apiKey={apiKey}
            showKey={showKey}
            baseUrl={baseUrl}
            refreshSec={refreshSec}
            copiedKey={copiedKey}
            health={health}
            collections={collections}
            onApiKeyChange={setApiKey}
            onToggleShowKey={() => setShowKey((s) => !s)}
            onBaseUrlChange={setBaseUrl}
            onRefreshSecChange={setRefreshSec}
            onCopy={copyText}
            onSave={saveSettings}
            embeddingModels={embeddingModels}
            activeEmbeddingId={activeEmbeddingId}
            onChangeEmbeddingModels={handleUpdateEmbeddingModels}
            onSelectActiveEmbedding={handleSelectActiveEmbedding}
            onNotify={showToast}
          />
        )}
      </main>

      <Footer statusMsg={statusMsg} version={health?.version} />

      {inspectVec && (
        <VectorInspectModal
          vector={inspectVec}
          copiedKey={copiedKey}
          onClose={() => setInspectVec(null)}
          onCopy={copyText}
          onFindSimilar={(id) => {
            setSearchMode("similar");
            setSearchSimilarId(id);
            setInspectVec(null);
            navigate("search");
          }}
          onEdit={(v) => {
            handleEditVector(v);
            setInspectVec(null);
          }}
        />
      )}

      <Toast toast={toast} />
    </div>
  );
}
