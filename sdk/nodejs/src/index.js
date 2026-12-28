export class NBaseError extends Error {
  constructor(message, { status = null, payload = null, cause } = {}) {
    super(message, cause === undefined ? undefined : { cause });
    this.name = "NBaseError";
    this.status = status;
    this.payload = payload;
  }
}

const MAX_UINT64 = (1n << 64n) - 1n;
const MAX_SAFE_ID = BigInt(Number.MAX_SAFE_INTEGER);
const MIN_INT64 = -(1n << 63n);
const MAX_INT64 = (1n << 63n) - 1n;
const VALID_METRICS = new Set(["euclidean", "squared_euclidean", "cosine", "inner_product", "dot", "manhattan", "chebyshev", "hamming"]);
const STRING_FILTER_OPS = new Set(["contains", "prefix", "startsWith", "starts_with", "suffix", "endsWith", "ends_with"]);
const VALID_FILTER_OPS = new Set(["eq", "ne", "gt", "gte", "lt", "lte", "exists", ...STRING_FILTER_OPS]);

function validateMetadataIntegers(value, path = "metadata") {
  if (typeof value === "bigint") {
    if (value < MIN_INT64 || value > MAX_INT64) throw new RangeError(`${path} bigint values must fit signed 64-bit integers.`);
    return;
  }
  if (typeof value === "number" && Number.isInteger(value) && !Number.isSafeInteger(value)) {
    throw new TypeError(`${path} contains an unsafe JavaScript number; pass a bigint to preserve the integer exactly.`);
  }
  if (Array.isArray(value)) value.forEach((item, index) => validateMetadataIntegers(item, `${path}[${index}]`));
  else if (value && typeof value === "object") {
    for (const [key, item] of Object.entries(value)) validateMetadataIntegers(item, `${path}.${key}`);
  }
}

function validateMetadataObject(value, path = "metadata") {
  if (!value || typeof value !== "object" || Array.isArray(value)) throw new TypeError(`${path} must be an object.`);
  validateMetadataIntegers(value, path);
  for (const [key, item] of Object.entries(value)) {
    if (!key) throw new TypeError(`${path} keys must not be empty.`);
    if (key === "__proto__" || key === "constructor" || key === "prototype") throw new TypeError(`${path}.${key} is a reserved key.`);
    if (item === null || typeof item === "object" || !["string", "number", "boolean", "bigint"].includes(typeof item)) throw new TypeError(`${path}.${key} must be a scalar value.`);
    if (typeof item === "number" && !Number.isFinite(item)) throw new TypeError(`${path}.${key} must be finite.`);
  }
}

function validateVector(value, path = "vector") {
  if (!Array.isArray(value) || value.length === 0 || value.some((item) => typeof item !== "number" || !Number.isFinite(item) || Math.abs(item) > 3.4028234663852886e38)) {
    throw new TypeError(`${path} must be a non-empty array of finite float32 values.`);
  }
}

function validateText(value, path = "text") {
  if (value !== undefined && value !== null && typeof value !== "string") throw new TypeError(`${path} must be a string or null.`);
}

function validateBatch(value, name, maximum) {
  if (!Array.isArray(value) || value.length === 0 || value.length > maximum) {
    throw new RangeError(`${name} requires an array of 1 to ${maximum} items.`);
  }
}

function validateK(value, name = "k") {
  if (!Number.isInteger(value) || value < 1 || value > 10000) throw new RangeError(`${name} must be an integer in 1..10000.`);
}

function validateMaxDistance(value, name = "maxDistance") {
  if (typeof value !== "number" || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38) throw new TypeError(`${name} must be a finite float32 value.`);
}

function validateRowPk(pk) {
  if (typeof pk !== "string" || pk.length === 0 || new TextEncoder().encode(pk).length >= 256) {
    throw new TypeError("pk must be a non-empty string under 256 UTF-8 bytes.");
  }
}

function validateSearchOptions(options) {
  if (options && Object.hasOwn(options, "filters") && options.filters !== undefined) validateMetadataFilter(options.filters);
  for (const key of ["includeVectors", "includeMetadata", "includeText", "skipCache"]) {
    if (options && options[key] !== undefined && typeof options[key] !== "boolean") throw new TypeError(`${key} must be a boolean.`);
  }
}

function validateMetadataFilter(filters, { allowEmpty = true } = {}) {
  if (filters === undefined || filters === null) {
    if (!allowEmpty) throw new TypeError("filters are required.");
    return;
  }
  if (Array.isArray(filters)) {
    if (!allowEmpty && filters.length === 0) throw new TypeError("filters must not be empty.");
    for (const [index, condition] of filters.entries()) {
      const path = `filters[${index}]`;
      if (!condition || typeof condition !== "object" || Array.isArray(condition) || typeof condition.key !== "string" || !condition.key) {
        throw new TypeError(`${path} must include a non-empty string key.`);
      }
      if (["__proto__", "constructor", "prototype"].includes(condition.key)) throw new TypeError(`${path}.key is reserved.`);
      if (!VALID_FILTER_OPS.has(condition.op)) {
        throw new TypeError(`${path}.op is invalid.`);
      }
      if (condition.op !== "exists" && !Object.hasOwn(condition, "value")) throw new TypeError(`${path} must include a value.`);
      if (condition.op === "exists" && Object.hasOwn(condition, "value") && typeof condition.value !== "boolean") {
        throw new TypeError(`${path}.value must be a boolean when op is exists.`);
      }
      if (STRING_FILTER_OPS.has(condition.op) && typeof condition.value !== "string") throw new TypeError(`${path}.value must be a string when op is ${condition.op}.`);
      if (Object.hasOwn(condition, "value") && condition.op !== "exists") {
        validateMetadataObject({ value: condition.value }, path);
      }
    }
    return;
  }
  validateMetadataObject(filters, "filters");
  if (!allowEmpty && Object.keys(filters).length === 0) throw new TypeError("filters must not be empty.");
}

function stringifyBody(body) {
  const ancestors = new Set();
  const encode = (value) => {
    if (typeof value === "bigint") return value.toString();
    if (typeof value === "number" && !Number.isFinite(value)) throw new TypeError("Request body numbers must be finite.");
    if (value === null || typeof value !== "object") return JSON.stringify(value);
    if (typeof value.toJSON === "function") return encode(value.toJSON());
    if (ancestors.has(value)) throw new TypeError("Request body contains a circular reference.");
    ancestors.add(value);
    let encoded;
    if (Array.isArray(value)) {
      encoded = `[${Array.from(value, (item) => encode(item) ?? "null").join(",")}]`;
    } else {
      encoded = `{${Object.keys(value).map((key) => {
        const item = encode(value[key]);
        return item === undefined ? null : `${JSON.stringify(key)}:${item}`;
      }).filter(Boolean).join(",")}}`;
    }
    ancestors.delete(value);
    return encoded;
  };
  return encode(body);
}

function normalizeId(id) {
  if (typeof id === "number") {
    if (!Number.isSafeInteger(id) || id < 0) {
      throw new TypeError("Vector IDs must be non-negative safe integers, decimal strings, or bigint values.");
    }
    return id;
  }
  if (typeof id === "bigint") {
    if (id < 0n || id > MAX_UINT64) throw new RangeError("Vector IDs must fit the unsigned 64-bit range.");
    return id.toString();
  }
  if (typeof id === "string" && /^\d{1,20}$/.test(id)) {
    const value = BigInt(id);
    if (value <= MAX_UINT64) return id;
  }
  throw new TypeError("Vector IDs must be unsigned 64-bit integers.");
}

function preserveIdArray(json, start) {
  let output = "[";
  let index = start + 1;
  while (index < json.length) {
    const char = json[index];
    if (char === "]") return { value: output + char, end: index + 1 };
    if (char === '"') {
      const itemStart = index++;
      while (index < json.length) {
        if (json[index] === "\\") index += 2;
        else if (json[index++] === '"') break;
      }
      output += json.slice(itemStart, index);
      continue;
    }
    if (/\d/.test(char)) {
      const itemStart = index;
      while (/\d/.test(json[index] || "")) index++;
      const token = json.slice(itemStart, index);
      output += BigInt(token) > MAX_SAFE_ID ? `"${token}"` : token;
      continue;
    }
    output += char;
    index++;
  }
  return { value: output, end: index };
}

function preserveMetadataIntegers(json, start) {
  let output = "";
  let index = start;
  let depth = 0;
  let inString = false;
  while (index < json.length) {
    const char = json[index];
    if (inString) {
      output += char;
      if (char === "\\" && index + 1 < json.length) output += json[++index];
      else if (char === '"') inString = false;
      index++;
      continue;
    }
    if (char === '"') { inString = true; output += char; index++; continue; }
    if (char === "{" || char === "[") { depth++; output += char; index++; continue; }
    if (char === "}" || char === "]") {
      output += char;
      index++;
      if (--depth === 0) return { value: output, end: index };
      continue;
    }
    if (char === "-" || /\d/.test(char)) {
      const begin = index++;
      while (/[0-9.eE+-]/.test(json[index] || "")) index++;
      const token = json.slice(begin, index);
      if (/^-?\d+$/.test(token) && (BigInt(token) > MAX_SAFE_ID || BigInt(token) < -MAX_SAFE_ID)) output += `"${token}"`;
      else output += token;
      continue;
    }
    output += char;
    index++;
  }
  return { value: output, end: index };
}

function preserveIdPrecision(json) {
  let output = "";
  let index = 0;
  while (index < json.length) {
    if (json[index] !== '"') {
      output += json[index++];
      continue;
    }
    const start = index++;
    while (index < json.length) {
      if (json[index] === "\\") index += 2;
      else if (json[index++] === '"') break;
    }
    const keyToken = json.slice(start, index);
    let key = "";
    try { key = JSON.parse(keyToken); } catch {}
    const isId = ["id", "src", "dst"].includes(key);
    if (isId || key === "ids" || key === "metadata") {
      let valueStart = index;
      while (/\s/.test(json[valueStart] || "")) valueStart++;
      if (json[valueStart] === ":") {
        valueStart++;
        while (/\s/.test(json[valueStart] || "")) valueStart++;
        if (key === "metadata" && (json[valueStart] === "{" || json[valueStart] === "[")) {
          const preserved = preserveMetadataIntegers(json, valueStart);
          output += `${json.slice(start, valueStart)}${preserved.value}`;
          index = preserved.end;
          continue;
        }
        if (key === "ids" && json[valueStart] === "[") {
          const preserved = preserveIdArray(json, valueStart);
          output += `${json.slice(start, valueStart)}${preserved.value}`;
          index = preserved.end;
          continue;
        }
        let valueEnd = valueStart;
        while (/\d/.test(json[valueEnd] || "")) valueEnd++;
        const token = json.slice(valueStart, valueEnd);
        const boundary = json[valueEnd];
        if (token && (!boundary || /[\s,}]/.test(boundary)) && BigInt(token) > MAX_SAFE_ID) {
          output += `${json.slice(start, valueStart)}"${token}"`;
          index = valueEnd;
          continue;
        }
      }
    }
    output += keyToken;
  }
  return output;
}

function scopeCollectionPath(path, collection) {
  if (!collection || collection === "default") return path;
  const enc = encodeURIComponent(collection);
  if (path === "/stats" || path.startsWith("/stats?")) {
    return `/api/collections/${enc}/${path.slice(1)}`;
  }
  if (path.startsWith("/api/") && !path.startsWith("/api/collections") && !path.startsWith("/api/admin/update")) {
    return `/api/collections/${enc}/${path.slice(5)}`;
  }
  return path;
}

/** Client for an nbase `nbased` HTTP server. Requires Node.js 18 or newer. */
export class NBaseClient {
  constructor({ url = "http://127.0.0.1:3000", apiKey, timeout = 30_000, fetchImpl = globalThis.fetch, collection = null } = {}) {
    if (typeof fetchImpl !== "function") {
      throw new TypeError("A fetch implementation is required (Node.js 18+)");
    }
    this.url = url.replace(/\/$/, "");
    this.apiKey = apiKey;
    this.timeout = timeout;
    this.fetch = fetchImpl;
    this.collectionName = collection && collection !== "default" ? String(collection) : null;
  }

  /** Return a client scoped to the given collection name. */
  collection(name) {
    if (typeof name !== "string" || !/^[A-Za-z0-9_-]{1,64}$/.test(name)) {
      throw new TypeError("Collection name must match [A-Za-z0-9_-]{1,64}.");
    }
    return new NBaseClient({
      url: this.url,
      apiKey: this.apiKey,
      timeout: this.timeout,
      fetchImpl: this.fetch,
      collection: name,
    });
  }

  async request(method, path, body, { responseType = "json", bodyType = "json" } = {}) {
    if (responseType !== "json" && responseType !== "text") throw new TypeError("responseType must be json or text.");
    const headers = { Accept: responseType === "text" ? "application/x-ndjson, text/plain" : "application/json" };
    if (this.apiKey) headers.Authorization = `Bearer ${this.apiKey}`;
    if (bodyType !== "json" && bodyType !== "ndjson") throw new TypeError("bodyType must be json or ndjson.");
    if (body !== undefined) headers["Content-Type"] = bodyType === "ndjson" ? "application/x-ndjson" : "application/json";
    const requestBody = body === undefined ? undefined : bodyType === "ndjson" ? body : stringifyBody(body);
    const scopedPath = scopeCollectionPath(path, this.collectionName);
    let response;
    try {
      response = await this.fetch(`${this.url}${scopedPath}`, {
        method,
        headers,
        body: requestBody,
        redirect: "error",
        signal: AbortSignal.timeout(this.timeout),
      });
    } catch (cause) {
      throw new NBaseError(cause.message || "Request failed", { cause });
    }
    const raw = await response.text();
    let payload = null;
    if (raw && (!response.ok || responseType === "json")) {
      try {
        payload = JSON.parse(preserveIdPrecision(raw));
      } catch (cause) {
        if (response.ok) throw new NBaseError("Server returned invalid JSON", { status: response.status, cause });
        payload = { error: raw };
      }
    }
    if (!response.ok) {
      const message = payload?.error ?? payload?.message ?? `HTTP ${response.status}`;
      throw new NBaseError(message, { status: response.status, payload });
    }
    return responseType === "text" ? raw : payload;
  }

  listCollections() {
    return this.request("GET", "/api/collections");
  }

  getCollection(name) {
    if (typeof name !== "string" || !/^[A-Za-z0-9_-]{1,64}$/.test(name)) {
      throw new TypeError("Collection name must match [A-Za-z0-9_-]{1,64}.");
    }
    return this.request("GET", `/api/collections/${encodeURIComponent(name)}`);
  }

  createCollection({ name, dim, kind, metric = "cosine", cacheSize } = {}) {
    if (typeof name !== "string" || !/^[A-Za-z0-9_-]{1,64}$/.test(name)) {
      throw new TypeError("Collection name must match [A-Za-z0-9_-]{1,64}.");
    }
    if (kind !== undefined && kind !== "vector" && kind !== "table") {
      throw new TypeError(`Invalid collection kind: ${kind}`);
    }
    const effectiveDim = (dim === undefined && kind === "table") ? 0 : dim;
    if (!Number.isInteger(effectiveDim) || effectiveDim < 0 || effectiveDim > 65536) {
      throw new RangeError("dim must be an integer in 0..65536.");
    }
    if (kind === "table" && effectiveDim !== 0) {
      throw new RangeError("Table collections require dim === 0.");
    }
    if (kind === "vector" && effectiveDim === 0) {
      throw new RangeError("Vector collections require dim >= 1.");
    }
    if (effectiveDim > 0 && !VALID_METRICS.has(metric)) {
      throw new TypeError(`Invalid metric: ${metric}`);
    }
    const body = { name, dim: effectiveDim };
    if (kind !== undefined) body.kind = kind;
    if (effectiveDim > 0) body.metric = metric;
    if (cacheSize !== undefined) {
      if (!Number.isInteger(cacheSize) || cacheSize < 0) {
        throw new RangeError("cacheSize must be a non-negative integer.");
      }
      body.cacheSize = cacheSize;
    }
    return this.request("POST", "/api/collections", body);
  }

  createTable(name) {
    return this.createCollection({ name, dim: 0, kind: "table" });
  }

  deleteCollection(name) {
    if (typeof name !== "string" || !/^[A-Za-z0-9_-]{1,64}$/.test(name)) {
      throw new TypeError("Collection name must match [A-Za-z0-9_-]{1,64}.");
    }
    if (name === "default") {
      throw new TypeError("Cannot delete the default collection.");
    }
    return this.request("DELETE", `/api/collections/${encodeURIComponent(name)}`);
  }

  async collectionExists(name) {
    try {
      await this.getCollection(name);
      return true;
    } catch (err) {
      if (err instanceof NBaseError && err.status === 404) return false;
      throw err;
    }
  }

  async ensureCollection({ name, dim, kind, metric = "cosine", cacheSize } = {}) {
    try {
      return await this.getCollection(name);
    } catch (err) {
      if (err instanceof NBaseError && err.status === 404) {
        return this.createCollection({ name, dim, kind, metric, cacheSize });
      }
      throw err;
    }
  }

  ensureTable(name) {
    return this.ensureCollection({ name, dim: 0, kind: "table" });
  }

  _requireNamedCollection() {
    if (!this.collectionName || this.collectionName === "default") {
      throw new TypeError("Table rows API requires selecting a named table collection via client.collection(name).");
    }
  }

  upsertRow(pk, fields = {}, { ttlSec, ifAbsent, ifMatch, atomicInc, replaceAll } = {}) {
    this._requireNamedCollection();
    validateRowPk(pk);
    const body = { pk };
    if (fields !== undefined && fields !== null) {
      validateMetadataObject(fields, "fields");
      body.fields = fields;
    }
    if (ttlSec !== undefined) {
      if (!Number.isInteger(ttlSec) || ttlSec < -1) {
        throw new RangeError("ttlSec must be an integer >= -1.");
      }
      body.ttl_sec = ttlSec;
    }
    if (ifAbsent !== undefined) {
      if (typeof ifAbsent !== "boolean") throw new TypeError("ifAbsent must be a boolean.");
      body.if_absent = ifAbsent;
    }
    if (ifMatch !== undefined && ifMatch !== null) {
      if (typeof ifMatch !== "object" || Array.isArray(ifMatch) || typeof ifMatch.key !== "string" || !ifMatch.key || !Object.hasOwn(ifMatch, "value")) {
        throw new TypeError("ifMatch must be an object with non-empty string key and value.");
      }
      validateMetadataObject({ [ifMatch.key]: ifMatch.value }, "ifMatch");
      body.if_match = { key: ifMatch.key, value: ifMatch.value };
    }
    if (atomicInc !== undefined && atomicInc !== null) {
      validateMetadataObject(atomicInc, "atomicInc");
      for (const [k, v] of Object.entries(atomicInc)) {
        if (typeof v !== "number" && typeof v !== "bigint") {
          throw new TypeError(`atomicInc.${k} must be numeric.`);
        }
      }
      body.atomic_inc = atomicInc;
    }
    if (replaceAll !== undefined) {
      if (typeof replaceAll !== "boolean") throw new TypeError("replaceAll must be a boolean.");
      body.replace_all = replaceAll;
    }
    return this.request("POST", "/api/rows/upsert", body);
  }

  getRow(pk) {
    this._requireNamedCollection();
    validateRowPk(pk);
    return this.request("GET", `/api/rows/${encodeURIComponent(pk)}`);
  }

  deleteRow(pk) {
    this._requireNamedCollection();
    validateRowPk(pk);
    return this.request("DELETE", `/api/rows/${encodeURIComponent(pk)}`);
  }

  listRows({ limit, offset, sortBy, sortDesc } = {}) {
    this._requireNamedCollection();
    const qs = new URLSearchParams();
    if (limit !== undefined) {
      if (!Number.isInteger(limit) || limit < 0 || limit > 1000) throw new RangeError("limit must be an integer in 0..1000.");
      qs.set("limit", String(limit));
    }
    if (offset !== undefined) {
      if (!Number.isInteger(offset) || offset < 0) throw new RangeError("offset must be a non-negative integer.");
      qs.set("offset", String(offset));
    }
    if (sortBy !== undefined && sortBy !== null) {
      if (typeof sortBy !== "string" || !sortBy) throw new TypeError("sortBy must be a non-empty string.");
      qs.set("sort_by", sortBy);
    }
    if (sortDesc !== undefined) {
      if (typeof sortDesc !== "boolean") throw new TypeError("sortDesc must be a boolean.");
      qs.set("sort_desc", sortDesc ? "true" : "false");
    }
    const q = qs.toString();
    return this.request("GET", q ? `/api/rows?${q}` : "/api/rows");
  }

  queryRows({ filter, sortBy, sortDesc, limit, offset } = {}) {
    this._requireNamedCollection();
    const body = {};
    if (filter !== undefined && filter !== null) {
      validateMetadataFilter(filter);
      body.filter = filter;
    }
    if (sortBy !== undefined && sortBy !== null) {
      if (typeof sortBy !== "string" || !sortBy) throw new TypeError("sortBy must be a non-empty string.");
      body.sort_by = sortBy;
    }
    if (sortDesc !== undefined) {
      if (typeof sortDesc !== "boolean") throw new TypeError("sortDesc must be a boolean.");
      body.sort_desc = sortDesc;
    }
    if (limit !== undefined) {
      if (!Number.isInteger(limit) || limit < 0 || limit > 1000) throw new RangeError("limit must be an integer in 0..1000.");
      body.limit = limit;
    }
    if (offset !== undefined) {
      if (!Number.isInteger(offset) || offset < 0) throw new RangeError("offset must be a non-negative integer.");
      body.offset = offset;
    }
    return this.request("POST", "/api/rows/query", body);
  }

  sweepExpired() {
    this._requireNamedCollection();
    return this.request("POST", "/api/admin/sweep", {});
  }

  health() { return this.request("GET", "/health"); }
  stats() { return this.request("GET", "/stats"); }

  add(id, vector, { metadata, text } = {}) {
    validateVector(vector);
    if (metadata !== undefined && metadata !== null) validateMetadataObject(metadata);
    validateText(text);
    return this.request("POST", "/api/vectors", {
      id: normalizeId(id), vector,
      ...(metadata === undefined ? {} : { metadata }),
      ...(text === undefined ? {} : { text }),
    });
  }

  upsert(id, vector, { metadata, text } = {}) {
    validateVector(vector);
    if (metadata !== undefined && metadata !== null) validateMetadataObject(metadata);
    validateText(text);
    return this.request("POST", "/api/vectors/upsert", {
      id: normalizeId(id), vector,
      ...(metadata === undefined ? {} : { metadata }),
      ...(text === undefined ? {} : { text }),
    });
  }

  patch(id, { vector, metadata, text, replaceMetadata } = {}) {
    if (vector !== undefined) validateVector(vector);
    if (metadata !== undefined && metadata !== null) validateMetadataObject(metadata);
    validateText(text);
    if (vector === undefined && metadata === undefined && text === undefined) throw new TypeError("Provide at least one of vector, metadata, or text to patch.");
    if (replaceMetadata !== undefined && typeof replaceMetadata !== "boolean") throw new TypeError("replaceMetadata must be a boolean.");
    if (replaceMetadata && metadata === undefined) throw new TypeError("replaceMetadata requires a metadata value.");
    const item = {
      id: normalizeId(id),
      ...(vector === undefined ? {} : { vector }),
      ...(metadata === undefined ? {} : { metadata }),
      ...(text === undefined ? {} : { text }),
      ...(replaceMetadata === undefined ? {} : { replaceMetadata }),
    };
    return this.request("PATCH", "/api/vectors/patch", { items: [item] });
  }

  patchMany(items) {
    if (!Array.isArray(items) || items.length === 0) throw new TypeError("patchMany requires a non-empty array of patch items.");
    if (items.length > 100000) throw new RangeError("patchMany accepts at most 100,000 items.");
    const normalized = items.map((item, index) => {
      if (!item || typeof item !== "object" || Array.isArray(item)) throw new TypeError(`patchMany item ${index} must be an object.`);
      if (item.vector === undefined && item.metadata === undefined && item.text === undefined) throw new TypeError(`patchMany item ${index} must include vector, metadata, or text.`);
      if (item.replaceMetadata !== undefined && typeof item.replaceMetadata !== "boolean") throw new TypeError(`patchMany item ${index} replaceMetadata must be a boolean.`);
      if (item.replaceMetadata && item.metadata === undefined) throw new TypeError(`patchMany item ${index} replaceMetadata requires metadata.`);
      if (item.vector !== undefined) validateVector(item.vector, `items[${index}].vector`);
      if (item.metadata !== undefined && item.metadata !== null) validateMetadataObject(item.metadata, `items[${index}].metadata`);
      validateText(item.text, `items[${index}].text`);
      return {
        id: normalizeId(item.id),
        ...(item.vector === undefined ? {} : { vector: item.vector }),
        ...(item.metadata === undefined ? {} : { metadata: item.metadata }),
        ...(item.text === undefined ? {} : { text: item.text }),
        ...(item.replaceMetadata === undefined ? {} : { replaceMetadata: item.replaceMetadata }),
      };
    });
    return this.request("PATCH", "/api/vectors/patch", { items: normalized });
  }

  addMany(vectors, { upsert = false, threads } = {}) {
    if (!Array.isArray(vectors) || vectors.length === 0 || vectors.length > 100000) throw new RangeError("addMany requires an array of 1 to 100,000 vector records.");
    if (typeof upsert !== "boolean") throw new TypeError("upsert must be a boolean.");
    if (threads !== undefined && (!Number.isInteger(threads) || threads < 0 || threads > 64)) throw new RangeError("threads must be an integer in 0..64.");
    let dimension = null;
    const normalized = vectors.map((record, index) => {
      if (!record || typeof record !== "object" || Array.isArray(record)) throw new TypeError(`vectors[${index}] must be an object.`);
      validateVector(record.vector, `vectors[${index}].vector`);
      if (dimension === null) dimension = record.vector.length;
      else if (record.vector.length !== dimension) throw new RangeError(`vectors[${index}] has a different vector dimension.`);
      if (record.metadata !== undefined && record.metadata !== null) validateMetadataObject(record.metadata, `vectors[${index}].metadata`);
      validateText(record.text, `vectors[${index}].text`);
      return { ...record, id: normalizeId(record.id) };
    });
    return this.request("POST", upsert ? "/api/vectors/upsert" : "/api/vectors", {
      vectors: normalized,
      ...(threads === undefined ? {} : { threads }),
    });
  }

  get(id, { includeVector = true, includeMetadata = true, includeText = false } = {}) {
    for (const [name, value] of Object.entries({ includeVector, includeMetadata, includeText })) {
      if (typeof value !== "boolean") throw new TypeError(`${name} must be a boolean.`);
    }
    const query = new URLSearchParams({
      includeVector: String(includeVector),
      includeMetadata: String(includeMetadata),
      includeText: String(includeText),
    });
    return this.request("GET", `/api/vectors/${encodeURIComponent(normalizeId(id))}?${query}`);
  }

  getMany(ids, { includeVectors = true, includeMetadata = true, includeText = false } = {}) {
    validateBatch(ids, "getMany", 100000);
    validateSearchOptions({ includeVectors, includeMetadata, includeText });
    return this.request("POST", "/api/vectors/get", { ids: ids.map(normalizeId), includeVectors, includeMetadata, includeText });
  }

  exists(id) { return this.request("GET", `/api/vectors/${encodeURIComponent(normalizeId(id))}/exists`); }
  existsMany(ids) {
    if (!Array.isArray(ids)) throw new TypeError("existsMany expects an array of vector IDs.");
    if (ids.length > 100000) throw new RangeError("existsMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/exists", { ids: ids.map(normalizeId) });
  }

  delete(id) { return this.request("DELETE", `/api/vectors/${encodeURIComponent(normalizeId(id))}`); }
  deleteMany(ids) {
    if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("deleteMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/delete", { ids: ids.map(normalizeId) });
  }
  deleteByFilter(filters) {
    validateMetadataFilter(filters, { allowEmpty: false });
    return this.request("POST", "/api/vectors/delete", { filters });
  }

  count(filters) {
    if (filters !== undefined && filters !== null) validateMetadataFilter(filters);
    return filters === undefined || filters === null
      ? this.request("GET", "/api/vectors/count")
      : this.request("POST", "/api/vectors/count", { filters });
  }

  search(query, k = 10, options = {}) {
    validateVector(query, "query"); validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search", { ...options, query, k });
  }

  searchMetadata(filters, options = {}) {
    validateMetadataFilter(filters);
    const { offset = 0, limit = 100, includeVectors = false, includeMetadata = true, includeText = false } = options;
    if (typeof offset === "bigint") {
      if (offset < 0n || offset > MAX_UINT64) throw new RangeError("searchMetadata offset must be an unsigned 64-bit integer.");
    } else if (!Number.isSafeInteger(offset) || offset < 0) {
      throw new RangeError("searchMetadata offset must be a non-negative integer.");
    }
    if (!Number.isInteger(limit) || limit < 1 || limit > 10000) throw new RangeError("searchMetadata limit must be an integer in 1..10000.");
    validateSearchOptions({ includeVectors, includeMetadata, includeText });
    return this.request("POST", "/api/search/metadata", { filters, offset, limit, includeVectors, includeMetadata, includeText });
  }

  searchBatch(queries, k = 10, options = {}) {
    validateBatch(queries, "searchBatch", 10000);
    validateK(k); queries.forEach((query, index) => validateVector(query, `queries[${index}]`));
    validateSearchOptions(options);
    return this.request("POST", "/api/search/batch", { ...options, queries, k });
  }

  searchSimilar(ids, k = 10, options = {}) {
    if (!Array.isArray(ids) || ids.length === 0 || ids.length > 1000) throw new RangeError("searchSimilar requires 1 to 1,000 vector IDs.");
    validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/similar", { ...options, ids: ids.map(normalizeId), k });
  }

  searchRadius(query, maxDistance, options = {}) {
    validateVector(query, "query"); validateMaxDistance(maxDistance);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/radius", { ...options, query, maxDistance });
  }

  searchRadiusBatch(queries, maxDistance, options = {}) {
    validateBatch(queries, "searchRadiusBatch", 10000);
    queries.forEach((query, index) => validateVector(query, `queries[${index}]`)); validateMaxDistance(maxDistance);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/radius/batch", { ...options, queries, maxDistance });
  }

  searchText(query, k = 10, options = {}) {
    if (typeof query !== "string") throw new TypeError("query must be a string."); validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/text", { ...options, query, k });
  }

  searchTextBatch(queries, k = 10, options = {}) {
    validateBatch(queries, "searchTextBatch", 1000);
    if (queries.some((query) => typeof query !== "string")) throw new TypeError("searchTextBatch queries must be strings.");
    validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/text/batch", { ...options, queries, k });
  }

  searchHybrid(query, text, k = 10, options = {}) {
    if (query !== undefined && query !== null) validateVector(query, "query");
    if (text !== undefined && text !== null && typeof text !== "string") throw new TypeError("text must be a string or null.");
    if ((query === undefined || query === null) && (!text || !text.length)) throw new TypeError("Provide a query vector or non-empty text.");
    validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/hybrid", { ...options, query, text, k });
  }

  searchHybridBatch(queries, k = 10, options = {}) {
    validateBatch(queries, "searchHybridBatch", 1000);
    if (queries.some((query) => !query || typeof query !== "object" || Array.isArray(query))) throw new TypeError("searchHybridBatch queries must be objects.");
    queries.forEach((query, index) => {
      if (query.query !== undefined && query.query !== null) validateVector(query.query, `queries[${index}].query`);
      if (query.text !== undefined && query.text !== null && typeof query.text !== "string") throw new TypeError(`queries[${index}].text must be a string or null.`);
      if ((query.query === undefined || query.query === null) && (!query.text || !query.text.length)) throw new TypeError(`queries[${index}] needs a vector or non-empty text.`);
    });
    validateK(k);
    validateSearchOptions(options);
    return this.request("POST", "/api/search/hybrid/batch", { ...options, queries, k });
  }

  searchRelationships(options = {}) { validateSearchOptions(options); return this.request("POST", "/api/search/relationships", options); }
  searchCommunities(options = {}) { validateSearchOptions(options); return this.request("POST", "/api/search/communities", options); }

  distance(query, vectors, { metric } = {}) {
    validateVector(query, "query");
    if (!Array.isArray(vectors) || vectors.length > 10000) throw new RangeError("distance accepts at most 10,000 vectors.");
    vectors.forEach((vector, index) => {
      validateVector(vector, `vectors[${index}]`);
      if (vector.length !== query.length) throw new RangeError(`vectors[${index}] must match query dimension ${query.length}.`);
    });
    if (metric !== undefined && !VALID_METRICS.has(metric)) throw new TypeError("metric is not supported.");
    return this.request("POST", "/api/distance", { query, vectors, ...(metric === undefined ? {} : { metric }) });
  }

  rerank(candidates, options = {}) {
    if (!Array.isArray(candidates) || candidates.length > 10000) throw new RangeError("rerank accepts at most 10,000 candidates.");
    const method = options.method ?? options.rerankingMethod ?? options.rerankMethod;
    const lambda = options.lambda ?? options.rerankLambda;
    const weights = options.weights ?? options.rerankWeights;
    const k = options.k;
    if (method !== undefined && !["standard", "diversity", "weighted"].includes(method)) throw new TypeError("method must be standard, diversity, or weighted.");
    if (lambda !== undefined && (typeof lambda !== "number" || !Number.isFinite(lambda) || lambda < 0 || lambda > 1)) throw new RangeError("lambda must be a finite number in [0, 1].");
    if (k !== undefined) validateK(k);
    if (weights !== undefined) {
      if (!weights || typeof weights !== "object" || Array.isArray(weights) || Object.keys(weights).length > 1024) throw new TypeError("weights must be an object with at most 1,024 entries.");
      for (const [key, value] of Object.entries(weights)) {
        if (!key || typeof value !== "number" || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38) throw new TypeError(`weights.${key} must be a finite float32 value with a non-empty key.`);
      }
    }
    const normalized = candidates.map((candidate, index) => {
      if (!candidate || typeof candidate !== "object" || Array.isArray(candidate)) throw new TypeError(`rerank candidate ${index} must be an object.`);
      validateMaxDistance(candidate.distance, `candidates[${index}].distance`);
      return { ...candidate, id: normalizeId(candidate.id) };
    });
    return this.request("POST", "/api/rerank", { ...options, candidates: normalized });
  }

  save() { return this.request("POST", "/api/admin/save", {}); }
  checkpoint() { return this.request("POST", "/api/admin/checkpoint", {}); }
  compact() { return this.request("POST", "/api/admin/compact", {}); }
  rebuild() { return this.request("POST", "/api/admin/rebuild", {}); }

  configureCache({ maxEntries, clear = false } = {}) {
    if (maxEntries !== undefined && (!Number.isInteger(maxEntries) || maxEntries < 0 || maxEntries > 0xffffffff)) {
      throw new RangeError("maxEntries must be an integer in 0..4294967295.");
    }
    if (typeof clear !== "boolean") throw new TypeError("clear must be a boolean.");
    return this.request("POST", "/api/admin/cache", {
      ...(maxEntries === undefined ? {} : { max_entries: maxEntries }), clear,
    });
  }

  setCacheCapacity(maxEntries) { return this.configureCache({ maxEntries }); }
  clearCache() { return this.configureCache({ clear: true }); }

  setMetadata(id, metadata, { update = false } = {}) {
    if (typeof update !== "boolean") throw new TypeError("update must be a boolean.");
    validateMetadataObject(metadata);
    return this.request(update ? "PATCH" : "POST", "/api/vectors/metadata", {
      items: [{ id: normalizeId(id), metadata }],
    });
  }

  setMetadataMany(items, { update = false } = {}) {
    if (typeof update !== "boolean") throw new TypeError("update must be a boolean.");
    if (!Array.isArray(items) || items.length === 0 || items.length > 100000) throw new RangeError("setMetadataMany requires 1 to 100,000 items.");
    const normalized = items.map((item, index) => {
      if (!item || typeof item !== "object" || Array.isArray(item)) throw new TypeError(`Metadata item ${index} must be an object.`);
      validateMetadataObject(item.metadata, `items[${index}].metadata`);
      return { id: normalizeId(item.id), metadata: item.metadata };
    });
    return this.request(update ? "PATCH" : "POST", "/api/vectors/metadata", { items: normalized });
  }

  getMetadataMany(ids) {
    if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("getMetadataMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/metadata/get", { ids: ids.map(normalizeId) });
  }

  deleteMetadataMany(ids) {
    if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("deleteMetadataMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/metadata/delete", { ids: ids.map(normalizeId) });
  }

  getMetadata(id) { return this.request("GET", `/api/vectors/${encodeURIComponent(normalizeId(id))}/metadata`); }
  deleteMetadata(id) { return this.request("DELETE", `/api/vectors/${encodeURIComponent(normalizeId(id))}/metadata`); }
  getText(id) { return this.request("GET", `/api/vectors/${encodeURIComponent(normalizeId(id))}/text`); }
  setText(id, text) {
    if (typeof text !== "string") throw new TypeError("text must be a string.");
    return this.request("POST", "/api/vectors/text", { items: [{ id: normalizeId(id), text }] });
  }
  deleteText(id) { return this.request("DELETE", `/api/vectors/${encodeURIComponent(normalizeId(id))}/text`); }

  setTextMany(items) {
    if (!Array.isArray(items) || items.length === 0 || items.length > 100000) throw new RangeError("setTextMany requires 1 to 100,000 items.");
    const normalized = items.map((item, index) => {
      if (!item || typeof item !== "object" || Array.isArray(item) || typeof item.text !== "string") throw new TypeError(`Text item ${index} must contain a string text field.`);
      return { id: normalizeId(item.id), text: item.text };
    });
    return this.request("POST", "/api/vectors/text", { items: normalized });
  }

  getTextMany(ids) {
    if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("getTextMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/text/get", { ids: ids.map(normalizeId) });
  }

  deleteTextMany(ids) {
    if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("deleteTextMany accepts at most 100,000 IDs.");
    return this.request("POST", "/api/vectors/text/delete", { ids: ids.map(normalizeId) });
  }

  async exportNdjson({ ids, filters, includeVectors = true, includeMetadata = true, includeText = true } = {}) {
    validateSearchOptions({ filters, includeVectors, includeMetadata, includeText });
    const body = { includeVectors, includeMetadata, includeText };
    if (ids !== undefined) {
      if (!Array.isArray(ids) || ids.length > 100000) throw new RangeError("exportNdjson accepts at most 100,000 IDs.");
      body.ids = ids.map(normalizeId);
    }
    if (filters !== undefined) body.filters = filters;
    return this.request("POST", "/api/vectors/export", body, { responseType: "text" });
  }

  async exportVectors(options = {}) {
    const raw = await this.exportNdjson(options);
    return raw.split(/\r?\n/).filter(Boolean).map((line) => {
      try { return JSON.parse(preserveIdPrecision(line)); }
      catch (cause) { throw new NBaseError("Server returned invalid NDJSON", { cause }); }
    });
  }

  async importNdjson(ndjson, { upsert = false, threads } = {}) {
    if (typeof ndjson !== "string") throw new TypeError("importNdjson expects an NDJSON string.");
    if (typeof upsert !== "boolean") throw new TypeError("upsert must be a boolean.");
    if (threads !== undefined && (!Number.isInteger(threads) || threads < 0 || threads > 64)) throw new RangeError("threads must be an integer in 0..64.");
    const count = ndjson.split("\n").filter((line) => line.replace(/^[ \t\r]+|[ \t\r]+$/g, "").length > 0).length;
    if (count > 10000) throw new RangeError("importNdjson accepts at most 10,000 records per request.");
    const query = new URLSearchParams();
    if (upsert) query.set("upsert", "true");
    if (threads !== undefined) query.set("threads", String(threads));
    const queryString = query.toString();
    const path = `/api/vectors/import${queryString ? `?${queryString}` : ""}`;
    const result = await this.request("POST", path, ndjson, { responseType: "json", bodyType: "ndjson" });
    if (result?.success !== true || result.imported !== count) throw new NBaseError(`Server imported ${result?.imported ?? 0} of ${count} NDJSON records.`, { payload: result });
    return result;
  }

  importVectors(records, options = {}) {
    if (!Array.isArray(records) || records.length > 10000) throw new RangeError("importVectors accepts at most 10,000 records per request.");
    const lines = records.map((record, index) => {
      if (!record || typeof record !== "object" || Array.isArray(record)) throw new TypeError(`importVectors record ${index} must be an object.`);
      const id = normalizeId(record.id);
      const vector = record.vector;
      if (!Array.isArray(vector) || vector.length === 0 || vector.some((value) => typeof value !== "number" || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38)) throw new TypeError(`importVectors record ${index} needs a non-empty float32 vector.`);
      if (index > 0 && vector.length !== records[0].vector.length) throw new RangeError(`importVectors record ${index} has a different vector dimension.`);
      if (record.metadata !== undefined) {
        const metadata = record.metadata;
        if (!metadata || typeof metadata !== "object" || Array.isArray(metadata)) throw new TypeError(`importVectors record ${index} metadata must be an object.`);
        validateMetadataObject(metadata, `importVectors record ${index} metadata`);
      }
      if (record.text !== undefined && record.text !== null && typeof record.text !== "string") throw new TypeError(`importVectors record ${index} text must be a string or null.`);
      return stringifyBody({ ...record, id });
    });
    return this.importNdjson(lines.join("\n"), options);
  }

  // -- agent memory & MCP --------------------------------------------------

  _memoryFilter(category = "", agentId = "") {
    const filters = { kind: "agent_memory" };
    if (category) filters.category = category;
    if (agentId) filters.agent_id = agentId;
    return filters;
  }

  remember(id, text, { vector, category = "", agentId = "", metadata } = {}) {
    if (typeof text !== "string" || text.length === 0) throw new TypeError("text must be a non-empty string.");
    if (vector !== undefined && vector !== null) {
      const meta = metadata && typeof metadata === "object" && !Array.isArray(metadata) ? { ...metadata } : {};
      meta.kind = "agent_memory";
      if (category) meta.category = category;
      if (agentId) meta.agent_id = agentId;
      return this.upsert(id, vector, { metadata: meta, text });
    }
    return this.setText(id, text);
  }

  recall(query, { vector, k = 5, category = "", agentId = "", ...options } = {}) {
    if (typeof query !== "string" || query.length === 0) throw new TypeError("query must be a non-empty string.");
    const opts = {
      ...options,
      filters: this._memoryFilter(category, agentId),
      includeMetadata: options.includeMetadata ?? true,
      includeText: options.includeText ?? true,
    };
    if (vector !== undefined && vector !== null) {
      return this.searchHybrid(vector, query, k, { alpha: 0.5, rrfK: 60, ...opts });
    }
    return this.searchText(query, k, opts);
  }

  listMemories({ limit = 20, offset = 0, category = "", agentId = "" } = {}) {
    return this.searchMetadata(this._memoryFilter(category, agentId), {
      limit,
      offset,
      includeMetadata: true,
      includeText: true,
    });
  }

  forget(id) {
    return this.delete(id);
  }

  mcpConfig({ command = "nbase-mcp", serverName = "nbase" } = {}) {
    const args = ["--url", this.url];
    if (this.apiKey) args.push("--api-key", this.apiKey);
    return { mcpServers: { [serverName]: { command, args } } };
  }
}

export default NBaseClient;
