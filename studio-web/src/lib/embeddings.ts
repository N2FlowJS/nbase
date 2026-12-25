export interface EmbeddingModelConfig {
  id: string;
  name: string;
  baseUrl: string;
  model: string;
  apiKey?: string;
  dimensions?: number;
}

const MODELS_KEY = "nbase-embedding-models";
const ACTIVE_KEY = "nbase-active-embedding-id";

export function loadEmbeddingModels(): EmbeddingModelConfig[] {
  try {
    const raw = localStorage.getItem(MODELS_KEY);
    if (!raw) return [];
    const parsed = JSON.parse(raw);
    return Array.isArray(parsed) ? parsed : [];
  } catch {
    return [];
  }
}

export function saveEmbeddingModels(models: EmbeddingModelConfig[]): void {
  localStorage.setItem(MODELS_KEY, JSON.stringify(models));
}

export function loadActiveEmbeddingId(): string {
  return localStorage.getItem(ACTIVE_KEY) || "";
}

export function saveActiveEmbeddingId(id: string): void {
  localStorage.setItem(ACTIVE_KEY, id);
}

export function resolveEmbeddingUrl(baseUrl: string): string {
  const clean = baseUrl.trim().replace(/\/+$/, "");
  if (!clean) throw new Error("Embedding server URL is required.");
  if (clean.endsWith("/embeddings")) return clean;
  return `${clean}/embeddings`;
}

export async function fetchEmbedding(
  cfg: EmbeddingModelConfig,
  input: string
): Promise<{ vector: number[]; ms: number }> {
  const text = input.trim();
  if (!text) throw new Error("Enter text to embed.");
  if (!cfg.model.trim()) throw new Error("Model name is required.");

  const url = resolveEmbeddingUrl(cfg.baseUrl);
  const headers: Record<string, string> = {
    "Content-Type": "application/json",
  };
  if (cfg.apiKey && cfg.apiKey.trim()) {
    headers.Authorization = `Bearer ${cfg.apiKey.trim()}`;
  }

  const body: Record<string, unknown> = {
    model: cfg.model.trim(),
    input: text,
  };
  if (cfg.dimensions && cfg.dimensions > 0) {
    body.dimensions = Number(cfg.dimensions);
  }

  const t0 = performance.now();
  const res = await fetch(url, {
    method: "POST",
    headers,
    body: JSON.stringify(body),
  });
  const ms = performance.now() - t0;

  if (!res.ok) {
    const errText = await res.text().catch(() => "");
    throw new Error(`HTTP ${res.status}: ${errText.slice(0, 200) || res.statusText}`);
  }

  const json = await res.json();
  const vec = json?.data?.[0]?.embedding ?? json?.embedding;
  if (!Array.isArray(vec) || vec.length === 0 || !vec.every((x) => typeof x === "number")) {
    throw new Error("Unexpected embedding response (expected OpenAI-compatible data[0].embedding).");
  }
  return { vector: vec, ms };
}
