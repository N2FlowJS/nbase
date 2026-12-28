export type MetadataFilterCondition =
  | { key: string; op: "exists"; value?: boolean }
  | { key: string; op: "contains" | "prefix" | "startsWith" | "starts_with" | "suffix" | "endsWith" | "ends_with"; value: string }
  | { key: string; op: "eq" | "ne" | "gt" | "gte" | "lt" | "lte"; value: string | number | boolean | bigint };
export type MetadataValue = string | number | boolean | bigint;
export type Metadata = Record<string, MetadataValue>;
export type MetadataFilter = Metadata | MetadataFilterCondition[];
export type HybridQuery =
  | { query: number[]; text?: string | null }
  | { query?: null; text: string };
export interface ExportOptions {
  ids?: VectorId[];
  filters?: MetadataFilter;
  includeVectors?: boolean;
  includeMetadata?: boolean;
  includeText?: boolean;
}
export interface ImportOptions {
  upsert?: boolean;
  threads?: number;
}

export interface RequestOptions {
  filters?: MetadataFilter;
  metric?: "euclidean" | "squared_euclidean" | "cosine" | "inner_product" | "dot" | "manhattan" | "chebyshev" | "hamming";
  mode?: "auto" | "exact" | "hnsw";
  efSearch?: number;
  maxDistance?: number;
  skipCache?: boolean;
  rerank?: boolean;
  rerankingMethod?: "standard" | "diversity" | "weighted";
  rerankMethod?: "standard" | "diversity" | "weighted";
  rerankLambda?: number;
  rerankWeights?: Record<string, number>;
  alpha?: number;
  rrfK?: number;
  includeVectors?: boolean;
  includeMetadata?: boolean;
  includeText?: boolean;
  [option: string]: unknown;
}
export interface MetadataSearchOptions {
  offset?: number | bigint;
  limit?: number;
  includeVectors?: boolean;
  includeMetadata?: boolean;
  includeText?: boolean;
}
export interface RerankOptions {
  method?: "standard" | "diversity" | "weighted";
  rerankingMethod?: "standard" | "diversity" | "weighted";
  rerankMethod?: "standard" | "diversity" | "weighted";
  k?: number;
  lambda?: number;
  rerankLambda?: number;
  weights?: Record<string, number>;
  rerankWeights?: Record<string, number>;
}

export interface NBaseClientOptions {
  url?: string;
  apiKey?: string;
  timeout?: number;
  fetchImpl?: typeof fetch;
}

export type VectorId = number | string | bigint;
export interface VectorInput {
  id: VectorId;
  vector: number[];
  metadata?: Metadata | null;
  text?: string | null;
}
export interface VectorPatchInput {
  id: VectorId;
  vector?: number[];
  metadata?: Metadata | null;
  text?: string | null;
  replaceMetadata?: boolean;
}
export interface ImportVectorInput {
  id: VectorId;
  vector: number[];
  metadata?: Metadata;
  text?: string | null;
}
export interface MetadataInput { id: VectorId; metadata: Metadata }
export interface TextInput { id: VectorId; text: string }

export interface NBaseErrorPayload {
  [key: string]: unknown;
  error?: string;
  partial?: boolean;
  vectors_written?: number;
}

export class NBaseError extends Error {
  status: number | null;
  payload: NBaseErrorPayload | null;
}

export class NBaseClient {
  constructor(options?: NBaseClientOptions);
  request(method: string, path: string, body?: unknown, options?: { responseType?: "json" | "text"; bodyType?: "json" | "ndjson" }): Promise<unknown>;
  collection(name: string): NBaseClient;
  listCollections(): Promise<{ collections: Array<{ name: string; kind?: "vector" | "table"; dim: number; metric: string; count: number; active_vectors: number; active_rows?: number; memory_bytes: number; loaded?: boolean; is_default: boolean }> }>;
  getCollection(name: string): Promise<unknown>;
  createCollection(options: { name: string; dim?: number; kind?: "vector" | "table"; metric?: RequestOptions["metric"]; cacheSize?: number }): Promise<unknown>;
  createTable(name: string): Promise<unknown>;
  ensureCollection(options: { name: string; dim?: number; kind?: "vector" | "table"; metric?: RequestOptions["metric"]; cacheSize?: number }): Promise<unknown>;
  ensureTable(name: string): Promise<unknown>;
  deleteCollection(name: string): Promise<unknown>;
  collectionExists(name: string): Promise<boolean>;
  upsertRow(
    pk: string,
    fields?: Metadata,
    options?: {
      ttlSec?: number;
      ifAbsent?: boolean;
      ifMatch?: { key: string; value: MetadataScalar };
      atomicInc?: Record<string, number | bigint>;
      replaceAll?: boolean;
    },
  ): Promise<unknown>;
  getRow(pk: string): Promise<unknown>;
  deleteRow(pk: string): Promise<unknown>;
  listRows(options?: { limit?: number; offset?: number; sortBy?: string; sortDesc?: boolean }): Promise<unknown>;
  queryRows(options?: { filter?: MetadataFilter; sortBy?: string; sortDesc?: boolean; limit?: number; offset?: number }): Promise<unknown>;
  sweepExpired(): Promise<unknown>;
  health(): Promise<Record<string, unknown>>;
  stats(): Promise<Record<string, unknown>>;
  add(id: VectorId, vector: number[], options?: { metadata?: Metadata | null; text?: string | null }): Promise<unknown>;
  upsert(id: VectorId, vector: number[], options?: { metadata?: Metadata | null; text?: string | null }): Promise<unknown>;
  patch(id: VectorId, changes: { vector?: number[]; metadata?: Metadata | null; text?: string | null; replaceMetadata?: boolean }): Promise<unknown>;
  patchMany(items: VectorPatchInput[]): Promise<unknown>;
  addMany(vectors: VectorInput[], options?: { upsert?: boolean; threads?: number }): Promise<unknown>;
  get(id: VectorId, options?: { includeVector?: boolean; includeMetadata?: boolean; includeText?: boolean }): Promise<unknown>;
  getMany(ids: VectorId[], options?: { includeVectors?: boolean; includeMetadata?: boolean; includeText?: boolean }): Promise<unknown>;
  exists(id: VectorId): Promise<unknown>;
  existsMany(ids: VectorId[]): Promise<unknown>;
  delete(id: VectorId): Promise<unknown>;
  deleteMany(ids: VectorId[]): Promise<unknown>;
  deleteByFilter(filters: MetadataFilter): Promise<unknown>;
  count(filters?: MetadataFilter): Promise<unknown>;
  search(query: number[], k?: number, options?: RequestOptions): Promise<unknown>;
  searchMetadata(filters?: MetadataFilter, options?: MetadataSearchOptions): Promise<unknown>;
  searchBatch(queries: number[][], k?: number, options?: RequestOptions): Promise<unknown>;
  searchSimilar(ids: VectorId[], k?: number, options?: RequestOptions): Promise<unknown>;
  searchRadius(query: number[], maxDistance: number, options?: RequestOptions & { maxResults?: number; limit?: number }): Promise<unknown>;
  searchRadiusBatch(queries: number[][], maxDistance: number, options?: RequestOptions & { maxResults?: number; limit?: number; threads?: number }): Promise<unknown>;
  searchText(query: string, k?: number, options?: RequestOptions): Promise<unknown>;
  searchTextBatch(queries: string[], k?: number, options?: RequestOptions & { threads?: number }): Promise<unknown>;
  searchHybrid(query: number[], text?: string | null, k?: number, options?: RequestOptions): Promise<unknown>;
  searchHybrid(query: null, text: string, k?: number, options?: RequestOptions): Promise<unknown>;
  searchHybridBatch(queries: HybridQuery[], k?: number, options?: RequestOptions & { alpha?: number; rrfK?: number; threads?: number }): Promise<unknown>;
  searchRelationships(options?: RequestOptions & { kNeighbors?: number; maxDistance?: number }): Promise<unknown>;
  searchCommunities(options?: RequestOptions & { kNeighbors?: number; maxDistance?: number }): Promise<unknown>;
  distance(query: number[], vectors: number[][], options?: { metric?: RequestOptions["metric"] }): Promise<unknown>;
  rerank(candidates: Array<{ id: VectorId; distance: number }>, options?: RequestOptions & RerankOptions): Promise<unknown>;
  save(): Promise<unknown>;
  remember(id: VectorId, text: string, options?: { vector?: number[] | null; category?: string; agentId?: string; metadata?: Metadata }): Promise<unknown>;
  recall(query: string, options?: RequestOptions & { vector?: number[] | null; k?: number; category?: string; agentId?: string }): Promise<unknown>;
  listMemories(options?: { limit?: number; offset?: number; category?: string; agentId?: string }): Promise<unknown>;
  forget(id: VectorId): Promise<unknown>;
  mcpConfig(options?: { command?: string; serverName?: string }): { mcpServers: Record<string, { command: string; args: string[] }> };
  checkpoint(): Promise<unknown>;
  compact(): Promise<unknown>;
  rebuild(): Promise<unknown>;
  configureCache(options?: { maxEntries?: number; clear?: boolean }): Promise<unknown>;
  setCacheCapacity(maxEntries: number): Promise<unknown>;
  clearCache(): Promise<unknown>;
  exportNdjson(options?: ExportOptions): Promise<string>;
  exportVectors(options?: ExportOptions): Promise<Array<Record<string, unknown>>>;
  importNdjson(ndjson: string, options?: ImportOptions): Promise<{ success: boolean; imported: number }>;
  importVectors(records: ImportVectorInput[], options?: ImportOptions): Promise<{ success: boolean; imported: number }>;
  setMetadata(id: VectorId, metadata: Metadata, options?: { update?: boolean }): Promise<unknown>;
  setMetadataMany(items: MetadataInput[], options?: { update?: boolean }): Promise<unknown>;
  getMetadataMany(ids: VectorId[]): Promise<unknown>;
  deleteMetadataMany(ids: VectorId[]): Promise<unknown>;
  getMetadata(id: VectorId): Promise<unknown>;
  deleteMetadata(id: VectorId): Promise<unknown>;
  getText(id: VectorId): Promise<unknown>;
  setText(id: VectorId, text: string): Promise<unknown>;
  setTextMany(items: TextInput[]): Promise<unknown>;
  getTextMany(ids: VectorId[]): Promise<unknown>;
  deleteTextMany(ids: VectorId[]): Promise<unknown>;
  deleteText(id: VectorId): Promise<unknown>;
}

export default NBaseClient;
