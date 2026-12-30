export type Page = "overview" | "collections" | "vectors" | "search" | "batch-search" | "api" | "settings";

export const VALID_PAGES: Page[] = [
  "overview",
  "collections",
  "vectors",
  "search",
  "batch-search",
  "api",
  "settings",
];

export type BatchSearchMode = "vector" | "radius" | "text" | "hybrid";
export type BatchHybridQuery = { query?: number[]; text?: string };
export type BatchSearchQuery = number[] | string | BatchHybridQuery;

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
  {
    label: "Batch Search",
    method: "POST",
    path: "/api/search/batch",
    body: '{\n  "queries": [[0.1, 0.2, 0.3], [0.2, 0.1, 0.3]],\n  "k": 5,\n  "includeMetadata": true\n}',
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

export function validateIntegerInRange(
  value: number,
  name: string,
  min: number,
  max: number
): number {
  if (!Number.isInteger(value) || value < min || value > max) {
    throw new Error(`${name} must be an integer in ${min}..${max}.`);
  }
  return value;
}

export function validateSearchK(k: number): number {
  return validateIntegerInRange(k, "k", 1, 10000);
}

function parseBatchVector(value: unknown, index: number): number[] {
  if (!Array.isArray(value) || value.length === 0) {
    throw new Error(`Query #${index + 1} must be a non-empty numeric vector.`);
  }
  return value.map((item, dimIndex) => {
    if (typeof item !== "number" || !Number.isFinite(item)) {
      throw new Error(`Query #${index + 1} vector element ${dimIndex + 1} must be a finite number.`);
    }
    return item;
  });
}

export function parseBatchSearchQueries(mode: BatchSearchMode, text: string): BatchSearchQuery[] {
  const trimmed = text.trim();
  if (!trimmed) {
    throw new Error("Enter at least one batch query.");
  }

  if (mode === "text") {
    let queries: unknown[];
    if (trimmed.startsWith("[")) {
      let parsed: unknown;
      try {
        parsed = JSON.parse(trimmed);
      } catch {
        throw new Error("Text batch queries must be valid JSON or one query per line.");
      }
      if (!Array.isArray(parsed)) {
        throw new Error("Text batch queries JSON must be an array of strings.");
      }
      queries = parsed;
    } else {
      queries = trimmed
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter((line) => line.length > 0);
    }
    if (queries.length === 0 || queries.length > 1000) {
      throw new Error("Text batch requires 1..1000 queries.");
    }
    return queries.map((item, index) => {
      if (typeof item !== "string" || !item.trim()) {
        throw new Error(`Query #${index + 1} must be a non-empty string.`);
      }
      return item;
    });
  }

  let parsed: unknown;
  try {
    parsed = JSON.parse(trimmed);
  } catch {
    throw new Error(
      mode === "hybrid"
        ? "Hybrid batch queries must be a valid JSON array of objects."
        : "Batch vector queries must be a valid JSON array of vectors."
    );
  }
  if (!Array.isArray(parsed)) {
    throw new Error(
      mode === "hybrid"
        ? "Hybrid batch queries must be a JSON array of objects."
        : "Batch vector queries must be a JSON array of vectors."
    );
  }

  const maxQueries = mode === "hybrid" ? 1000 : 10000;
  if (parsed.length === 0 || parsed.length > maxQueries) {
    throw new Error(
      mode === "hybrid"
        ? "Hybrid batch requires 1..1000 queries."
        : "Vector batch requires 1..10000 queries."
    );
  }

  if (mode === "vector" || mode === "radius") {
    return parsed.map((item, index) => parseBatchVector(item, index));
  }

  return parsed.map((item, index) => {
    if (!item || typeof item !== "object" || Array.isArray(item)) {
      throw new Error(`Query #${index + 1} must be an object with "query" and/or "text".`);
    }
    const record = item as Record<string, unknown>;
    const out: BatchHybridQuery = {};
    if (record.query !== undefined && record.query !== null) {
      out.query = parseBatchVector(record.query, index);
    }
    if (record.text !== undefined && record.text !== null) {
      if (typeof record.text !== "string") {
        throw new Error(`Query #${index + 1} "text" must be a string.`);
      }
      if (!record.text.trim()) {
        throw new Error(`Query #${index + 1} "text" must be non-empty when provided.`);
      }
      out.text = record.text;
    }
    if (!out.query && !out.text) {
      throw new Error(`Query #${index + 1} requires a vector "query" or non-empty "text".`);
    }
    return out;
  });
}

export function previewBatchQuery(query: BatchSearchQuery): string {
  if (typeof query === "string") {
    return query.length > 80 ? `${query.slice(0, 77)}...` : query;
  }
  if (Array.isArray(query)) {
    const parts = query.slice(0, 4).map((v) => Number(v.toFixed(4)));
    return `[${parts.join(", ")}${query.length > 4 ? ", ..." : ""}] (${query.length}d)`;
  }
  const parts: string[] = [];
  if (query.text) {
    parts.push(`text: "${query.text.length > 60 ? `${query.text.slice(0, 57)}...` : query.text}"`);
  }
  if (query.query) {
    const shown = query.query.slice(0, 4).map((v) => Number(v.toFixed(4)));
    parts.push(`vec: [${shown.join(", ")}${query.query.length > 4 ? ", ..." : ""}] (${query.query.length}d)`);
  }
  return parts.join(" + ");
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
