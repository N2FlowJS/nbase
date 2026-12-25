export interface HealthInfo {
  status: string;
  version: string;
  simd: string;
}

export interface StatsInfo {
  dim: number;
  metric: string;
  active_vectors: number;
  total_slots: number;
  tombstones: number;
  memory_bytes: number;
  text_docs: number;
  hnsw_enabled: boolean;
  hnsw_max_level: number;
  hnsw_active_nodes: number;
  hnsw_deleted_nodes: number;
  mmap_backed: boolean;
  cache_capacity: number;
  cache_entries: number;
  cache_hits: number;
  cache_misses: number;
  search_p50_us?: number;
  search_p95_us?: number;
  search_p99_us?: number;
}

export interface CollectionInfo {
  name: string;
  dim: number;
  metric: string;
  count: number;
  active_vectors: number;
  memory_bytes: number;
  loaded?: boolean;
  is_default: boolean;
}

export interface VectorRecord {
  id: string | number;
  vector?: number[];
  metadata?: Record<string, unknown>;
  text?: string;
  distance?: number;
  score?: number;
}

export interface UpdateInfo {
  current: string;
  latest: string;
  update_available: boolean;
  asset_name: string;
  download_url: string;
  release_url: string;
}

export function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return "0 B";
  const units = ["B", "KiB", "MiB", "GiB"];
  let idx = 0;
  let val = bytes;
  while (val >= 1024 && idx < units.length - 1) {
    val /= 1024;
    idx++;
  }
  return `${val.toFixed(idx === 0 ? 0 : 2)} ${units[idx]}`;
}

export function formatMicros(us?: number): string {
  if (!us) return "0 μs";
  return us < 1000 ? `${us} μs` : `${(us / 1000).toFixed(2)} ms`;
}

export function scopePath(path: string, collection: string): string {
  if (!collection || collection === "default") return path;
  if (path === "/stats" || path.startsWith("/stats?")) {
    return `/api/collections/${encodeURIComponent(collection)}/${path.slice(1)}`;
  }
  if (path.startsWith("/api/") && !path.startsWith("/api/collections") && !path.startsWith("/api/admin/update")) {
    return `/api/collections/${encodeURIComponent(collection)}/${path.slice(5)}`;
  }
  return path;
}

function preserveJsonIds(raw: string): string {
  return raw.replace(
    /("(?:id|src|dst)"\s*:\s*)(-?\d{16,20})(?=\s*[,}\]])/g,
    (_, prefix: string, num: string) => `${prefix}"${num}"`
  );
}

export async function apiRequest<T = unknown>(
  baseUrl: string,
  apiKey: string,
  path: string,
  options: RequestInit & { responseType?: "json" | "text" } = {}
): Promise<T> {
  const { responseType = "json", headers, ...rest } = options;
  const reqHeaders: Record<string, string> = {
    ...(headers as Record<string, string> | undefined),
  };
  if (rest.body && !reqHeaders["Content-Type"]) {
    reqHeaders["Content-Type"] = "application/json";
  }
  if (apiKey) {
    reqHeaders["Authorization"] = `Bearer ${apiKey}`;
  }
  const url = `${baseUrl.replace(/\/$/, "")}${path}`;
  const res = await fetch(url, { ...rest, headers: reqHeaders });
  const text = await res.text();
  if (!res.ok) {
    let msg = `HTTP ${res.status}`;
    try {
      const err = JSON.parse(text);
      if (err?.error) msg = String(err.error);
    } catch {
      if (text) msg = text.slice(0, 200);
    }
    throw new Error(msg);
  }
  if (responseType === "text") return text as T;
  return (text ? JSON.parse(preserveJsonIds(text)) : {}) as T;
}

export function parseMetrics(raw: string): Array<{ name: string; value: string }> {
  return raw
    .split("\n")
    .map((line) => line.trim())
    .filter((line) => line && !line.startsWith("#"))
    .map((line) => {
      const idx = line.lastIndexOf(" ");
      return idx > 0 ? { name: line.slice(0, idx), value: line.slice(idx + 1) } : null;
    })
    .filter((x): x is { name: string; value: string } => x !== null);
}
