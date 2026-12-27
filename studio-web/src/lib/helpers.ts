export type Page = "overview" | "collections" | "vectors" | "search" | "api" | "settings";

export const VALID_PAGES: Page[] = [
  "overview",
  "collections",
  "vectors",
  "search",
  "api",
  "settings",
];

export function pageFromHash(): Page {
  const h = window.location.hash.replace(/^#\/?/, "").toLowerCase();
  return (VALID_PAGES.includes(h as Page) ? h : "overview") as Page;
}

export const API_PRESETS: Array<{ label: string; method: string; path: string; body?: string }> = [
  { label: "Health", method: "GET", path: "/health" },
  { label: "Stats", method: "GET", path: "/stats" },
  { label: "Metrics", method: "GET", path: "/metrics" },
  { label: "Collections", method: "GET", path: "/api/collections" },
  {
    label: "List Vectors",
    method: "GET",
    path: "/api/vectors?limit=10&includeMetadata=true&includeText=true",
  },
  {
    label: "Search",
    method: "POST",
    path: "/api/search",
    body: '{\n  "query": [0.1, 0.2, 0.3],\n  "k": 5,\n  "includeMetadata": true,\n  "includeText": true\n}',
  },
  { label: "Save", method: "POST", path: "/api/admin/save" },
  { label: "Check Update", method: "GET", path: "/api/admin/update?tag=latest" },
];

export function generateRandomVector(dim: number): string {
  const safeDim = dim > 0 && dim <= 65536 ? dim : 3;
  const arr = Array.from({ length: safeDim }, () => Number((Math.random() * 2 - 1).toFixed(4)));
  const norm = Math.sqrt(arr.reduce((s, v) => s + v * v, 0)) || 1;
  return JSON.stringify(arr.map((v) => Number((v / norm).toFixed(4))));
}

export function generateToken(): string {
  const bytes = new Uint8Array(24);
  crypto.getRandomValues(bytes);
  return Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
}

export function validateSearchK(k: number): number {
  if (!Number.isInteger(k) || k < 1 || k > 10000) {
    throw new Error("k must be an integer in 1..10000.");
  }
  return k;
}

export function parseSearchFilters(text: string): Record<string, unknown> | unknown[] | undefined {
  const trimmed = text.trim();
  if (!trimmed) return undefined;
  let parsed: unknown;
  try {
    parsed = JSON.parse(trimmed);
  } catch {
    throw new Error("Metadata filters must be valid JSON.");
  }
  if (!parsed || typeof parsed !== "object") {
    throw new Error("Metadata filters must be a JSON object or condition array.");
  }
  return parsed as Record<string, unknown> | unknown[];
}

export function parseMaxDistance(text: string): number | undefined {
  const trimmed = text.trim();
  if (!trimmed) return undefined;
  const value = Number(trimmed);
  if (!Number.isFinite(value)) {
    throw new Error("maxDistance must be a finite number.");
  }
  return value;
}

export function parseOptionalIntegerInRange(
  text: string,
  name: string,
  min: number,
  max: number
): number | undefined {
  const trimmed = text.trim();
  if (!trimmed) return undefined;
  const value = Number(trimmed);
  if (!Number.isInteger(value) || value < min || value > max) {
    throw new Error(`${name} must be an integer in ${min}..${max}.`);
  }
  return value;
}

export function parseOptionalPositiveNumber(text: string, name: string): number | undefined {
  const trimmed = text.trim();
  if (!trimmed) return undefined;
  const value = Number(trimmed);
  if (!Number.isFinite(value) || value <= 0) {
    throw new Error(`${name} must be a finite number greater than 0.`);
  }
  return value;
}

export function parseOptionalNumberInRange(
  text: string,
  name: string,
  min: number,
  max: number
): number | undefined {
  const trimmed = text.trim();
  if (!trimmed) return undefined;
  const value = Number(trimmed);
  if (!Number.isFinite(value) || value < min || value > max) {
    throw new Error(`${name} must be a finite number in ${min}..${max}.`);
  }
  return value;
}

export function parseRerankWeights(text: string): Record<string, number> {
  const trimmed = text.trim();
  if (!trimmed) {
    throw new Error("Rerank weights must be a non-empty JSON object.");
  }
  let parsed: unknown;
  try {
    parsed = JSON.parse(trimmed);
  } catch {
    throw new Error("Rerank weights must be valid JSON.");
  }
  if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
    throw new Error("Rerank weights must be a JSON object.");
  }
  const entries = Object.entries(parsed as Record<string, unknown>);
  if (entries.length === 0) {
    throw new Error("Rerank weights must be a non-empty JSON object.");
  }
  if (entries.length > 1024) {
    throw new Error("Rerank weights may contain at most 1024 fields.");
  }
  for (const [field, weight] of entries) {
    if (!field) {
      throw new Error("Rerank weight field names must be non-empty.");
    }
    if (typeof weight !== "number" || !Number.isFinite(weight)) {
      throw new Error("Rerank weights must map field names to finite numbers.");
    }
  }
  return parsed as Record<string, number>;
}
