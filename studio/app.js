(() => {
  const $ = (selector) => document.querySelector(selector);
  let storageUnavailable = false;
  function readLocalStorage(key, fallback = '') { try { return localStorage.getItem(key) ?? fallback; } catch { storageUnavailable = true; return fallback; } }
  function loadConnectionProfiles() { try { const profiles = JSON.parse(readLocalStorage('nbase-studio-profiles', '[]')); return Array.isArray(profiles) ? profiles.filter((item) => item && typeof item.id === 'string' && typeof item.name === 'string' && typeof item.base === 'string').map(({ id, name, base }) => ({ id, name, base })).slice(0, 20) : []; } catch { return []; } }
  function readSessionKey() { try { return sessionStorage.getItem('nbase-studio-key'); } catch { return null; } }
  function profileSessionKeyName(id) { return `nbase-studio-profile-key-${id}`; }
  function readProfileSessionKey(id) { try { return sessionStorage.getItem(profileSessionKeyName(id)); } catch { storageUnavailable = true; return null; } }
  function writeProfileSessionKey(id, key) {
    try {
      const storageKey = profileSessionKeyName(id);
      if (key) { sessionStorage.setItem(storageKey, key); if (sessionStorage.getItem(storageKey) !== key) throw new Error('Session value did not persist.'); }
      else { sessionStorage.removeItem(storageKey); if (sessionStorage.getItem(storageKey) != null) throw new Error('Session value could not be removed.'); }
      return true;
    } catch { storageUnavailable = true; return false; }
  }
  function migrateLegacyKey() {
    const legacyKey = readLocalStorage('nbase-studio-key');
    if (legacyKey == null) return;
    try { if (sessionStorage.getItem('nbase-studio-key') == null) sessionStorage.setItem('nbase-studio-key', legacyKey); localStorage.removeItem('nbase-studio-key'); } catch { storageUnavailable = true; }
  }
  migrateLegacyKey();
  function validateMetadataKeys(metadata) { for (const key of Object.keys(metadata)) if (!key || ['__proto__', 'constructor', 'prototype'].includes(key)) throw new Error(`Metadata key “${key}” is not supported.`); }
  function validateRerankWeights(weights) {
    if (!weights || Array.isArray(weights) || typeof weights !== 'object' || !Object.keys(weights).length) throw new Error('Rerank weights must be a non-empty JSON object.');
    if (Object.keys(weights).length > 1024) throw new Error('Rerank weights can include at most 1,024 fields.');
    for (const [field, weight] of Object.entries(weights)) { if (!field || typeof weight !== 'number' || !Number.isFinite(weight)) throw new Error('Rerank weights must map field names to finite numbers.'); }
  }
  function rejectDuplicateJsonKeys(json) {
    let index = 0;
    const whitespace = () => { while (json[index] === ' ' || json[index] === '\t' || json[index] === '\n' || json[index] === '\r') index++; };
    const stringToken = () => {
      const start = index++;
      while (index < json.length) { if (json[index] === '\\') index += 2; else if (json[index++] === '"') break; }
      return JSON.parse(json.slice(start, index));
    };
    const value = () => {
      whitespace();
      if (json[index] === '{') {
        index++; whitespace(); const keys = new Set();
        if (json[index] === '}') { index++; return; }
        while (index < json.length) {
          whitespace();
          if (json[index] !== '"') throw new SyntaxError('Expected an object key.');
          const key = stringToken(); if (keys.has(key)) throw new SyntaxError(`Duplicate JSON key “${key}”.`); keys.add(key);
          whitespace(); if (json[index++] !== ':') throw new SyntaxError('Expected a colon after an object key.');
          value(); whitespace(); const separator = json[index++]; if (separator === '}') return; if (separator !== ',') throw new SyntaxError('Expected a comma between object fields.');
        }
        throw new SyntaxError('Unterminated JSON object.');
      }
      if (json[index] === '[') {
        index++; whitespace(); if (json[index] === ']') { index++; return; }
        while (index < json.length) { value(); whitespace(); const separator = json[index++]; if (separator === ']') return; if (separator !== ',') throw new SyntaxError('Expected a comma between array items.'); }
        throw new SyntaxError('Unterminated JSON array.');
      }
      if (json[index] === '"') { stringToken(); return; }
      const start = index; while (index < json.length && !/[ ,\t\r\n\]}]/.test(json[index])) index++;
      if (start === index) throw new SyntaxError('Expected a JSON value.');
      JSON.parse(json.slice(start, index));
    };
    value(); whitespace(); if (index !== json.length) throw new SyntaxError('Unexpected data after JSON value.');
  }
  function parseUserJson(json) { rejectDuplicateJsonKeys(json); return JSON.parse(json); }
  function trimJsonWhitespace(value) { return value.replace(/^[ \t\r]+|[ \t\r]+$/g, ''); }
  async function readResponseText(response, maxBytes = 64 * 1024 * 1024, signal = undefined) {
    const throwIfAborted = () => { if (signal?.aborted) throw signal.reason instanceof Error ? signal.reason : new DOMException('The operation was aborted.', 'AbortError'); };
    const responseLimitError = () => { const error = new Error(`Response exceeds Studio’s ${formatBytes(maxBytes)} limit.`); error.responseTooLarge = true; return error; };
    throwIfAborted();
    const declaredLength = Number(response.headers.get('content-length'));
    if (Number.isFinite(declaredLength) && declaredLength > maxBytes) { await response.body?.cancel(); throw responseLimitError(); }
    if (!response.body) { throwIfAborted(); return ''; }
    const reader = response.body.getReader(); const decoder = new TextDecoder('utf-8', { fatal: true }); let text = ''; let received = 0;
    const abortRead = () => { reader.cancel(signal?.reason).catch(() => {}); };
    if (signal?.aborted) abortRead(); else signal?.addEventListener('abort', abortRead, { once: true });
    try {
      while (true) {
        const { value, done } = await reader.read(); throwIfAborted(); if (done) break;
        received += value.byteLength;
        if (received > maxBytes) { await reader.cancel(); throw responseLimitError(); }
        text += decoder.decode(value, { stream: true });
      }
      return text + decoder.decode();
    } finally { signal?.removeEventListener('abort', abortRead); reader.releaseLock(); }
  }
  const state = { base: readLocalStorage('nbase-studio-url') || window.location.origin, key: readSessionKey(), profiles: loadConnectionProfiles(), activeProfileId: '', collections: [], activeCollection: readLocalStorage('nbase-studio-collection') || 'default', stats: null, telemetryHistory: [], activeTask: null, overviewRequest: 0, vectorRequest: 0, searchRequest: 0, searchController: null, graphRequest: 0, graphController: null, batchRequest: 0, batchController: null, apiExplorerRequest: 0, apiExplorerController: null, apiResponseRaw: '', apiResponsePretty: false, editRequest: 0, connectionGeneration: 0, settingsRequest: 0, offset: 0, limit: 6, total: 0, results: [], selectedIds: new Set(), editingRecord: null, editingMetadataRaw: '', searchMode: 'vector', searchOffset: 0, searchTotal: 0, searchLimit: 100, metrics: null, graphMode: 'relationships', filterTimer: null, filterDeleteTimer: null, filterDeleteRequest: 0, filterDeleteController: null, includeMetadata: false, includeText: false, toastTimer: null, communityGroups: [], communityCount: 0, communityPage: 0, communityIdPages: new Map(), toolMode: 'distance', toolRequest: 0, toolController: null };
  const searchButtonLabel = (mode) => mode === 'text' ? 'Search text' : mode === 'hybrid' ? 'Hybrid search' : mode === 'metadata' ? 'Find records' : mode === 'radius' ? 'Radius search' : 'Search vectors';
  const matchingProfiles = state.profiles.filter((profile) => profile.base === state.base);
  state.activeProfileId = matchingProfiles.length === 1 ? matchingProfiles[0].id : '';
  const requestAt = async (base, key, path, options = {}) => {
    const { responseType = 'json', ...requestOptions } = options;
    const headers = { ...(requestOptions.body ? { 'Content-Type': 'application/json' } : {}), ...(key ? { Authorization: `Bearer ${key}` } : {}), ...requestOptions.headers };
    const response = await fetch(`${base.replace(/\/$/, '')}${path}`, { ...requestOptions, headers, credentials: 'include', redirect: 'error' });
    const text = await readResponseText(response, response.ok ? 64 * 1024 * 1024 : 1024 * 1024, requestOptions.signal);
    let body;
    if (responseType === 'text' || responseType === 'raw') body = text;
    else { try { body = text ? JSON.parse(preserveIdPrecision(text)) : {}; } catch { body = text; } }
    if (!response.ok) {
      const message = body?.error || body?.message || `Request failed (${response.status})`;
      const error = new Error(Number.isInteger(body?.deleted) ? `${message} (${formatNumber(body.deleted)} vectors were deleted before the failure)` : message);
      error.status = response.status; error.payload = body; if (Number.isInteger(body?.deleted)) error.deleted = body.deleted;
      throw error;
    }
    return body;
  };
  function rewriteCollectionPath(path) {
    const col = state.activeCollection || 'default';
    if (!col || col === 'default') return path;
    if (path === '/stats' || path.startsWith('/stats?')) return `/api/collections/${encodeURIComponent(col)}/${path.slice(1)}`;
    if (path.startsWith('/api/') && !path.startsWith('/api/collections')) return `/api/collections/${encodeURIComponent(col)}/${path.slice(5)}`;
    return path;
  }
  const api = async (path, options = {}) => {
    const generation = state.connectionGeneration;
    const taskSignal = options.task?.controller.signal; const { task, ...requestOptions } = options;
    const staleError = () => { const error = new Error('Connection changed while this request was in progress.'); error.name = 'AbortError'; return error; };
    try {
      const targetPath = rewriteCollectionPath(path);
      const result = await requestAt(state.base, state.key, targetPath, { ...requestOptions, ...(taskSignal ? { signal: taskSignal } : {}) });
      if (generation !== state.connectionGeneration) throw staleError();
      return result;
    } catch (error) { if (generation !== state.connectionGeneration) throw staleError(); throw error; }
  };
  function waitForTaskDelay(task, delay) {
    return new Promise((resolve, reject) => {
      const signal = task.controller.signal;
      const abortError = () => signal.reason instanceof Error ? signal.reason : new DOMException('The operation was aborted.', 'AbortError');
      if (signal.aborted) { reject(abortError()); return; }
      const cleanup = () => signal.removeEventListener('abort', onAbort);
      const timer = setTimeout(() => { cleanup(); resolve(); }, delay);
      const onAbort = () => { clearTimeout(timer); cleanup(); reject(abortError()); };
      signal.addEventListener('abort', onAbort, { once: true });
    });
  }
  async function apiWithTaskRetry(task, path, options) {
    for (let attempt = 0; ; attempt++) {
      ensureTaskActive(task);
      try { return await api(path, { ...options, task }); }
      catch (error) {
        if (error.status !== 429 || attempt >= 4) throw error;
        const delay = (attempt + 1) * 1000;
        updateTask(task, `Server rate limit reached; retrying in ${delay / 1000} seconds`);
        await waitForTaskDelay(task, delay);
      }
    }
  }
  async function findExistingIds(task, ids) {
    ensureTaskActive(task);
    let result;
    try { result = await apiWithTaskRetry(task, '/api/vectors/exists', { method: 'POST', body: JSON.stringify({ ids }) }); }
    catch (error) {
      if (error.status !== 413) throw error;
      if (ids.length <= 1) throw new Error('The configured request-size limit is too small for an ID check; increase NBASE_MAX_BODY_BYTES.');
      const midpoint = Math.floor(ids.length / 2);
      const first = await findExistingIds(task, ids.slice(0, midpoint));
      const second = await findExistingIds(task, ids.slice(midpoint));
      return first.concat(second);
    }
    ensureTaskActive(task);
    const results = result?.results;
    const existingCount = Array.isArray(results) ? results.filter((item) => item && item.exists === true).length : -1;
    if (result?.success !== true || Number(result.count) !== ids.length || !Array.isArray(results) || results.length !== ids.length || !Number.isInteger(result.existingCount) || result.existingCount !== existingCount || results.some((item, index) => !item || typeof item.exists !== 'boolean' || String(item.id) !== ids[index])) throw new Error('Server returned an invalid ID conflict check.');
    return results.filter((item) => item.exists).map((item) => String(item.id));
  }
  async function withRequestTimeout(operation, label) {
    const controller = new AbortController(); let timedOut = false;
    const timer = setTimeout(() => { timedOut = true; controller.abort(); }, 15000);
    try { return await operation(controller.signal); }
    catch (error) { controller.abort(); if (timedOut) throw new Error(`${label} timed out after 15 seconds.`); throw error; }
    finally { clearTimeout(timer); }
  }
  const formatNumber = (n) => { if (typeof n === 'string' && /^-?\d+$/.test(n)) return BigInt(n).toLocaleString('en-US'); const value = Number(n || 0); return Number.isFinite(value) ? value.toLocaleString('en-US') : '—'; };
  const formatBytes = (n) => { const units = ['B', 'KB', 'MB', 'GB', 'TB']; if (typeof n === 'string' && /^\d+$/.test(n)) { let bytes = BigInt(n); if (!bytes) return '0 B'; let unit = 0; let divisor = 1n; while (bytes / divisor >= 1024n && unit < units.length - 1) { divisor *= 1024n; unit++; } const tenths = bytes * 10n / divisor; const value = Number(tenths) / 10; return `${unit ? value.toFixed(1) : value.toFixed(0)} ${units[unit]}`; } let value = Number(n || 0); if (!value) return '0 B'; let i = 0; while (value >= 1024 && i < units.length - 1) { value /= 1024; i++; } return `${value.toFixed(i ? 1 : 0)} ${units[i]}`; };
  function validateStats(stats) {
    const uint64Fields = ['active_vectors', 'total_slots', 'tombstones', 'hnsw_active_nodes', 'hnsw_deleted_nodes', 'text_docs', 'memory_bytes', 'cache_hits', 'cache_misses', 'search_p50_us', 'search_p95_us', 'search_p99_us'];
    const uint32Fields = ['dim', 'cache_capacity', 'cache_entries'];
    if (!stats || stats.success !== true || typeof stats.dim !== 'number' || !Number.isSafeInteger(stats.dim) || stats.dim < 1 || !['euclidean', 'squared_euclidean', 'cosine', 'inner_product', 'manhattan', 'chebyshev', 'hamming'].includes(stats.metric)) throw new Error('The server returned invalid database statistics (dimension or metric).');
    for (const field of [...uint64Fields, ...uint32Fields]) {
      const value = stats[field];
      if (!(typeof value === 'number' && Number.isSafeInteger(value) && value >= 0) && !(typeof value === 'string' && /^\d+$/.test(value))) throw new Error(`The server returned invalid database statistics (${field}).`);
      const maximum = uint64Fields.includes(field) ? 18446744073709551615n : 4294967295n;
      if (BigInt(value) > maximum) throw new Error(`The server returned out-of-range database statistics (${field}).`);
    }
    if (typeof stats.hnsw_max_level !== 'number' || !Number.isInteger(stats.hnsw_max_level) || stats.hnsw_max_level < -1 || stats.hnsw_max_level > 2147483647) throw new Error('The server returned invalid database statistics (hnsw_max_level).');
    if (BigInt(stats.active_vectors) > BigInt(stats.total_slots) || BigInt(stats.tombstones) !== BigInt(stats.total_slots) - BigInt(stats.active_vectors) || BigInt(stats.cache_entries) > BigInt(stats.cache_capacity)) throw new Error('The server returned inconsistent database statistics.');
    if (typeof stats.hnsw_enabled !== 'boolean' || typeof stats.mmap_backed !== 'boolean') throw new Error('The server returned invalid database statistics (feature flags).');
    return stats;
  }
  const formatLatency = (microseconds) => { const value = Number(microseconds || 0); return value ? (value < 1000 ? `${formatNumber(value)} μs` : `${(value / 1000).toFixed(2)} ms`) : '—'; };
  function updateTelemetry(stats) {
    const sample = { at: Date.now(), p50: Number(stats.search_p50_us || 0), p95: Number(stats.search_p95_us || 0), p99: Number(stats.search_p99_us || 0) };
    if (!state.telemetryHistory.length || sample.at - state.telemetryHistory[state.telemetryHistory.length - 1].at >= 15000) state.telemetryHistory.push(sample);
    state.telemetryHistory = state.telemetryHistory.slice(-20);
    $('#telemetry-p50').textContent = formatLatency(sample.p50); $('#telemetry-p95').textContent = formatLatency(sample.p95); $('#telemetry-p99').textContent = formatLatency(sample.p99);
    const cacheHits = BigInt(stats.cache_hits || 0); const cacheMisses = BigInt(stats.cache_misses || 0); const cacheLookups = cacheHits + cacheMisses; const cacheRateBasis = cacheLookups ? cacheHits * 10000n / cacheLookups : 0n; const cacheRate = Number(cacheRateBasis) / 100;
    $('#cache-hit-rate').textContent = cacheLookups ? `${cacheRate.toFixed(1)}%` : '—'; $('#cache-rate-bar').style.width = `${cacheRate.toFixed(2)}%`;
    $('#telemetry-cache-hits').textContent = formatNumber(cacheHits); $('#telemetry-cache-misses').textContent = formatNumber(cacheMisses); $('#telemetry-cache-entries').textContent = formatNumber(stats.cache_entries); $('#telemetry-cache-capacity').textContent = formatNumber(stats.cache_capacity); $('#telemetry-memory').textContent = formatBytes(stats.memory_bytes);
    const samples = state.telemetryHistory; const svg = $('#latency-chart');
    if (!samples.some((item) => item.p99 > 0)) { svg.innerHTML = '<text x="300" y="76" text-anchor="middle">No search samples yet — latency appears after queries run.</text>'; return; }
    const width = 600; const height = 150; const left = 42; const right = 12; const top = 12; const bottom = 23; const plotHeight = height - top - bottom; const plotWidth = width - left - right; const maxValue = Math.max(1, ...samples.map((item) => item.p99)) * 1.12;
    const yFor = (value) => top + plotHeight - Math.max(0, Number(value || 0)) / maxValue * plotHeight;
    const xFor = (index) => left + (samples.length === 1 ? plotWidth : index / (samples.length - 1) * plotWidth);
    const grids = [0, 0.5, 1].map((ratio) => { const y = top + plotHeight * (1 - ratio); return `<line class="chart-grid" x1="${left}" y1="${y}" x2="${width - right}" y2="${y}"/><text class="chart-axis" x="${left - 7}" y="${y + 3}" text-anchor="end">${formatLatency(maxValue * ratio)}</text>`; }).join('');
    const series = [['p50', 'p50'], ['p95', 'p95'], ['p99', 'p99']].map(([key, css]) => `<polyline class="latency-line ${css}" points="${samples.map((item, index) => `${xFor(index).toFixed(1)},${yFor(item[key]).toFixed(1)}`).join(' ')}"/>`).join('');
    svg.innerHTML = `${grids}${series}<text class="chart-axis" x="${left}" y="${height - 3}">oldest</text><text class="chart-axis" x="${width - right}" y="${height - 3}" text-anchor="end">latest</text>`;
  }
  const escapeHtml = (value) => String(value ?? '').replace(/[&<>"']/g, (char) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[char]));
  const icon = (name, className = 'icon') => `<svg class="${className}" aria-hidden="true"><use href="#i-${name}"/></svg>`;
  const vectorLink = (id) => `<button class="id-chip id-link" data-edit="${escapeHtml(id)}" title="Open vector ${escapeHtml(id)}">${escapeHtml(id)}</button>`;
  const renderResultRows = (results, startIndex = 0) => results.map((row, index) => { const score = row.distance ?? row.score; return `<div class="result-row"><div><div class="result-id"><span style="color:#aaa">${String(startIndex + index + 1).padStart(2, '0')}</span> &nbsp;${vectorLink(row.id)}</div>${resultDetailHtml(row)}</div><span class="result-distance">${score == null ? 'MATCH' : Number(score).toFixed(5)}</span></div>`; }).join('');
  const validId = (value) => /^\d{1,20}$/.test(value) && BigInt(value) <= 18446744073709551615n;
  const parseBatchIdList = (value) => {
    if (!/^\s*\d{1,20}(?:[\s,]+\d{1,20})+\s*$/.test(value)) return null;
    const ids = [...new Set(value.trim().split(/[\s,]+/))];
    return ids.every(validId) ? ids : null;
  };
  const rawIdBody = (id, fields = {}) => JSON.stringify({ id: String(id), ...fields });
  function preserveIdPrecision(json, { preserveMetadata = true } = {}) {
    const maxSafeId = BigInt(Number.MAX_SAFE_INTEGER);
    const copyStructuredValue = (start) => {
      let depth = 0; let inString = false;
      for (let index = start; index < json.length; index++) {
        const char = json[index];
        if (inString) { if (char === '\\') index++; else if (char === '"') inString = false; continue; }
        if (char === '"') { inString = true; continue; }
        if (char === '{' || char === '[') depth++;
        else if (char === '}' || char === ']') { if (--depth === 0) return { value: json.slice(start, index + 1), end: index + 1 }; }
      }
      return { value: json.slice(start), end: json.length };
    };
    const preserveMetadataIntegers = (start) => {
      let output = ''; let index = start; let depth = 0; let inString = false;
      while (index < json.length) {
        const char = json[index];
        if (inString) { output += char; if (char === '\\' && index + 1 < json.length) output += json[++index]; else if (char === '"') inString = false; index++; continue; }
        if (char === '"') { inString = true; output += char; index++; continue; }
        if (char === '{' || char === '[') { depth++; output += char; index++; continue; }
        if (char === '}' || char === ']') { output += char; index++; if (--depth === 0) return { value: output, end: index }; continue; }
        if (char === '-' || /\d/.test(char)) { const begin = index++; while (/[0-9.eE+-]/.test(json[index] || '')) index++; const token = json.slice(begin, index); if (/^-?\d+$/.test(token) && (BigInt(token) > maxSafeId || BigInt(token) < -maxSafeId)) output += `"${token}"`; else output += token; continue; }
        output += char; index++;
      }
      return { value: output, end: index };
    };
    const preserveIdArray = (start) => {
      let output = '['; let index = start + 1;
      while (index < json.length) {
        const char = json[index];
        if (char === ']') return { value: output + char, end: index + 1 };
        if (char === '"') { const itemStart = index++; while (index < json.length) { if (json[index] === '\\') index += 2; else if (json[index++] === '"') break; } output += json.slice(itemStart, index); continue; }
        if (/\d/.test(char)) { const itemStart = index; while (/\d/.test(json[index] || '')) index++; const token = json.slice(itemStart, index); output += BigInt(token) > maxSafeId ? `"${token}"` : token; continue; }
        output += char; index++;
      }
      return { value: output, end: index };
    };
    let output = ''; let i = 0;
    while (i < json.length) {
      if (json[i] !== '"') { output += json[i++]; continue; }
      const start = i++; while (i < json.length) { if (json[i] === '\\') { i += 2; continue; } if (json[i++] === '"') break; }
      const token = json.slice(start, i); let isExactInteger = false; let key = ''; try { key = JSON.parse(token); isExactInteger = ['id', 'src', 'dst', 'cache_hits', 'cache_misses', 'memory_bytes', 'text_docs', 'tombstones', 'total_slots', 'active_vectors', 'hnsw_active_nodes', 'hnsw_deleted_nodes'].includes(key); } catch {}
      if (isExactInteger) {
        let valueStart = i; while (/\s/.test(json[valueStart] || '')) valueStart++;
        if (json[valueStart] === ':') { valueStart++; while (/\s/.test(json[valueStart] || '')) valueStart++; }
        else { output += token; continue; }
        let valueEnd = valueStart; while (/\d/.test(json[valueEnd] || '')) valueEnd++;
        const boundary = json[valueEnd];
        if (valueEnd > valueStart && (!boundary || /[\s,}]/.test(boundary))) {
          output += `${json.slice(start, valueStart)}"${json.slice(valueStart, valueEnd)}"`; i = valueEnd; continue;
        }
      }
      if (key === 'metadata') {
        let valueStart = i; while (/\s/.test(json[valueStart] || '')) valueStart++;
        if (json[valueStart] === ':') { valueStart++; while (/\s/.test(json[valueStart] || '')) valueStart++; }
        if (json[valueStart] === '{' || json[valueStart] === '[') { const preserved = preserveMetadata ? preserveMetadataIntegers(valueStart) : copyStructuredValue(valueStart); output += `${json.slice(start, valueStart)}${preserved.value}`; i = preserved.end; continue; }
      }
      if (key === 'ids') {
        let valueStart = i; while (/\s/.test(json[valueStart] || '')) valueStart++;
        if (json[valueStart] === ':') { valueStart++; while (/\s/.test(json[valueStart] || '')) valueStart++; }
        if (json[valueStart] === '[') { const preserved = preserveIdArray(valueStart); output += `${json.slice(start, valueStart)}${preserved.value}`; i = preserved.end; continue; }
      }
      output += token;
    }
    return output;
  }
  function rawObjectProperty(json, property) {
    const skipSpace = (index) => { while (/\s/.test(json[index] || '')) index++; return index; };
    const stringEnd = (start) => { let index = start + 1; while (index < json.length) { if (json[index] === '\\') index += 2; else if (json[index++] === '"') break; } return index; };
    const valueEnd = (start) => {
      let index = skipSpace(start); const first = json[index];
      if (first === '"') return stringEnd(index);
      if (first === '{' || first === '[') { const stack = [first === '{' ? '}' : ']']; let inString = false; for (index++; index < json.length; index++) { const ch = json[index]; if (inString) { if (ch === '\\') index++; else if (ch === '"') inString = false; } else if (ch === '"') inString = true; else if (ch === '{') stack.push('}'); else if (ch === '[') stack.push(']'); else if (ch === '}' || ch === ']') { stack.pop(); if (!stack.length) return index + 1; } } return index; }
      while (index < json.length && !/[\s,}]/.test(json[index])) index++; return index;
    };
    let index = skipSpace(1);
    while (index < json.length && json[index] !== '}') {
      if (json[index] === ',') { index = skipSpace(index + 1); continue; }
      if (json[index] !== '"') return null;
      const keyEnd = stringEnd(index); let key; try { key = JSON.parse(json.slice(index, keyEnd)); } catch { return null; }
      index = skipSpace(keyEnd); if (json[index] !== ':') return null;
      const start = skipSpace(index + 1); const end = valueEnd(start);
      if (key === property) return json.slice(start, end);
      index = skipSpace(end);
    }
    return null;
  }
  async function* readNdjsonLines(file, signal) {
    const reader = file.stream().getReader(); const decoder = new TextDecoder('utf-8', { fatal: true }); let pending = ''; let pendingBytes = 0; let lineNumber = 0; let finished = false; const maxLineBytes = 768 * 1024;
    const abortRead = () => { reader.cancel().catch(() => {}); };
    signal?.addEventListener('abort', abortRead, { once: true });
    try {
      while (true) {
        if (signal?.aborted) throw new DOMException('The operation was aborted.', 'AbortError');
        const { value, done } = await reader.read();
        if (signal?.aborted) throw new DOMException('The operation was aborted.', 'AbortError');
        if (value?.length) {
          let segmentStart = 0;
          for (let index = 0; index < value.length; index++) {
            if (value[index] !== 10) continue;
            const segmentBytes = index - segmentStart;
            pendingBytes += segmentBytes;
            const contentBytes = pendingBytes - (pendingBytes && (segmentBytes ? value[index - 1] === 13 : pending.endsWith('\r')) ? 1 : 0);
            if (contentBytes > maxLineBytes) throw new Error(`Line ${lineNumber + 1} exceeds the 768 KB per-record limit.`);
            pending += decoder.decode(value.subarray(segmentStart, index), { stream: true });
            pending += decoder.decode();
            lineNumber++; const line = trimJsonWhitespace(pending); if (line) yield { line, lineNumber };
            pending = ''; pendingBytes = 0; segmentStart = index + 1;
          }
          pendingBytes += value.length - segmentStart;
          if (pendingBytes > maxLineBytes) throw new Error(`Line ${lineNumber + 1} exceeds the 768 KB per-record limit.`);
          pending += decoder.decode(value.subarray(segmentStart), { stream: !done });
        } else if (done) {
          pending += decoder.decode();
        }
        if (done) { const line = trimJsonWhitespace(pending); if (line) { lineNumber++; yield { line, lineNumber }; } finished = true; break; }
      }
    } finally { signal?.removeEventListener('abort', abortRead); if (!finished || signal?.aborted) await reader.cancel().catch(() => {}); reader.releaseLock(); }
  }
  function validateNdjsonLine(line, lineNumber) {
    try { rejectDuplicateJsonKeys(line); } catch (error) { throw new Error(`Line ${lineNumber} has invalid JSON: ${error.message}`); }
    let record; try { record = JSON.parse(preserveIdPrecision(line)); } catch { throw new Error(`Line ${lineNumber} is not valid JSON.`); }
    if (!record || typeof record !== 'object' || Array.isArray(record) || typeof record.id !== 'string' || !validId(record.id)) throw new Error(`Line ${lineNumber} needs an unsigned 64-bit id.`);
    if (!Array.isArray(record.vector) || !record.vector.length || record.vector.some((value) => typeof value !== 'number' || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38)) throw new Error(`Line ${lineNumber} needs a non-empty vector array of finite float32 values.`);
    if (state.stats?.dim && record.vector.length !== Number(state.stats.dim)) throw new Error(`Line ${lineNumber} has ${record.vector.length} dimensions; this database expects ${state.stats.dim}.`);
    const rawMetadata = rawObjectProperty(line, 'metadata');
    if (rawMetadata != null && rawMetadata !== 'null') {
      let metadata; try { metadata = parseUserJson(rawMetadata); } catch { throw new Error(`Line ${lineNumber} metadata is invalid JSON or contains duplicate keys.`); }
      if (!metadata || typeof metadata !== 'object' || Array.isArray(metadata)) throw new Error(`Line ${lineNumber} metadata must be a JSON object.`);
      validateMetadataKeys(metadata);
      for (const [key, value] of Object.entries(metadata)) {
        if (value === null || typeof value === 'object') throw new Error(`Line ${lineNumber} metadata field “${key}” must be a scalar value.`);
        if (typeof value === 'number') {
          const rawValue = rawObjectProperty(rawMetadata, key);
          if (!Number.isFinite(value)) throw new Error(`Line ${lineNumber} metadata number “${key}” must be finite.`);
          if (/^-?\d+$/.test(rawValue || '')) { const exact = BigInt(rawValue); if (exact < -(1n << 63n) || exact > (1n << 63n) - 1n) throw new Error(`Line ${lineNumber} metadata integer “${key}” must fit signed 64-bit values.`); }
        }
      }
    }
    if (record.text != null && typeof record.text !== 'string') throw new Error(`Line ${lineNumber} text must be a string.`);
  }
  function containsUnsafeInteger(value) { if (typeof value === 'number') return Number.isInteger(value) && !Number.isSafeInteger(value); if (Array.isArray(value)) return value.some(containsUnsafeInteger); if (value && typeof value === 'object') return Object.values(value).some(containsUnsafeInteger); return false; }
  function toast(message) { const el = $('#toast'); el.textContent = message; el.classList.add('show'); clearTimeout(state.toastTimer); state.toastTimer = setTimeout(() => el.classList.remove('show'), 2300); }
  function beginTask(title, total, unit = 'records') {
    if (state.activeTask) throw new Error('Another long-running action is already in progress.');
    const task = { cancelled: false, completed: 0, total: Math.max(0, Number(total) || 0), unit, title, connectionGeneration: state.connectionGeneration, controller: new AbortController() }; state.activeTask = task;
    $('#task-progress').hidden = false; $('#task-progress-title').textContent = title; $('#cancel-task').disabled = false; $('#cancel-task').textContent = 'Cancel'; updateTask(task); return task;
  }
  function updateTask(task, detail = '') {
    if (state.activeTask !== task) return;
    const percent = task.total ? Math.min(100, task.completed / task.total * 100) : 0;
    $('#task-progress-bar').style.width = `${percent}%`; $('#task-progress-percent').textContent = `${Math.floor(percent)}%`;
    $('#task-progress-detail').textContent = detail || `${formatNumber(task.completed)} / ${formatNumber(task.total)} ${task.unit}`;
  }
  function finishTask(task, message = '') {
    if (state.activeTask !== task) return;
    state.activeTask = null;
    if (message) { $('#task-progress-title').textContent = message; $('#task-progress-detail').textContent = `${formatNumber(task.completed)} / ${formatNumber(task.total)} ${task.unit} completed`; $('#task-progress-percent').textContent = task.cancelled ? 'Stopped' : 'Done'; $('#task-progress-bar').style.width = task.total ? `${Math.min(100, task.completed / task.total * 100)}%` : '100%'; $('#cancel-task').disabled = false; $('#cancel-task').textContent = 'Close'; }
    else { $('#task-progress').hidden = true; state.activeTask = null; }
  }
  function ensureTaskActive(task) {
    if (task.connectionGeneration !== state.connectionGeneration) { task.cancelled = true; throw new Error('Connection changed while this task was running.'); }
    if (task.cancelled) throw new Error(`Cancelled after ${formatNumber(task.completed)} ${task.unit}.`);
  }
  function setConnection(online, label = '') { const dot = $('#connection-dot'); dot.className = `status-dot ${online ? 'online' : 'offline'}`; $('#connection-label').textContent = label || (online ? 'Connected' : 'Disconnected'); $('#health-pill').classList.toggle('offline', !online); $('#health-pill').querySelector('span').textContent = online ? 'Operational' : 'Unavailable'; }
  function showConnectionError(error) { setConnection(false, 'Connection failed'); ['health-version', 'health-simd', 'health-hnsw', 'health-latency', 'health-total-slots', 'health-tombstones', 'health-hnsw-nodes', 'health-storage'].forEach((id) => { $(`#${id}`).textContent = '—'; }); $('#vector-rows').innerHTML = `<tr class="empty-row"><td colspan="6">${escapeHtml(error.message)}<br><button class="text-button" data-open-settings="true">Check connection settings ${icon('arrow-right', 'icon icon-xs')}</button></td></tr>`; $('#last-updated').textContent = 'Could not reach instance'; }
  function resetServerView() {
    state.connectionGeneration++; state.overviewRequest++; state.vectorRequest++; state.searchRequest++; state.graphRequest++; state.batchRequest++; state.apiExplorerRequest++; state.editRequest++; state.toolRequest++;
    state.apiExplorerController?.abort(); state.apiExplorerController = null;
    state.searchController?.abort(); state.searchController = null; state.graphController?.abort(); state.graphController = null; state.batchController?.abort(); state.batchController = null; state.toolController?.abort(); state.toolController = null;
    if (state.activeTask) { state.activeTask.cancelled = true; state.activeTask.controller.abort(); state.activeTask = null; $('#task-progress').hidden = true; }
    state.selectedIds = new Set(); state.editingRecord = null; state.editingMetadataRaw = ''; closeVectorModal(); state.total = 0; state.stats = null; state.telemetryHistory = []; state.communityGroups = []; state.communityCount = 0; state.communityPage = 0; state.communityIdPages = new Map(); setConnection(false, 'Connecting…');
    $('#search-submit').disabled = false; $('#batch-run').disabled = false; $('#graph-run').disabled = false;
    $('#api-send').disabled = false; $('#api-send').innerHTML = 'Send request <kbd>↵</kbd>'; $('#api-cancel').hidden = true; $('#api-cancel').disabled = false;
    $('#search-submit').innerHTML = `${icon('search', 'icon icon-sm')} ${searchButtonLabel(state.searchMode)} <kbd>↵</kbd>`;
    $('#batch-run').innerHTML = `${icon('batch', 'icon icon-sm')} Run batch <kbd>⌘ ↵</kbd>`; $('#graph-run').innerHTML = `Analyze graph ${icon('arrow-right', 'icon icon-xs')}`;
    ['stat-vectors', 'stat-dim', 'stat-metric', 'stat-memory', 'stat-text', 'nav-vector-count', 'health-version', 'health-simd', 'health-hnsw', 'health-latency', 'health-total-slots', 'health-tombstones', 'health-hnsw-nodes', 'health-storage', 'telemetry-p50', 'telemetry-p95', 'telemetry-p99', 'telemetry-cache-hits', 'telemetry-cache-misses', 'telemetry-cache-entries', 'telemetry-cache-capacity', 'telemetry-memory'].forEach((selector) => { $(`#${selector}`).textContent = '—'; });
    $('#cache-hit-rate').textContent = '—'; $('#cache-rate-bar').style.width = '0%'; $('#cache-summary').textContent = '—'; $('#latency-chart').innerHTML = '<text x="300" y="76" text-anchor="middle">Waiting for latency samples…</text>';
    state.metrics = null; $('#metrics-grid').innerHTML = '<span class="metrics-placeholder">Waiting for the first scrape…</span>';
    $('#search-pager').hidden = true; state.searchOffset = 0; state.searchTotal = 0; $('#metadata-offset').value = '0';
    $('#vector-rows').innerHTML = '<tr class="empty-row"><td colspan="6">Connecting to the selected instance…</td></tr>'; $('#select-page').checked = false; $('#select-page').indeterminate = false; $('#select-page').disabled = true; $('#table-summary').textContent = 'Connecting…'; $('#last-updated').textContent = 'Connecting to instance';
    $('#search-results').innerHTML = '<div class="results-placeholder"><strong>Ready when you are</strong><span>Search results will appear here.</span></div>';
    $('#batch-results').innerHTML = '<div class="results-placeholder"><strong>Batch search ready</strong><span>Enter a list of queries to see results.</span></div>';
    $('#graph-results').innerHTML = `<div class="results-placeholder"><span class="placeholder-icon">${icon('graph')}</span><strong>Graph analytics ready</strong><span>Choose a graph view and run the analysis.</span></div>`;
    $('#api-response-status').textContent = 'No request yet'; setExplorerResponse('Choose an endpoint or enter a request to inspect its response.');
    $('#distance-dim-hint').textContent = '· paste an array';
    $('#distance-results').innerHTML = `<div class="results-placeholder"><span class="placeholder-icon">${icon('cpu')}</span><strong>Distance calculator ready</strong><span>Paste a query and one or more candidate vectors.</span></div>`;
    $('#rerank-results').innerHTML = `<div class="results-placeholder"><span class="placeholder-icon">${icon('activity')}</span><strong>Rerank playground ready</strong><span>Paste candidates with their current distances.</span></div>`;
  }
  function renderCollectionSelect() {
    const sel = $('#collection-select');
    const delBtn = $('#delete-collection-btn');
    if (!sel) return;
    const list = state.collections.length ? state.collections : [{ name: 'default', dim: state.stats?.dim || 0, metric: state.stats?.metric || '' }];
    sel.innerHTML = list.map((c) => {
      const label = c.dim ? `${c.name} (${c.dim}d)` : c.name;
      return `<option value="${escapeHtml(c.name)}">${escapeHtml(label)}</option>`;
    }).join('');
    if (!list.some((c) => c.name === state.activeCollection)) state.activeCollection = 'default';
    sel.value = state.activeCollection;
    if (delBtn) delBtn.hidden = state.activeCollection === 'default';
  }
  async function loadCollections(signal) {
    try {
      const data = await requestAt(state.base, state.key, '/api/collections', { signal });
      if (data?.success && Array.isArray(data.collections)) {
        state.collections = data.collections;
        if (!state.collections.some((c) => c.name === state.activeCollection)) {
          state.activeCollection = 'default';
          try { localStorage.setItem('nbase-studio-collection', 'default'); } catch {}
        }
        renderCollectionSelect();
      }
    } catch {
      state.collections = [];
      state.activeCollection = 'default';
      renderCollectionSelect();
    }
  }
  async function loadOverview() {
    const request = ++state.overviewRequest;
    try {
      await loadCollections();
      const [health, stats] = await withRequestTimeout((signal) => Promise.all([api('/health', { signal }), api('/stats', { signal })]), 'Server status check');
      if (request !== state.overviewRequest) return;
      validateStats(stats);
      if (!health || health.status !== 'ok' || typeof health.version !== 'string' || typeof health.simd !== 'string') throw new Error('The server returned an invalid health response.');
      state.stats = stats; setConnection(true);
      updateTelemetry(stats);
      $('#stat-vectors').textContent = formatNumber(stats.active_vectors); $('#stat-dim').textContent = formatNumber(stats.dim);
      $('#stat-metric').textContent = `Distance metric · ${stats.metric || 'default'}`; $('#stat-memory').textContent = formatBytes(stats.memory_bytes);
      $('#stat-text').textContent = formatNumber(stats.text_docs); $('#nav-vector-count').textContent = formatNumber(stats.active_vectors);
      $('#cache-capacity').value = String(stats.cache_capacity ?? 0); $('#cache-summary').textContent = `${formatNumber(stats.cache_entries)} cached · ${formatNumber(stats.cache_hits)} hits · ${formatNumber(stats.cache_misses)} misses`;
      $('#health-version').textContent = health.version || '—'; $('#health-simd').textContent = health.simd || '—'; $('#health-hnsw').textContent = stats.hnsw_enabled ? `Enabled · level ${stats.hnsw_max_level}` : 'Disabled';
      $('#health-total-slots').textContent = formatNumber(stats.total_slots); $('#health-tombstones').textContent = formatNumber(stats.tombstones);
      $('#health-hnsw-nodes').textContent = stats.hnsw_enabled ? `${formatNumber(stats.hnsw_active_nodes)} live · ${formatNumber(stats.hnsw_deleted_nodes)} deleted` : 'Disabled';
      $('#health-storage').textContent = stats.mmap_backed ? 'Memory-mapped' : 'In-memory';
      const latency = Number(stats.search_p50_us || 0); $('#health-latency').textContent = latency ? `${latency < 1000 ? `${latency} μs` : `${(latency / 1000).toFixed(1)} ms`} p50` : 'No samples yet';
      $('#query-dim-hint').textContent = `· ${stats.dim} dimensions`; $('#distance-dim-hint').textContent = `· ${stats.dim} dimensions`; $('#last-updated').textContent = `Updated ${new Date().toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })}`;
      loadMetrics(request);
      await loadVectors();
    } catch (error) { if (request === state.overviewRequest) showConnectionError(error); }
  }
  function parsePrometheus(text) {
    const values = {};
    for (const line of String(text).split('\n')) {
      if (!line || line[0] === '#') continue;
      const split = line.trim().lastIndexOf(' ');
      if (split < 0) continue;
      values[line.slice(0, split)] = line.slice(split + 1);
    }
    return values;
  }
  const metricRows = [
    ['nbase_requests_total', 'Requests', formatNumber],
    ['nbase_errors_total', 'Errors', formatNumber],
    ['nbase_search_queries_total', 'Searches', formatNumber],
    ['nbase_keepalive_requests_total', 'Keep-alive', formatNumber],
    ['nbase_vectors_active', 'Active vectors', formatNumber],
    ['nbase_vectors_tombstones', 'Tombstones', formatNumber],
    ['nbase_hnsw_nodes_active', 'HNSW nodes', formatNumber],
    ['nbase_text_docs_active', 'Text docs', formatNumber],
    ['nbase_memory_bytes', 'Memory', formatBytes],
    ['nbase_cache_entries', 'Cache entries', formatNumber],
    ['nbase_cache_hits_total', 'Cache hits', formatNumber],
    ['nbase_cache_misses_total', 'Cache misses', formatNumber],
    ['nbase_search_latency_p50_microseconds', 'p50 latency', (v) => formatMicros(v)],
    ['nbase_search_latency_p95_microseconds', 'p95 latency', (v) => formatMicros(v)],
    ['nbase_search_latency_p99_microseconds', 'p99 latency', (v) => formatMicros(v)],
    ['nbase_search_latency_microseconds_sum', 'Latency sum', (v) => formatMicros(v)]
  ];
  function formatMicros(value) {
    const micros = Number(value || 0);
    if (!Number.isFinite(micros)) return '—';
    return micros < 1000 ? `${formatNumber(micros)} μs` : `${(micros / 1000).toFixed(1)} ms`;
  }
  async function loadMetrics(request) {
    try {
      const text = await api('/metrics', { responseType: 'text' });
      if (request !== state.overviewRequest) return;
      const values = parsePrometheus(text);
      state.metrics = values;
      $('#metrics-grid').innerHTML = metricRows.map(([key, label, format]) => `<div class="metrics-cell"><span>${escapeHtml(label)}</span><strong>${escapeHtml(String(format(values[key] ?? '—')))}</strong><small>${escapeHtml(key.replace(/^nbase_/, ''))}</small></div>`).join('');
    } catch (error) {
      if (request !== state.overviewRequest) return;
      state.metrics = null;
      $('#metrics-grid').innerHTML = `<span class="metrics-placeholder">${escapeHtml(`Metrics unavailable: ${error.message}`)}</span>`;
    }
  }
  function metadataLabel(meta) { if (!meta || typeof meta !== 'object') return '—'; if (containsUnsafeInteger(meta)) return 'Large integer — inspect raw JSON'; const entries = Object.entries(meta); if (!entries.length) return '—'; const [key, value] = entries[0]; return `${key}: ${typeof value === 'object' ? JSON.stringify(value) : value}${entries.length > 1 ? ` +${entries.length - 1}` : ''}`; }
  function vectorPreview(vector) { if (!Array.isArray(vector)) return '<span class="preview-more">—</span>'; const vals = vector.slice(0, 4); return `<span class="vector-preview">${vals.map((v, i) => `<i style="--h:${Math.max(2, Math.min(12, Math.abs(Number(v) || 0) * 10))}px" title="${escapeHtml(v)}"></i>`).join('')}<span class="preview-more">${vector.length}d</span></span>`; }
  function resultVectorHtml(row) { return Array.isArray(row.vector) ? `<div class="result-vector">${vectorPreview(row.vector)}</div>` : ''; }
  function resultDetailHtml(row) {
    const metadata = row.metadata ? `<div class="result-meta">${escapeHtml(metadataLabel(row.metadata))}</div>` : '';
    const text = row.text ? `<div class="result-text">${escapeHtml(row.text)}</div>` : '';
    return `${metadata}${text}${resultVectorHtml(row)}`;
  }
  function vectorRowHtml(row, { forceShow = false } = {}) {
    const showMetadata = forceShow || state.includeMetadata;
    const showText = forceShow || state.includeText;
    return `<tr><td><input class="row-select" type="checkbox" data-select-id="${escapeHtml(row.id)}" aria-label="Select vector ${escapeHtml(row.id)}" /></td><td><button class="id-chip id-link" data-edit="${escapeHtml(row.id)}">${escapeHtml(row.id)}</button></td><td>${vectorPreview(row.vector)}</td><td>${showMetadata ? `<span class="metadata-chip">${escapeHtml(metadataLabel(row.metadata))}</span>` : '<span class="metadata-chip">Hidden</span>'}</td><td>${showText ? `<span class="metadata-chip">${escapeHtml(row.text || '—')}</span>` : '<span class="metadata-chip">Hidden</span>'}</td><td><div class="row-actions"><button class="row-action" title="Find similar" data-similar="${escapeHtml(row.id)}">${icon('search', 'icon icon-sm')}</button><button class="row-action danger" title="Delete vector" data-delete="${escapeHtml(row.id)}">${icon('trash', 'icon icon-sm')}</button></div></td></tr>`;
  }
  function missingVectorRowHtml(id) {
    return `<tr><td></td><td><span class="id-chip">${escapeHtml(id)}</span></td><td colspan="4"><span class="metadata-chip">Not found</span></td></tr>`;
  }
  function metadataFilterInput() {
    const raw = $('#vector-filter').value.trim();
    if (!raw || validId(raw)) return null;
    let parsed;
    try { parsed = parseUserJson(raw); } catch { return null; }
    if (!parsed || typeof parsed !== 'object' || (Array.isArray(parsed) ? !parsed.length : !Object.keys(parsed).length)) return null;
    return { raw, parsed };
  }
  function updateTablePager(total) {
    $('#page-indicator').textContent = String(Math.floor(state.offset / Math.max(1, state.limit)) + 1);
    $('#prev-page').disabled = state.offset <= 0;
    $('#next-page').disabled = state.offset + state.limit >= total;
  }
  async function loadVectors() {
    const request = ++state.vectorRequest;
    const params = new URLSearchParams({ offset: String(state.offset), limit: String(state.limit), includeVectors: 'true' });
    if (state.includeMetadata) params.set('includeMetadata', 'true'); if (state.includeText) params.set('includeText', 'true');
    const filter = $('#vector-filter').value.trim();
    try {
      if (filter && validId(filter)) {
        try {
          const row = await api(`/api/vectors/${encodeURIComponent(filter)}?includeVector=true&includeMetadata=true&includeText=true`);
          if (request !== state.vectorRequest) return;
          state.total = 1;
          $('#vector-rows').innerHTML = vectorRowHtml(row, { forceShow: true });
          $('#table-summary').textContent = 'Exact ID match'; $('#page-indicator').textContent = '1'; $('#prev-page').disabled = true; $('#next-page').disabled = true; syncSelectionUi(); return;
        } catch (error) { if (request !== state.vectorRequest) return; if (!/404|not found/i.test(error.message)) throw error; }
      }
      const batchIds = filter ? parseBatchIdList(filter) : null;
      if (batchIds) {
        if (batchIds.length > 10000) {
          state.total = 0;
          $('#vector-rows').innerHTML = '<tr class="empty-row"><td colspan="6">Batch lookup supports up to 10,000 unique IDs.</td></tr>';
          $('#table-summary').textContent = 'Batch ID lookup limit exceeded'; $('#page-indicator').textContent = '1'; $('#prev-page').disabled = true; $('#next-page').disabled = true; syncSelectionUi(); return;
        }
        const body = JSON.stringify({ ids: batchIds, includeVectors: true, includeMetadata: state.includeMetadata, includeText: state.includeText });
        const data = await api('/api/vectors/get', { method: 'POST', body });
        if (request !== state.vectorRequest) return;
        const rows = Array.isArray(data.results) ? data.results : [];
        const found = rows.filter((row) => row.found === true);
        state.total = found.length;
        $('#vector-rows').innerHTML = rows.map((row) => row.found === true ? vectorRowHtml(row) : missingVectorRowHtml(row.id)).join('');
        $('#table-summary').textContent = `${formatNumber(found.length)} of ${formatNumber(rows.length)} lookup IDs found${rows.length > found.length ? ` · ${formatNumber(rows.length - found.length)} not found` : ''}`;
        $('#page-indicator').textContent = '1'; $('#prev-page').disabled = true; $('#next-page').disabled = true; syncSelectionUi(); return;
      }
      const metaFilter = metadataFilterInput();
      if (metaFilter) {
        const body = `{"filters":${metaFilter.raw},"offset":${state.offset},"limit":${state.limit},"includeVectors":true,"includeMetadata":${state.includeMetadata},"includeText":${state.includeText}}`;
        const data = await api('/api/search/metadata', { method: 'POST', body });
        if (request !== state.vectorRequest) return;
        state.total = Number(data.total || 0);
        const rows = Array.isArray(data.results) ? data.results : [];
        if (!rows.length) $('#vector-rows').innerHTML = `<tr class="empty-row"><td colspan="6">${state.total ? 'This page is past the last match. Use the pager to go back.' : 'No vectors match this metadata filter.'}</td></tr>`;
        else $('#vector-rows').innerHTML = rows.map((row) => vectorRowHtml(row)).join('');
        const range = state.total ? `${formatNumber(state.offset + 1)}–${formatNumber(Math.min(state.offset + state.limit, state.total))} of ${formatNumber(state.total)} matching vectors` : '0 matching vectors';
        const allVectors = Number(state.stats?.active_vectors || 0);
        $('#table-summary').textContent = allVectors ? `${range} · ${formatNumber(allVectors)} total` : range;
        updateTablePager(state.total);
        syncSelectionUi();
        return;
      }
      if (filter.startsWith('{') || filter.startsWith('[')) {
        state.total = 0;
        $('#vector-rows').innerHTML = '<tr class="empty-row"><td colspan="6">Metadata filter is not valid JSON yet. Use an object or an array of key/op/value conditions.</td></tr>';
        $('#table-summary').textContent = 'Waiting for a valid metadata filter';
        $('#prev-page').disabled = true; $('#next-page').disabled = true;
        syncSelectionUi();
        return;
      }
      const data = await api(`/api/vectors?${params}`);
      if (request !== state.vectorRequest) return;
      state.total = Number(data.total || 0);
      const pageFilter = filter.toLowerCase();
      const rows = (data.results || []).filter((row) => !pageFilter || String(row.id).toLowerCase().includes(pageFilter));
      if (!rows.length) { $('#vector-rows').innerHTML = `<tr class="empty-row"><td colspan="6">${filter ? 'No vector IDs match this filter.' : 'No vectors yet. Add data through the API to see it here.'}</td></tr>`; }
      else $('#vector-rows').innerHTML = rows.map((row) => vectorRowHtml(row)).join('');
      const pageRange = state.total ? `${formatNumber(state.offset + 1)}–${formatNumber(Math.min(state.offset + state.limit, state.total))} of ${formatNumber(state.total)} vectors` : '0 vectors';
      $('#table-summary').textContent = filter && !validId(filter) ? `${formatNumber(rows.length)} ID matches on this page · ${pageRange}` : pageRange;
      updateTablePager(state.total);
      syncSelectionUi();
    } catch (error) { if (request === state.vectorRequest) { $('#vector-rows').innerHTML = `<tr class="empty-row"><td colspan="6">${escapeHtml(error.message)}</td></tr>`; syncSelectionUi(); } }
  }
  function parseQuery(input) {
    let value;
    try { value = JSON.parse(input); } catch { throw new Error('Enter a valid JSON array of numbers.'); }
    validateQueryVector(value, 'Query');
    return value;
  }
  function validateQueryVector(value, label) {
    if (!Array.isArray(value) || !value.length || value.some((item) => typeof item !== 'number' || !Number.isFinite(item) || Math.abs(item) > 3.4028234663852886e38)) throw new Error(`${label} must be a non-empty array of finite float32 values.`);
    if (state.stats?.dim && value.length !== Number(state.stats.dim)) throw new Error(`This database expects ${state.stats.dim} dimensions; your query has ${value.length}.`);
  }
  async function runSearch() {
    let request = null; let controller = null; const button = $('#search-submit');
    try {
      const k = Number($('#search-k').value); if (!Number.isInteger(k) || k < 1 || k > 10000) throw new Error('Results must be between 1 and 10,000.');
      let path; let payload; let metric = $('#search-metric').value; const filterText = $('#search-filters').value.trim(); const includeMetadata = $('#search-include-metadata').checked; const includeText = $('#search-include-text').checked;
      let filters; let rawWeightText = '';
      if (filterText) { filters = parseUserJson(filterText); if (!filters || Array.isArray(filters) && !filters.length || typeof filters !== 'object') throw new Error('Metadata filters must be a non-empty JSON object or condition array.'); }
      if (state.searchMode === 'metadata') {
        if (!filters || (Array.isArray(filters) ? filters.length === 0 : Object.keys(filters).length === 0)) throw new Error('Add at least one metadata condition.');
        const offset = Number($('#metadata-offset').value); const pageSize = Number($('#metadata-page-size').value);
        if (!Number.isInteger(offset) || offset < 0) throw new Error('Offset must be a non-negative integer.');
        if (!Number.isInteger(pageSize) || pageSize < 1 || pageSize > 10000) throw new Error('Page size must be between 1 and 10,000.');
        state.searchOffset = offset; state.searchLimit = pageSize;
        path = '/api/search/metadata'; payload = { filters, offset, limit: pageSize, includeMetadata, includeText };
      } else if (state.searchMode === 'text') {
        const query = $('#text-query').value.trim(); if (!query) throw new Error('Enter a text query.');
        path = '/api/search/text'; payload = { query, k, includeMetadata, includeText };
      } else {
        const rawVector = $('#query-input').value.trim(); const query = rawVector ? parseQuery(rawVector) : null;
        if ((state.searchMode === 'vector' || state.searchMode === 'radius') && !query) throw new Error('Enter a query vector.');
        if (state.searchMode === 'hybrid' && !query && !$('#text-query').value.trim()) throw new Error('Enter a vector, text, or both.');
        if (state.searchMode === 'hybrid') {
          const alpha = Number($('#search-alpha').value); if (!Number.isFinite(alpha) || alpha < 0 || alpha > 1) throw new Error('Vector weight must be between 0 and 1.');
          path = '/api/search/hybrid'; payload = { query, text: $('#text-query').value.trim(), k, alpha, includeMetadata, includeText };
          const rrfK = Number($('#rrf-k').value); if (!Number.isInteger(rrfK) || rrfK < 1 || rrfK > 10000) throw new Error('RRF k must be between 1 and 10,000.'); payload.rrfK = rrfK;
        } else if (state.searchMode === 'radius') {
          const radius = $('#radius-max-distance').value.trim();
          if (!radius) throw new Error('Enter a radius (maximum distance).');
          const distance = Number(radius); if (!Number.isFinite(distance) || distance < 0) throw new Error('Radius must be a non-negative number.');
          const maxResults = Number($('#radius-max-results').value); if (!Number.isInteger(maxResults) || maxResults < 1 || maxResults > 10000) throw new Error('Max results must be between 1 and 10,000.');
          path = '/api/search/radius'; payload = { query, maxDistance: distance, maxResults, includeMetadata, includeText };
        } else {
          path = '/api/search'; payload = { query, k, includeMetadata, includeText };
          const maxDistance = $('#max-distance').value.trim(); if (maxDistance) { const distance = Number(maxDistance); if (!Number.isFinite(distance) || distance < 0) throw new Error('Maximum distance must be a non-negative number.'); payload.maxDistance = distance; }
          const rerankingMethod = $('#reranking-method').value;
          if (rerankingMethod) {
            payload.rerankingMethod = rerankingMethod; payload.rerank = true;
            if (rerankingMethod === 'diversity') { const lambda = Number($('#rerank-lambda').value); if (!Number.isFinite(lambda) || lambda < 0 || lambda > 1) throw new Error('Diversity balance must be between 0 and 1.'); payload.rerankLambda = lambda; }
            if (rerankingMethod === 'weighted') {
              const weightsText = $('#rerank-weights').value.trim();
              if (!weightsText) throw new Error('Enter rerank weights as a JSON object, e.g. {"score": 0.5}.');
              const weights = parseUserJson(weightsText);
              validateRerankWeights(weights);
              rawWeightText = weightsText; payload.rerankWeights = '__NBASE_RAW_WEIGHTS__';
            }
          }
        }
        const engineMode = $('#search-engine-mode').value; if (engineMode) payload.mode = engineMode;
        const efSearch = $('#ef-search').value.trim();
        if (efSearch) { const ef = Number(efSearch); if (!Number.isInteger(ef) || ef < 1 || ef > 100000) throw new Error('efSearch must be an integer between 1 and 100,000.'); payload.efSearch = ef; }
        if ($('#skip-cache').checked) payload.skipCache = true;
        if (metric) payload.metric = metric;
      }
      if ($('#include-vectors').checked) payload.includeVectors = true;
      if (filters) payload.filters = '__NBASE_RAW_FILTERS__';
      let requestBody = JSON.stringify(payload);
      if (filters) requestBody = requestBody.replace('"filters":"__NBASE_RAW_FILTERS__"', `"filters":${filterText}`);
      if (rawWeightText) requestBody = requestBody.replace('"rerankWeights":"__NBASE_RAW_WEIGHTS__"', `"rerankWeights":${rawWeightText}`);
      request = ++state.searchRequest; state.searchController?.abort(); controller = new AbortController(); state.searchController = controller;
       button.disabled = true; button.innerHTML = '<span class="loader"></span> Searching…';
      $('#search-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Finding nearest neighbors</strong></div>';
      $('#search-pager').hidden = true;
      const data = await api(path, { method: 'POST', body: requestBody, signal: controller.signal }); if (request !== state.searchRequest) return; const results = data.results || data.matches || [];
      $('#search-results').innerHTML = results.length ? renderResultRows(results) : '<div class="results-placeholder"><strong>No matches found</strong><span>Try a different query.</span></div>';
      if (state.searchMode === 'metadata') updateSearchPager(data, results.length);
      toast(`${results.length} ${state.searchMode === 'metadata' ? 'metadata match' : state.searchMode === 'text' ? 'text' : state.searchMode} result${results.length === 1 ? '' : 's'} found`);
    } catch (error) { if (request === null) toast(error.message); else if (request === state.searchRequest) $('#search-results').innerHTML = `<div class="results-placeholder"><strong>Search failed</strong><span>${escapeHtml(error.message)}</span></div>`; }
    finally { if (request !== null && request === state.searchRequest) { button.disabled = false; button.innerHTML = `${icon('search', 'icon icon-sm')} ${searchButtonLabel(state.searchMode)} <kbd>↵</kbd>`; state.searchController = null; } }
  }
  function setSearchMode(mode) {
    if (state.searchMode !== mode) {
      state.searchRequest++; state.searchController?.abort(); state.searchController = null;
      const button = $('#search-submit'); button.disabled = false;
      $('#search-results').innerHTML = '<div class="results-placeholder"><strong>Ready to search</strong><span>Choose a query and run the search.</span></div>';
      state.searchOffset = 0; state.searchTotal = 0;
      $('#metadata-offset').value = '0';
      $('#search-pager').hidden = true;
    }
    state.searchMode = mode;
    document.querySelectorAll('[data-search-mode]').forEach((button) => button.classList.toggle('active', button.dataset.searchMode === mode));
    $('#vector-query-field').hidden = mode === 'text' || mode === 'metadata';
    $('#text-query-field').hidden = mode === 'vector' || mode === 'metadata' || mode === 'radius';
    $('#metric-field').hidden = mode === 'text' || mode === 'metadata';
    $('#alpha-field').hidden = mode !== 'hybrid';
    $('#radius-controls').hidden = mode !== 'radius';
    $('#metadata-controls').hidden = mode !== 'metadata';
    $('#k-field').hidden = mode === 'metadata' || mode === 'radius';
    $('#vector-advanced').hidden = false;
    $('#max-distance-field').hidden = mode !== 'vector';
    $('#reranking-field').hidden = mode !== 'vector';
    $('#rrf-k-field').hidden = mode !== 'hybrid';
    $('#search-mode-field').hidden = mode === 'text' || mode === 'metadata';
    $('#ef-search-field').hidden = mode === 'text' || mode === 'metadata';
    $('#skip-cache-field').hidden = mode === 'text' || mode === 'metadata';
    syncAdvancedVisibility();
    if (mode !== 'metadata') $('#search-pager').hidden = true;
    $('#search-submit').innerHTML = `${icon('search', 'icon icon-sm')} ${searchButtonLabel(mode)} <kbd>↵</kbd>`;
  }
  function syncAdvancedVisibility() {
    const mode = state.searchMode;
    $('#rerank-lambda-field').hidden = mode !== 'vector' || $('#reranking-method').value !== 'diversity';
    $('#rerank-weights-field').hidden = mode !== 'vector' || $('#reranking-method').value !== 'weighted';
  }
  function updateSearchPager(data, shown) {
    const pager = $('#search-pager');
    const total = Number(data.total ?? 0); const offset = Number(data.offset ?? state.searchOffset); const limit = Number(data.limit ?? state.searchLimit);
    state.searchOffset = offset; state.searchTotal = total; state.searchLimit = limit;
    $('#metadata-offset').value = String(offset);
    pager.hidden = false;
    const from = total ? offset + 1 : 0; const to = offset + shown;
    $('#search-pager-label').textContent = `${formatNumber(from)}–${formatNumber(to)} of ${formatNumber(total)} matches · page ${Math.floor(offset / Math.max(1, limit)) + 1}`;
    $('#search-pager-prev').disabled = offset <= 0;
    $('#search-pager-next').disabled = offset + limit >= total;
  }
  function pageSearch(delta) {
    const next = state.searchOffset + delta * state.searchLimit;
    $('#metadata-offset').value = String(Math.max(0, next));
    runSearch();
  }
  function renderRelationshipGraph(edges) {
    const nodes = new Map(); const visibleEdges = [];
    for (const edge of edges) {
      const src = String(edge.src); const dst = String(edge.dst); const added = Number(!nodes.has(src)) + Number(!nodes.has(dst));
      if (nodes.size + added > 100) continue;
      if (!nodes.has(src)) nodes.set(src, nodes.size);
      if (!nodes.has(dst)) nodes.set(dst, nodes.size);
      visibleEdges.push(edge); if (visibleEdges.length >= 250) break;
    }
    const centerX = 360; const centerY = 205; const radius = Math.min(165, 65 + nodes.size * 1.05);
    const positions = new Map([...nodes].map(([id, index]) => { const angle = -Math.PI / 2 + index * 2 * Math.PI / Math.max(1, nodes.size); return [id, { x: centerX + Math.cos(angle) * radius, y: centerY + Math.sin(angle) * radius }]; }));
    const lines = visibleEdges.map((edge) => { const src = positions.get(String(edge.src)); const dst = positions.get(String(edge.dst)); const weight = Number(edge.weight); return `<line class="graph-edge" x1="${src.x.toFixed(1)}" y1="${src.y.toFixed(1)}" x2="${dst.x.toFixed(1)}" y2="${dst.y.toFixed(1)}"><title>${escapeHtml(edge.src)} → ${escapeHtml(edge.dst)} · distance ${Number.isFinite(weight) ? weight.toFixed(5) : '—'}</title></line>`; }).join('');
    const circles = [...nodes].map(([id]) => { const point = positions.get(id); const label = id.length > 9 ? `${id.slice(0, 6)}…${id.slice(-2)}` : id; return `<g class="graph-node" data-edit="${escapeHtml(id)}" role="button" tabindex="0" aria-label="Open vector ${escapeHtml(id)}"><circle cx="${point.x.toFixed(1)}" cy="${point.y.toFixed(1)}" r="15"/><text x="${point.x.toFixed(1)}" y="${(point.y + 3).toFixed(1)}">${escapeHtml(label)}</text><title>Open vector ${escapeHtml(id)}</title></g>`; }).join('');
    return `<div class="graph-visualization-wrap"><svg class="graph-visualization" viewBox="0 0 720 410" role="group" aria-label="Relationship graph showing ${nodes.size} vectors and ${visibleEdges.length} edges"><g>${lines}</g><g>${circles}</g></svg>${edges.length > visibleEdges.length ? `<div class="graph-visualization-note">Showing ${formatNumber(visibleEdges.length)} edges and ${formatNumber(nodes.size)} vectors in the graph; the table includes all ${formatNumber(edges.length)} edges.</div>` : ''}</div>`;
  }
  function renderCommunityResults() {
    const pageSize = 50; const idPageSize = 12; const total = state.communityGroups.length; const pageCount = Math.max(1, Math.ceil(total / pageSize));
    state.communityPage = Math.max(0, Math.min(state.communityPage, pageCount - 1));
    const start = state.communityPage * pageSize; const groups = state.communityGroups.slice(start, start + pageSize);
    const cards = groups.map(([label, ids], localIndex) => {
      const index = start + localIndex; const idPage = state.communityIdPages.get(index) || 0; const idStart = idPage * idPageSize; const shownIds = ids.slice(idStart, idStart + idPageSize);
      const idControls = ids.length > idPageSize ? `<span class="community-page-label">${formatNumber(idStart + 1)}–${formatNumber(Math.min(idStart + idPageSize, ids.length))} of ${formatNumber(ids.length)}</span><button type="button" class="community-more" data-community-more="${index}" ${idStart + idPageSize >= ids.length ? 'disabled' : ''}>${idStart + idPageSize >= ids.length ? 'End' : `Show next 12 ${icon('arrow-right', 'icon icon-xs')}`}</button>` : '';
      return `<article class="community-card"><div><span>COMMUNITY ${escapeHtml(label)}</span><strong>${formatNumber(ids.length)}</strong></div><p>${shownIds.map((id) => vectorLink(id)).join(' ')}</p><div class="community-card-pages">${idControls}</div></article>`;
    }).join('');
    const range = total ? `${formatNumber(start + 1)}–${formatNumber(Math.min(start + pageSize, total))} of ${formatNumber(total)} communities` : '0 communities';
    return `<div class="graph-result-heading"><strong>${formatNumber(total)} communities · ${formatNumber(state.communityCount)} vectors</strong><span>Groups sorted by size</span></div><div class="community-grid">${cards}</div><div class="community-pagination"><span>${range}</span><button type="button" data-community-page="prev" ${state.communityPage === 0 ? 'disabled' : ''}>Previous</button><span>Page ${state.communityPage + 1} of ${pageCount}</span><button type="button" data-community-page="next" ${state.communityPage + 1 >= pageCount ? 'disabled' : ''}>Next</button></div>`;
  }
  async function runGraphAnalysis() {
    const button = $('#graph-run'); const kNeighbors = Number($('#graph-k').value); const maxDistance = Number($('#graph-distance').value); const filterText = $('#graph-filters').value.trim();
    if (!Number.isInteger(kNeighbors) || kNeighbors < 1 || kNeighbors > 1000) { toast('Neighbors must be between 1 and 1,000.'); return; }
    if (!Number.isFinite(maxDistance) || maxDistance < 0) { toast('Maximum distance must be a non-negative number.'); return; }
    let filters;
    try { if (filterText) { filters = parseUserJson(filterText); if (!filters || (Array.isArray(filters) && !filters.length) || typeof filters !== 'object') throw new Error('Metadata filter must be a JSON object or condition array.'); } }
    catch (error) { toast(error instanceof SyntaxError ? 'Metadata filter must be valid JSON.' : error.message); return; }
    const mode = state.graphMode; const path = mode === 'communities' ? '/api/search/communities' : '/api/search/relationships';
    const payload = { kNeighbors, maxDistance }; if (filters) payload.filters = '__NBASE_RAW_FILTERS__';
    let body = JSON.stringify(payload); if (filters) body = body.replace('"filters":"__NBASE_RAW_FILTERS__"', `"filters":${filterText}`);
    const request = ++state.graphRequest; state.graphController?.abort(); const controller = new AbortController(); state.graphController = controller;
    button.disabled = true; button.textContent = 'Analyzing…'; $('#graph-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Building graph view</strong></div>';
    try {
      const data = await api(path, { method: 'POST', body, signal: controller.signal });
      if (request !== state.graphRequest) return;
      if (mode === 'relationships') {
        const edges = data.edges || [];
        $('#graph-results').innerHTML = edges.length ? `<div class="graph-result-heading"><strong>${formatNumber(edges.length)} relationships</strong><span>Edge weight is the vector distance</span></div>${renderRelationshipGraph(edges)}<div class="table-scroll"><table><thead><tr><th>SOURCE ID</th><th>DESTINATION ID</th><th>WEIGHT</th></tr></thead><tbody>${edges.map((edge) => `<tr><td>${vectorLink(edge.src)}</td><td>${vectorLink(edge.dst)}</td><td>${Number(edge.weight).toFixed(5)}</td></tr>`).join('')}</tbody></table></div>` : '<div class="results-placeholder"><strong>No relationships found</strong><span>Try increasing the maximum distance or neighbor count.</span></div>';
      } else {
        const communities = data.communities || []; const grouped = new Map();
        for (const item of communities) { const key = String(item.community); if (!grouped.has(key)) grouped.set(key, []); grouped.get(key).push(String(item.id)); }
        state.communityGroups = [...grouped.entries()].sort((a, b) => b[1].length - a[1].length); state.communityCount = communities.length; state.communityPage = 0; state.communityIdPages = new Map();
        $('#graph-results').innerHTML = state.communityGroups.length ? renderCommunityResults() : '<div class="results-placeholder"><strong>No communities found</strong><span>Try different graph thresholds.</span></div>';
      }
    } catch (error) { if (request === state.graphRequest) $('#graph-results').innerHTML = `<div class="results-placeholder"><strong>Graph analysis failed</strong><span>${escapeHtml(error.message)}</span></div>`; }
    finally { if (request === state.graphRequest) { button.disabled = false; button.innerHTML = `Analyze graph ${icon('arrow-right', 'icon icon-xs')}`; state.graphController = null; } }
  }
  function batchResultLimit(mode) { return mode === 'vector' ? 1000 : 10000; }
  function updateBatchMode() {
    const mode = $('#batch-mode').value; const isText = mode === 'text'; const isHybrid = mode === 'hybrid'; const isRadius = mode === 'radius';
    state.batchRequest++; state.batchController?.abort(); state.batchController = null;
    const button = $('#batch-run'); button.disabled = false; button.innerHTML = `${icon('batch', 'icon icon-sm')} Run batch <kbd>⌘ ↵</kbd>`;
    $('#batch-results').innerHTML = '<div class="results-placeholder"><strong>Ready for batch search</strong><span>Choose a mode and enter queries.</span></div>';
    $('#batch-alpha-field').hidden = !isHybrid; $('#batch-distance-field').hidden = isText || isHybrid;
    $('#batch-advanced').hidden = false; $('#batch-rrf-field').hidden = !isHybrid;
    $('#batch-mode-field').hidden = isText; $('#batch-ef-field').hidden = isText;
    $('#batch-metric-field').hidden = isText; $('#batch-skip-cache').closest('label').hidden = isText;
    const includeText = $('#batch-include-text');
    if (!includeText.dataset.userTouched) includeText.checked = isText || isHybrid;
    $('#batch-k-label').innerHTML = isRadius ? 'MAX RESULTS' : 'RESULTS <small>k</small>';
    const maxK = batchResultLimit(mode); const kInput = $('#batch-k'); kInput.max = String(maxK);
    if (Number(kInput.value) > maxK) kInput.value = String(maxK);
    kInput.title = `Server limit: 1–${formatNumber(maxK)} results for this batch mode`;
    $('#batch-query-hint').textContent = isText ? 'JSON array of strings' : isHybrid ? 'JSON array of {query?, text?} objects' : 'JSON array of vectors';
    $('#batch-queries').placeholder = isText ? '["first search", "second search"]' : isHybrid ? '[{"query":[0.1, 0.2, ...], "text":"description"}, {"text":"text only"}]' : '[[0.1, 0.2, ...], [0.8, -0.1, ...]]';
  }
  async function runBatchSearch() {
    const button = $('#batch-run'); const mode = $('#batch-mode').value; const raw = $('#batch-queries').value.trim();
    let queries; try { queries = parseUserJson(raw); } catch { toast('Queries must be valid JSON without duplicate object keys.'); return; }
    const maxQueries = mode === 'vector' || mode === 'radius' ? 10000 : 1000;
    if (!Array.isArray(queries) || !queries.length || queries.length > maxQueries) { toast(`Enter between 1 and ${formatNumber(maxQueries)} queries.`); return; }
    try {
      if (mode === 'vector' || mode === 'radius') queries.forEach((query, index) => validateQueryVector(query, `Query ${index + 1}`));
      else if (mode === 'text') { if (queries.some((query) => typeof query !== 'string')) throw new Error('Every text query must be a string.'); }
      else queries.forEach((query, index) => {
        if (!query || typeof query !== 'object' || Array.isArray(query)) throw new Error(`Query ${index + 1} must be an object.`);
        if (query.query != null) validateQueryVector(query.query, `Query ${index + 1} vector`);
        if (query.text != null && typeof query.text !== 'string') throw new Error(`Query ${index + 1} text must be a string.`);
        if (query.query == null && (typeof query.text !== 'string' || !query.text.trim())) throw new Error(`Query ${index + 1} needs a vector, non-empty text, or both.`);
      });
    } catch (error) { toast(error.message); return; }
    const k = Number($('#batch-k').value); const maxK = batchResultLimit(mode);
    if (!Number.isInteger(k) || k < 1 || k > maxK) { toast(`Results must be between 1 and ${formatNumber(maxK)} for this search type.`); return; }
    const threads = Number($('#batch-threads').value); if (!Number.isInteger(threads) || threads < 0 || threads > 64) { toast('Threads must be between 0 and 64.'); return; }
    let filters; const filterText = $('#batch-filters').value.trim();
    try { if (filterText) { filters = parseUserJson(filterText); if (!filters || (Array.isArray(filters) && !filters.length) || typeof filters !== 'object') throw new Error('Metadata filter must be a JSON object or condition array.'); } } catch (error) { toast(error instanceof SyntaxError ? 'Metadata filter must be valid JSON without duplicate object keys.' : error.message); return; }
    const path = mode === 'text' ? '/api/search/text/batch' : mode === 'hybrid' ? '/api/search/hybrid/batch' : mode === 'radius' ? '/api/search/radius/batch' : '/api/search/batch';
    const payload = { queries, ...(mode === 'radius' ? { maxDistance: Number($('#batch-distance').value), maxResults: k } : { k }), includeMetadata: $('#batch-include-metadata').checked, includeText: $('#batch-include-text').checked, includeVectors: $('#batch-include-vectors').checked, threads };
    if (mode === 'vector' && $('#batch-distance').value.trim()) payload.maxDistance = Number($('#batch-distance').value);
    if (mode === 'hybrid') payload.alpha = Number($('#batch-alpha').value);
    if (mode !== 'text') {
      const engineMode = $('#batch-engine-mode').value; if (engineMode) payload.mode = engineMode;
      const efSearch = $('#batch-ef-search').value.trim();
      if (efSearch) { const ef = Number(efSearch); if (!Number.isInteger(ef) || ef < 1 || ef > 100000) { toast('efSearch must be an integer between 1 and 100,000.'); return; } payload.efSearch = ef; }
      if ($('#batch-skip-cache').checked) payload.skipCache = true;
      const metric = $('#batch-metric').value; if (metric) payload.metric = metric;
    }
    if (mode === 'hybrid') { const rrfK = Number($('#batch-rrf-k').value); if (!Number.isInteger(rrfK) || rrfK < 1 || rrfK > 10000) { toast('RRF k must be between 1 and 10,000.'); return; } payload.rrfK = rrfK; }
    if (filters) payload.filters = '__NBASE_RAW_FILTERS__';
    if (mode === 'radius' && (!Number.isFinite(payload.maxDistance) || payload.maxDistance < 0)) { toast('Maximum distance must be a non-negative number.'); return; }
    if (mode === 'vector' && payload.maxDistance != null && (!Number.isFinite(payload.maxDistance) || payload.maxDistance < 0)) { toast('Maximum distance must be a non-negative number.'); return; }
    if (mode === 'hybrid' && (!Number.isFinite(payload.alpha) || payload.alpha < 0 || payload.alpha > 1)) { toast('Vector weight must be between 0 and 1.'); return; }
    const request = ++state.batchRequest; state.batchController?.abort(); const controller = new AbortController(); state.batchController = controller;
    button.disabled = true; button.textContent = 'Searching…'; $('#batch-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Running batch queries</strong></div>';
    try {
      const maxDisplayedHits = 20000; let displayedHits = 0;
      const runQueries = async (queryBatch) => {
        const batchPayload = { ...payload, queries: queryBatch };
        let body = JSON.stringify(batchPayload); if (filters) body = body.replace('"filters":"__NBASE_RAW_FILTERS__"', `"filters":${filterText}`);
        let data;
        for (let attempt = 0; ; attempt++) {
          try { data = await api(path, { method: 'POST', body, signal: controller.signal }); break; }
          catch (error) {
            if (error.status === 429 && attempt < 4) {
              const delay = (attempt + 1) * 1000; button.textContent = `Rate limited · retrying in ${delay / 1000}s`;
              await waitForTaskDelay({ controller }, delay); button.textContent = 'Searching…'; continue;
            }
            if (error.status !== 413 && !error.responseTooLarge) throw error;
            if (queryBatch.length <= 1) throw new Error('A single query exceeds the server request/response limit; reduce query size or k and try again.');
            const midpoint = Math.floor(queryBatch.length / 2);
            const first = await runQueries(queryBatch.slice(0, midpoint));
            const second = await runQueries(queryBatch.slice(midpoint));
            return first.concat(second);
          }
        }
        if (!Array.isArray(data?.results) || data.results.length !== queryBatch.length || data.results.some((hits) => !Array.isArray(hits))) throw new Error(`Server returned an invalid result list for ${queryBatch.length} queries.`);
        const batchHits = data.results.reduce((count, hits) => count + hits.length, 0);
        if (displayedHits + batchHits > maxDisplayedHits) throw new Error(`Batch search returned more than ${formatNumber(maxDisplayedHits)} matches. Reduce k or run fewer queries at a time to keep the results view responsive.`);
        displayedHits += batchHits;
        return data.results;
      };
      const batches = await runQueries(queries);
      if (request !== state.batchRequest) return;
      const queryLabel = (query, index) => mode === 'text' ? query : mode === 'hybrid' ? (query.text || (query.query ? `Vector query (${query.query.length}d)` : `Query ${index + 1}`)) : `Vector query (${query.length}d)`;
      $('#batch-results').innerHTML = batches.map((hits, index) => `<article class="batch-result"><div class="batch-result-heading"><strong>${String(index + 1).padStart(2, '0')} · ${escapeHtml(queryLabel(queries[index], index))}</strong><span>${formatNumber(hits.length)} matches</span></div>${hits.length ? hits.map((hit) => `<div class="result-row"><div><div class="result-id">${vectorLink(hit.id)}</div>${resultDetailHtml(hit)}</div><span class="result-distance">${hit.distance == null ? Number(hit.score || 0).toFixed(5) : Number(hit.distance).toFixed(5)}</span></div>`).join('') : '<div class="batch-no-hits">No matches</div>'}</article>`).join('') || '<div class="results-placeholder"><strong>No results</strong></div>';
      toast(`Batch complete · ${queries.length} queries`);
    } catch (error) { if (request === state.batchRequest) $('#batch-results').innerHTML = `<div class="results-placeholder"><strong>Batch search failed</strong><span>${escapeHtml(error.message)}</span></div>`; }
    finally { if (request === state.batchRequest) { button.disabled = false; button.innerHTML = `${icon('batch', 'icon icon-sm')} Run batch <kbd>⌘ ↵</kbd>`; state.batchController = null; } }
  }
  async function exportVectors() {
    const button = $('#export-button'); button.disabled = true;
    let task; let writable = null; let exportDb = null; let exportDbName = ''; let exportedRecords = 0; let exportBytes = 0; const selectedIds = [...state.selectedIds]; const selectedOnly = selectedIds.length > 0;
    const filterRaw = selectedOnly ? '' : ($('#vector-filter').value || '').trim();
    const exportFiltered = !selectedOnly && Boolean($('#export-filter-scope')?.checked);
    let exportFilterText = '';
    if (exportFiltered) {
      if (!filterRaw) { toast('Enter a metadata filter in the table filter box, then enable “Filter only”.'); return; }
      let parsedFilter;
      try { parsedFilter = parseUserJson(filterRaw); } catch { toast('The filter must be valid JSON without duplicate object keys.'); return; }
      if (!parsedFilter || typeof parsedFilter !== 'object' || (Array.isArray(parsedFilter) ? !parsedFilter.length : !Object.keys(parsedFilter).length)) { toast('Metadata filters must be a non-empty JSON object or condition array.'); return; }
      exportFilterText = filterRaw;
    }
    const filename = `nbase-${selectedOnly ? 'selected-' : exportFiltered ? 'filtered-' : ''}vectors-${new Date().toISOString().slice(0, 10)}.ndjson`;
    try {
      if ('showSaveFilePicker' in window) {
        const handle = await window.showSaveFilePicker({
          suggestedName: filename,
          types: [{ description: 'NDJSON files', accept: { 'application/x-ndjson': ['.ndjson'] } }],
        });
        writable = await handle.createWritable();
      } else { exportDb = await openExportStore(); exportDbName = exportDb.name; }
      const stats = selectedOnly || exportFiltered ? null : await api('/stats');
      let total;
      if (exportFiltered) { const countData = await api('/api/vectors/count', { method: 'POST', body: `{"filters":${exportFilterText}}` }); total = Number(countData.count || 0); }
      else total = selectedOnly ? selectedIds.length : Number(stats.active_vectors || 0);
      if (!total) { if (writable) { await writable.abort(); writable = null; } toast(exportFiltered ? 'No vectors match this filter.' : 'There are no vectors to export.'); return; }
      task = beginTask(selectedOnly ? 'Exporting selected vectors' : exportFiltered ? 'Exporting vectors matching the filter' : 'Exporting vectors', total);
      const pageSize = exportFiltered ? 1024 : 512;
      const collectFilteredIds = async (offset, limit) => {
        ensureTaskActive(task);
        const body = `{"filters":${exportFilterText},"offset":${offset},"limit":${limit},"includeMetadata":false,"includeVectors":false,"includeText":false}`;
        const data = await apiWithTaskRetry(task, '/api/search/metadata', { method: 'POST', body });
        const rows = Array.isArray(data.results) ? data.results : [];
        updateTask(task, `Matched ${formatNumber(Math.min(offset + rows.length, total))} of ${formatNumber(total)} vectors`);
        return rows.map((row) => String(row.id));
      };
      const writeExportBatch = async (ids, offset) => {
        ensureTaskActive(task);
        const body = JSON.stringify({ ids: ids.map(String), includeVectors: true, includeMetadata: true, includeText: true });
        let ndjson;
        try { ndjson = await apiWithTaskRetry(task, '/api/vectors/export', { method: 'POST', body, responseType: 'text' }); }
        catch (error) {
          if (error.status !== 413 && !error.responseTooLarge) throw error;
          if (ids.length <= 1) throw new Error(`Vector ${ids[0]} exceeds Studio’s 64 MiB per-response limit or the server response-size limit. Reduce its payload or export through the backup CLI.`);
          const midpoint = Math.floor(ids.length / 2);
          await writeExportBatch(ids.slice(0, midpoint), offset);
          await writeExportBatch(ids.slice(midpoint), offset + midpoint);
          return;
        }
        ensureTaskActive(task);
        const lines = ndjson ? ndjson.split('\n') : [];
        if (lines.at(-1) === '') lines.pop();
        if (lines.length !== ids.length) throw new Error(`Server exported ${lines.length} of ${ids.length} requested records in a batch.`);
        for (let index = 0; index < lines.length; index++) {
          const record = validateExportRecord(lines[index], offset + index + 1);
          if (record.id !== String(ids[index])) throw new Error(`Server returned vector ${record.id} where export requested ${ids[index]}.`);
        }
        if (ndjson) {
          if (!ndjson.endsWith('\n')) ndjson += '\n';
          if (writable) await writable.write(ndjson);
          else {
            const batchBytes = new TextEncoder().encode(ndjson).byteLength;
            if (exportBytes + batchBytes > 256 * 1024 * 1024) throw new Error('This browser cannot safely download exports larger than 256 MB. Use a browser that supports Save to File, or export in smaller selected batches.');
            await storeExportChunk(exportDb, offset, ndjson); exportBytes += batchBytes;
          }
          exportedRecords += lines.length;
        }
        task.completed += ids.length; updateTask(task);
      };
      for (let offset = 0; offset < total; offset += pageSize) {
        ensureTaskActive(task);
        const ids = selectedOnly
          ? selectedIds.slice(offset, offset + pageSize)
          : exportFiltered
            ? await collectFilteredIds(offset, pageSize)
            : (await apiWithTaskRetry(task, `/api/vectors?offset=${offset}&limit=${Math.min(pageSize, total - offset)}`, {})).ids?.map(String) || [];
        if (!ids.length) break;
        await writeExportBatch(ids, offset);
      }
      if (task.cancelled) throw new Error(`Cancelled after ${formatNumber(task.completed)} records.`);
      if (exportedRecords !== total) {
        if (exportFiltered && exportedRecords > 0) toast(`Exported ${formatNumber(exportedRecords)} of ${formatNumber(total)} matching vectors`);
        else throw new Error(`Server exported ${formatNumber(exportedRecords)} of ${formatNumber(total)} requested vectors.`);
      }
      if (!exportedRecords) { if (writable) { await writable.abort(); writable = null; } toast('No vectors were available to export.'); finishTask(task, 'Export complete'); return; }
      if (writable) { await writable.close(); writable = null; }
      else {
        const chunks = await readExportChunks(exportDb);
        const blob = new Blob(chunks, { type: 'application/x-ndjson' });
        const url = URL.createObjectURL(blob); const anchor = document.createElement('a'); anchor.href = url; anchor.download = filename; document.body.appendChild(anchor); anchor.click(); anchor.remove(); setTimeout(() => URL.revokeObjectURL(url), 1000);
      }
      toast(`Exported ${formatNumber(exportedRecords)} ${selectedOnly ? 'selected ' : exportFiltered ? 'filter-matching ' : ''}vectors as NDJSON`); finishTask(task, 'Export complete');
    } catch (error) {
      if (writable) { try { await writable.abort(); } catch {} writable = null; }
      if (error.name !== 'AbortError') toast(`Export ${task?.cancelled ? 'cancelled' : 'failed'}: ${error.message}`);
      if (task) finishTask(task, task.cancelled ? 'Export cancelled' : 'Export failed');
    }
    finally { if (exportDb) { try { exportDb.close(); } catch {} } if (exportDbName) await deleteExportStore(exportDbName); if (!task || task.connectionGeneration === state.connectionGeneration) button.disabled = false; }
  }
  function openExportStore() {
    return new Promise((resolve, reject) => {
      const request = indexedDB.open(`nbase-export-${Date.now()}-${Math.random().toString(36).slice(2)}`, 1);
      request.onupgradeneeded = () => request.result.createObjectStore('chunks', { keyPath: 'offset' });
      request.onsuccess = () => resolve(request.result); request.onerror = () => reject(request.error || new Error('Could not open temporary export storage.'));
    });
  }
  function validateExportRecord(line, lineNumber) {
    let record;
    try { rejectDuplicateJsonKeys(line); } catch (error) { throw new Error(`Export record ${lineNumber} has invalid JSON: ${error.message}`); }
    try { record = JSON.parse(preserveIdPrecision(line)); } catch { throw new Error(`Export record ${lineNumber} is not valid JSON.`); }
    if (!record || typeof record !== 'object' || Array.isArray(record) || typeof record.id !== 'string' || !validId(record.id)) throw new Error(`Export record ${lineNumber} needs an unsigned 64-bit id.`);
    if (!Array.isArray(record.vector) || !record.vector.length || record.vector.some((value) => typeof value !== 'number' || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38)) throw new Error(`Export record ${lineNumber} needs a non-empty vector of finite float32 values.`);
    if (state.stats?.dim && record.vector.length !== Number(state.stats.dim)) throw new Error(`Export record ${lineNumber} has the wrong vector dimension.`);
    if (!record.metadata || typeof record.metadata !== 'object' || Array.isArray(record.metadata)) throw new Error(`Export record ${lineNumber} metadata must be an object.`);
    const rawMetadata = rawObjectProperty(line, 'metadata');
    validateMetadataKeys(record.metadata);
    for (const [key, value] of Object.entries(record.metadata)) {
      if (value === null || typeof value === 'object') throw new Error(`Export record ${lineNumber} metadata field “${key}” must be scalar.`);
      if (typeof value === 'number') {
        if (!Number.isFinite(value)) throw new Error(`Export record ${lineNumber} metadata field “${key}” must be finite.`);
        const rawValue = rawObjectProperty(rawMetadata, key);
        if (/^-?\d+$/.test(rawValue || '')) { const exact = BigInt(rawValue); if (exact < -(1n << 63n) || exact > (1n << 63n) - 1n) throw new Error(`Export record ${lineNumber} metadata field “${key}” exceeds int64.`); }
      }
    }
    if (record.text != null && typeof record.text !== 'string') throw new Error(`Export record ${lineNumber} text must be a string.`);
    return record;
  }
  function storeExportChunk(db, offset, text) {
    return new Promise((resolve, reject) => {
      const transaction = db.transaction('chunks', 'readwrite'); transaction.objectStore('chunks').put({ offset, text });
      transaction.oncomplete = resolve; transaction.onerror = () => reject(transaction.error || new Error('Could not save an export batch.'));
      transaction.onabort = () => reject(transaction.error || new Error('Export storage transaction was aborted.'));
    });
  }
  function readExportChunks(db) {
    return new Promise((resolve, reject) => {
      const request = db.transaction('chunks', 'readonly').objectStore('chunks').getAll();
      request.onsuccess = () => resolve(request.result.sort((a, b) => a.offset - b.offset).map((item) => item.text));
      request.onerror = () => reject(request.error || new Error('Could not read the completed export.'));
    });
  }
  function deleteExportStore(name) {
    return new Promise((resolve) => { const request = indexedDB.deleteDatabase(name); request.onsuccess = request.onerror = request.onblocked = resolve; });
  }
  function openImportIdStore() {
    const name = `nbase-import-ids-${Date.now()}-${Math.random().toString(36).slice(2)}`;
    return new Promise((resolve, reject) => {
      const request = indexedDB.open(name, 1);
      request.onupgradeneeded = () => request.result.createObjectStore('ids', { keyPath: 'id' });
      request.onsuccess = () => resolve({ db: request.result, name });
      request.onerror = () => reject(request.error || new Error('Could not open temporary import validation storage.'));
    });
  }
  function storeImportIds(db, ids) {
    return new Promise((resolve, reject) => {
      const transaction = db.transaction('ids', 'readwrite'); const store = transaction.objectStore('ids'); let duplicateId = '';
      for (const id of ids) { const request = store.add({ id }); request.onerror = () => { if (request.error?.name === 'ConstraintError') duplicateId = id; }; }
      transaction.oncomplete = resolve;
      transaction.onabort = () => reject(new Error(duplicateId ? `Import file repeats vector ID ${duplicateId}.` : 'Could not validate vector IDs in temporary browser storage.'));
      transaction.onerror = () => {};
    });
  }
  function getImportIdBatch(db, afterId, limit) {
    return new Promise((resolve, reject) => {
      const store = db.transaction('ids', 'readonly').objectStore('ids');
      const request = store.getAll(afterId == null ? undefined : IDBKeyRange.lowerBound(afterId, true), limit);
      request.onsuccess = () => resolve(request.result.map((item) => item.id));
      request.onerror = () => reject(request.error || new Error('Could not read staged import IDs.'));
    });
  }
  async function importVectors(filePromise) {
    let completed = 0; let imported = 0; let total = 0; let task; let inFlightBatchSize = 0; let importDb = null; let importDbName = ''; const encoder = new TextEncoder();
    try {
      const file = await filePromise;
      if (!file) return;
      const threads = Number($('#import-threads').value);
      if (!Number.isInteger(threads) || threads < 0 || threads > 64) { toast('Import threads must be an integer between 0 and 64.'); return; }
      task = beginTask('Checking NDJSON file', file.size, 'bytes');
      const importStore = await openImportIdStore(); importDb = importStore.db; importDbName = importStore.name;
      const pendingIds = [];
      let validatedBytes = 0;
      for await (const { line, lineNumber } of readNdjsonLines(file, task.controller.signal)) {
        ensureTaskActive(task); validateNdjsonLine(line, lineNumber);
        const lineBytes = encoder.encode(line).length; if (lineBytes > 768 * 1024) throw new Error(`Line ${lineNumber} exceeds the 768 KB per-record limit.`);
        pendingIds.push(JSON.parse(preserveIdPrecision(line)).id);
        if (pendingIds.length >= 1000) { await storeImportIds(importDb, pendingIds); pendingIds.length = 0; }
        total++; validatedBytes += lineBytes + 1; task.completed = Math.min(file.size, validatedBytes); updateTask(task, `${formatNumber(task.completed)} / ${formatNumber(file.size)} bytes checked · duplicate IDs checked`);
      }
      if (pendingIds.length) await storeImportIds(importDb, pendingIds);
      ensureTaskActive(task);
      if (!total) throw new Error('The selected file is empty.');
      const upsert = $('#import-upsert').checked;
      if (!upsert) {
        task.title = 'Checking target IDs'; task.total = total; task.completed = 0; task.unit = 'records'; $('#task-progress-title').textContent = task.title; updateTask(task);
        let lastId = null; let checked = 0;
        while (checked < total) {
          ensureTaskActive(task);
          const ids = await getImportIdBatch(importDb, lastId, 1000);
          if (!ids.length) throw new Error('Could not read all staged IDs before import.');
          const conflicts = await findExistingIds(task, ids);
          if (conflicts.length) {
            const examples = conflicts.slice(0, 5).join(', ');
            throw new Error(`${formatNumber(conflicts.length)} import IDs already exist in the target (examples: ${examples}). No records were imported; enable Upsert to replace matching IDs.`);
          }
          checked += ids.length; lastId = ids.at(-1); task.completed = checked; updateTask(task, `${formatNumber(checked)} / ${formatNumber(total)} target IDs checked`);
        }
      }
      importDb.close(); importDb = null; await deleteExportStore(importDbName); importDbName = '';
      ensureTaskActive(task);
      if (upsert && !window.confirm('Import in upsert mode? Existing vector IDs will be replaced.')) { finishTask(task); return; }
      task.title = 'Importing vectors'; task.total = total; task.completed = 0; task.unit = 'records'; $('#task-progress-title').textContent = task.title; updateTask(task);
      let batchLines = []; let batchBytes = 0; const maxBatchBytes = 768 * 1024; const maxBatchLines = 10000;
      const sendBatch = async (lines = batchLines) => {
        if (!lines.length) return;
        ensureTaskActive(task);
        inFlightBatchSize = lines.length;
        let result;
        try { result = await apiWithTaskRetry(task, `/api/vectors/import?threads=${threads}${upsert ? '&upsert=true' : ''}`, { method: 'POST', headers: { 'Content-Type': 'application/x-ndjson' }, body: lines.join('\n') }); }
        catch (error) {
          if (error.status !== 413) throw error;
          if (lines.length <= 1) { const sizeError = new Error('A record exceeds the server request-size limit; increase NBASE_MAX_BODY_BYTES before importing it.'); sizeError.status = 413; throw sizeError; }
          inFlightBatchSize = 0;
          const midpoint = Math.floor(lines.length / 2);
          await sendBatch(lines.slice(0, midpoint)); await sendBatch(lines.slice(midpoint));
          if (lines === batchLines) { batchLines = []; batchBytes = 0; }
          return;
        }
        ensureTaskActive(task);
        if (result?.success !== true || result.imported !== lines.length) throw new Error(`Server confirmed ${Number(result?.imported) || 0} of ${lines.length} records in an import batch.`);
        imported += result.imported; completed += lines.length; task.completed = completed; updateTask(task); inFlightBatchSize = 0;
        if (lines === batchLines) { batchLines = []; batchBytes = 0; }
      };
      for await (const { line } of readNdjsonLines(file, task.controller.signal)) {
        ensureTaskActive(task);
        const safeLine = preserveIdPrecision(line, { preserveMetadata: false }); const lineBytes = encoder.encode(safeLine).length;
        if (lineBytes > maxBatchBytes) throw new Error('A normalized NDJSON line exceeds the 768 KB per-record limit.');
        if (batchLines.length && (batchBytes + lineBytes + 1 > maxBatchBytes || batchLines.length >= maxBatchLines)) await sendBatch();
        batchLines.push(safeLine); batchBytes += lineBytes + 1;
      }
      await sendBatch(); ensureTaskActive(task); if (imported !== total) throw new Error(`Server imported ${formatNumber(imported)} of ${formatNumber(total)} records.`); $('#vector-filter').value = ''; state.offset = 0; await loadOverview(); toast(`Imported ${formatNumber(imported)} of ${formatNumber(total)} records`); finishTask(task, 'Import complete');
    } catch (error) {
      const rejected = error.status === 413 || error.status === 429;
      const reportedWrites = error.payload?.vectors_written;
      const partialWrites = error.payload?.partial === true && Number.isInteger(reportedWrites) && reportedWrites >= 0 && reportedWrites <= inFlightBatchSize ? reportedWrites : null;
      const batchStatus = rejected
        ? ` The current batch of ${formatNumber(inFlightBatchSize)} records was rejected before processing; it was not imported.`
        : partialWrites != null
          ? ` The server confirms ${formatNumber(partialWrites)} vector writes in the failed batch; metadata/text may be incomplete. Inspect those IDs.`
          : ` The current batch of up to ${formatNumber(inFlightBatchSize)} records may still be processed by the server; check those IDs before retrying.`;
      const uncertainBatch = inFlightBatchSize ? batchStatus : '';
      if (error.name !== 'AbortError' || !task?.cancelled || inFlightBatchSize) toast(`Import ${task?.cancelled ? 'cancelled' : 'stopped'}${completed ? ` after ${formatNumber(completed)} confirmed records` : ''}${uncertainBatch}${error.name === 'AbortError' ? '.' : `: ${error.message}`}`);
      if (completed || task?.cancelled || inFlightBatchSize) { state.offset = 0; await loadOverview(); }
      if (task) finishTask(task, task.cancelled ? 'Import cancelled' : 'Import stopped');
    }
    finally { if (importDb) { try { importDb.close(); } catch {} } if (importDbName) await deleteExportStore(importDbName); if (!task || task.connectionGeneration === state.connectionGeneration) $('#import-file').value = ''; }
  }
  async function adminAction(action) {
    const labels = { save: 'Snapshot saved', checkpoint: 'WAL checkpoint completed', compact: 'Database compacted', rebuild: 'HNSW index rebuilt' };
    if (action === 'compact' && !window.confirm('Compact the database and rewrite its storage files?')) return;
    if (action === 'rebuild' && !window.confirm('Rebuild the HNSW search graph? Searches may be slower while it runs.')) return;
    const button = document.querySelector(`[data-admin="${action}"]`); const original = button?.innerHTML; if (button) { button.disabled = true; button.querySelector('strong').textContent = `${labels[action] || 'Maintenance'}…`; }
    let task;
    try {
      task = beginTask(labels[action] || 'Running maintenance', 0);
      const result = await apiWithTaskRetry(task, `/api/admin/${action}`, { method: 'POST', body: '{}' });
      ensureTaskActive(task);
      if (result?.success !== true) throw new Error('Server did not confirm that the operation completed.');
      toast(labels[action] || 'Maintenance complete'); finishTask(task, labels[action] || 'Maintenance complete'); await loadOverview();
    } catch (error) {
      if (error.name !== 'AbortError' || !task?.cancelled) toast(task?.cancelled ? `${action} cancelled; the server may still finish an operation it already received.` : `${action} failed: ${error.message}`);
      if (task) finishTask(task, task.cancelled ? `${action} request cancelled` : `${action} failed`);
    } finally { if (button && (!task || task.connectionGeneration === state.connectionGeneration)) { button.disabled = false; button.innerHTML = original; } }
  }
  async function configureCache(clear = false) {
    const rawCapacity = $('#cache-capacity').value.trim();
    const capacity = clear ? Number(state.stats?.cache_capacity ?? rawCapacity) : Number(rawCapacity);
    if ((!clear && !rawCapacity) || !Number.isInteger(capacity) || capacity < 0 || capacity > 4294967295) { toast('Cache capacity must be an integer between 0 and 4,294,967,295.'); return; }
    const buttons = [$('#save-cache'), $('#clear-cache')]; buttons.forEach((button) => { button.disabled = true; });
    try {
      const result = await api('/api/admin/cache', { method: 'POST', body: JSON.stringify({ max_entries: capacity, clear }) });
      if (result?.success !== true || Number(result.cache_capacity) !== capacity || !Number.isFinite(Number(result.cache_entries))) throw new Error('Server returned an invalid cache configuration.');
      $('#cache-summary').textContent = `${formatNumber(result.cache_entries)} cached entries`; toast(clear ? 'Query cache cleared' : `Cache capacity set to ${formatNumber(result.cache_capacity)}`); await loadOverview();
    }
    catch (error) { toast(`Cache update failed: ${error.message}`); }
    finally { buttons.forEach((button) => { button.disabled = false; }); }
  }
  function renderConnectionProfiles(selected = '') {
    const select = $('#connection-profile');
    select.innerHTML = '<option value="">Saved connections…</option>' + state.profiles.map((profile) => `<option value="${escapeHtml(profile.id)}">${escapeHtml(profile.name)}</option>`).join('');
    select.value = state.profiles.some((profile) => profile.id === selected) ? selected : '';
    $('#delete-connection-profile').disabled = !select.value;
    const remember = $('#remember-profile-key'); remember.disabled = !select.value; remember.checked = Boolean(select.value && readProfileSessionKey(select.value));
  }
  function persistConnectionProfiles() { try { localStorage.setItem('nbase-studio-profiles', JSON.stringify(state.profiles)); return true; } catch (error) { toast(`Could not save connection profiles in this browser: ${error.message}`); return false; } }
  const modalTriggers = new WeakMap();
  function openModal(id, trigger = document.activeElement) {
    const backdrop = $(`#${id}`); const dialog = backdrop.querySelector('.settings-modal');
    if (!backdrop.classList.contains('open')) modalTriggers.set(backdrop, trigger instanceof HTMLElement ? trigger : null);
    backdrop.classList.add('open'); backdrop.setAttribute('aria-hidden', 'false');
    requestAnimationFrame(() => {
      if (!backdrop.classList.contains('open')) return;
      const first = [...dialog.querySelectorAll('a[href], button:not([disabled]), input:not([disabled]), select:not([disabled]), textarea:not([disabled]), [tabindex]:not([tabindex="-1"])')].find((element) => element.getClientRects().length);
      (first || dialog).focus();
    });
  }
  function closeModal(id) {
    const backdrop = $(`#${id}`); if (!backdrop.classList.contains('open')) return;
    if (id === 'api-explorer-modal') {
      state.apiExplorerRequest++; state.apiExplorerController?.abort(); state.apiExplorerController = null;
      $('#api-send').disabled = false; $('#api-cancel').hidden = true; $('#api-cancel').disabled = false;
    }
    if (id === 'filter-delete-modal') {
      clearTimeout(state.filterDeleteTimer); state.filterDeleteTimer = null;
      state.filterDeleteRequest++; state.filterDeleteController?.abort(); state.filterDeleteController = null;
    }
    backdrop.classList.remove('open'); backdrop.setAttribute('aria-hidden', 'true');
    const trigger = modalTriggers.get(backdrop); modalTriggers.delete(backdrop);
    if (trigger?.isConnected) trigger.focus();
  }
  function openSettings() { $('#server-url').value = state.base; $('#api-key').value = state.key; renderConnectionProfiles(state.activeProfileId); $('#connection-test-status').textContent = ''; $('#connection-test-status').className = 'connection-test-status'; openModal('settings-modal'); }
  function closeSettings() { closeModal('settings-modal'); }
  function invalidateConnectionCheck() { state.settingsRequest++; $('#test-connection').disabled = false; $('#save-connection').disabled = false; }
  function connectionDraft() {
    const url = new URL($('#server-url').value.trim());
    if (!['http:', 'https:'].includes(url.protocol)) throw new Error('Use an HTTP or HTTPS URL.');
    if (url.username || url.password || url.search || url.hash) throw new Error('Put credentials in the API key field, not in the URL. Remove query parameters and fragments.');
    const pathSegments = url.pathname.split('/');
    for (const segment of pathSegments) {
      let decoded; try { decoded = decodeURIComponent(segment); } catch { throw new Error('The server URL path contains invalid percent encoding.'); }
      if (decoded === '.' || decoded === '..') throw new Error('Remove dot segments from the server URL path.');
    }
    return { base: url.origin + url.pathname.replace(/\/+$/, ''), key: $('#api-key').value.trim() };
  }
  async function verifyConnection(draft) {
    const [health, stats] = await withRequestTimeout((signal) => Promise.all([
      requestAt(draft.base, draft.key, '/health', { signal }),
      requestAt(draft.base, draft.key, '/stats', { signal }),
    ]), 'Connection check');
    if (!health || health.status !== 'ok' || typeof health.version !== 'string' || typeof health.simd !== 'string') throw new Error('The server did not return a valid nbase health response.');
    return { health, stats: validateStats(stats) };
  }
  async function testConnection() {
    const request = ++state.settingsRequest;
    const button = $('#test-connection'); const save = $('#save-connection'); button.disabled = true; save.disabled = true;
    const status = $('#connection-test-status'); status.className = 'connection-test-status'; status.textContent = 'Checking health and database access…';
    try { const draft = connectionDraft(); const { health, stats } = await verifyConnection(draft); if (request !== state.settingsRequest) return; status.classList.add('success'); status.textContent = `Connected · nbase ${health.version || ''} · ${formatNumber(stats.dim)} dimensions · ${formatNumber(stats.active_vectors)} vectors`; }
    catch (error) { if (request === state.settingsRequest) { status.classList.add('error'); status.textContent = error.message; } }
    finally { if (request === state.settingsRequest) { button.disabled = false; save.disabled = false; } }
  }
  async function saveConnection(event) {
    const request = ++state.settingsRequest;
    event.preventDefault(); const button = $('#save-connection'); const test = $('#test-connection'); button.disabled = true; test.disabled = true;
    const status = $('#connection-test-status'); status.className = 'connection-test-status'; status.textContent = 'Verifying connection before saving…';
    try {
      const draft = connectionDraft(); await verifyConnection(draft);
      if (request !== state.settingsRequest) return;
      const instanceChanged = state.base !== draft.base || state.key !== draft.key;
      const selectedProfile = $('#connection-profile').value; const profile = state.profiles.find((item) => item.id === selectedProfile);
      const previousProfile = profile ? { base: profile.base } : null;
      const previousProfileKey = profile ? readProfileSessionKey(profile.id) : null; let profileKeyTouched = false; let profileKeyPersistenceFailed = false;
      let previousUrl; let previousKey; let storageSnapshot = false;
      try {
        try { previousUrl = localStorage.getItem('nbase-studio-url'); } catch { storageUnavailable = true; }
        try { previousKey = sessionStorage.getItem('nbase-studio-key'); } catch { storageUnavailable = true; }
        storageSnapshot = true;
        try { localStorage.setItem('nbase-studio-url', draft.base); } catch { storageUnavailable = true; }
        try { if (draft.key) sessionStorage.setItem('nbase-studio-key', draft.key); else sessionStorage.removeItem('nbase-studio-key'); } catch { storageUnavailable = true; }
        if (profile && ($('#remember-profile-key').checked && draft.key || previousProfileKey != null)) {
          profileKeyTouched = true;
          if (!writeProfileSessionKey(profile.id, $('#remember-profile-key').checked ? draft.key : '')) { storageUnavailable = true; profileKeyPersistenceFailed = true; }
        }
        if (profile) {
          profile.base = draft.base;
          if (!persistConnectionProfiles()) {
            profile.base = previousProfile.base;
            if (profileKeyTouched) { if (!writeProfileSessionKey(profile.id, previousProfileKey || '')) profileKeyPersistenceFailed = true; profileKeyTouched = false; }
            storageUnavailable = true;
          }
        }
        if (request !== state.settingsRequest) return;
      } catch (error) {
        if (profile && previousProfile) { profile.base = previousProfile.base; try { localStorage.setItem('nbase-studio-profiles', JSON.stringify(state.profiles)); } catch {} }
        if (profile && profileKeyTouched && !writeProfileSessionKey(profile.id, previousProfileKey || '')) profileKeyPersistenceFailed = true;
        if (storageSnapshot) {
          try { if (previousUrl == null) localStorage.removeItem('nbase-studio-url'); else localStorage.setItem('nbase-studio-url', previousUrl); } catch {}
          try { if (previousKey == null) sessionStorage.removeItem('nbase-studio-key'); else sessionStorage.setItem('nbase-studio-key', previousKey); } catch {}
        }
        throw new Error(`Could not save connection settings in this browser: ${error.message}`);
      }
      state.base = draft.base; state.key = draft.key;
      state.activeProfileId = profile && profile.base === draft.base ? profile.id : '';
      const storageWarnings = [];
      if (storageUnavailable) storageWarnings.push('Some browser storage could not be updated; this connection may not persist after this tab closes.');
      if (profileKeyPersistenceFailed) storageWarnings.push($('#remember-profile-key').checked && draft.key ? 'The connection works, but its profile key could not be remembered in this tab.' : 'The connection works, but the old profile key could not be cleared from this tab.');
      if (storageWarnings.length) toast(storageWarnings.join(' '));
      if (instanceChanged) resetServerView();
      status.classList.add('success'); status.textContent = 'Connection saved for this session.'; closeSettings(); state.offset = 0; state.selectedIds.clear(); await loadOverview();
    } catch (error) { if (request === state.settingsRequest) { status.classList.add('error'); status.textContent = error.message; } }
    finally { if (request === state.settingsRequest) { button.disabled = false; test.disabled = false; } }
  }
  $('#connection-profile').addEventListener('change', (event) => {
    invalidateConnectionCheck();
    const profile = state.profiles.find((item) => item.id === event.currentTarget.value);
    $('#delete-connection-profile').disabled = !profile;
    const remember = $('#remember-profile-key'); remember.disabled = !profile;
    if (!profile) { remember.checked = false; return; }
    const rememberedKey = readProfileSessionKey(profile.id);
    $('#server-url').value = profile.base; $('#api-key').value = rememberedKey || ''; remember.checked = Boolean(rememberedKey);
    $('#connection-test-status').textContent = rememberedKey ? 'Profile and its tab-session key loaded. Test it, then save to connect.' : 'Profile loaded. Enter its API key if required, test it, then save to connect.'; $('#connection-test-status').className = 'connection-test-status';
  });
  ['#server-url', '#api-key'].forEach((selector) => $(selector).addEventListener('input', invalidateConnectionCheck));
  $('#save-connection-profile').addEventListener('click', () => {
    let draft; try { draft = connectionDraft(); } catch (error) { toast(error.message); return; }
    const defaultName = (() => { try { return new URL(draft.base).host; } catch { return 'nbase instance'; } })();
    const name = window.prompt('Name this connection profile', defaultName)?.trim(); if (!name) return;
    const existing = state.profiles.find((item) => item.name.toLowerCase() === name.toLowerCase());
    const previous = existing ? { base: existing.base } : null;
    const previousProfileKey = existing ? readProfileSessionKey(existing.id) : null;
    if (existing) { existing.base = draft.base; }
    else {
      if (state.profiles.length >= 20) { toast('You can save up to 20 connection profiles.'); return; }
      state.profiles.push({ id: `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`, name, base: draft.base });
    }
    if (!persistConnectionProfiles()) { if (existing) { existing.base = previous.base; } else { state.profiles.pop(); } renderConnectionProfiles(existing?.id || ''); return; }
    if (existing && previousProfileKey != null && !writeProfileSessionKey(existing.id, '')) toast('The profile was saved, but its remembered tab key could not be cleared.');
    if (existing?.id === state.activeProfileId && existing.base !== state.base) state.activeProfileId = '';
    renderConnectionProfiles(existing?.id || state.profiles[state.profiles.length - 1].id);
    $('#api-key').value = ''; invalidateConnectionCheck(); $('#connection-test-status').textContent = `Profile “${name}” saved without its API key. Enter the key to test and connect.`; $('#connection-test-status').className = 'connection-test-status success';
  });
  $('#delete-connection-profile').addEventListener('click', () => {
    const id = $('#connection-profile').value; const profile = state.profiles.find((item) => item.id === id); if (!profile) return;
    if (!window.confirm(`Delete connection profile “${profile.name}” from this browser?`)) return;
    const previous = state.profiles; state.profiles = state.profiles.filter((item) => item.id !== id); if (!persistConnectionProfiles()) { state.profiles = previous; return; } renderConnectionProfiles('');
    if (state.activeProfileId === id) state.activeProfileId = '';
    if (!writeProfileSessionKey(id, '')) toast('Profile was deleted, but its tab-session key could not be cleared.');
    $('#connection-test-status').textContent = 'Connection profile deleted.'; $('#connection-test-status').className = 'connection-test-status';
  });
  function openVectorModal(record = null) {
    state.editingRecord = record;
    state.editingMetadataRaw = record?.metadataRaw ?? (record?.metadata && Object.keys(record.metadata).length ? JSON.stringify(record.metadata, null, 2) : '');
    $('#vector-form').reset(); $('#vector-modal-title').textContent = record ? `Edit vector ${record.id}` : 'Add a vector'; $('#save-vector').innerHTML = record ? `Save changes ${icon('arrow-right', 'icon icon-xs')}` : `Save vector ${icon('arrow-right', 'icon icon-xs')}`;
    $('#record-id').readOnly = Boolean(record); $('#record-id').value = record?.id ?? ''; $('#record-vector').value = record?.vector ? JSON.stringify(record.vector) : '';
    $('#record-metadata').value = state.editingMetadataRaw; $('#record-text').value = record?.text || '';
    $('#record-vector-hint').textContent = state.stats?.dim ? `${state.stats.dim} DIMENSIONS` : 'JSON ARRAY'; openModal('vector-modal');
  }
  function closeVectorModal() { closeModal('vector-modal'); }
  const apiPresets = {
    'health': ['GET', '/health', ''],
    'head-health': ['HEAD', '/health', ''],
    'stats': ['GET', '/stats', ''],
    'metrics': ['GET', '/metrics', ''],
    'list': ['GET', '/api/vectors?limit=20&includeVectors=true&includeMetadata=true&includeText=true', ''],
    'get': ['GET', '/api/vectors/1?includeVector=true&includeMetadata=true&includeText=true', ''],
    'head-vector': ['HEAD', '/api/vectors/1', ''],
    'get-batch': ['POST', '/api/vectors/get', '{\n  "ids": ["1", "2"],\n  "includeVectors": true,\n  "includeMetadata": true,\n  "includeText": true\n}'],
    'exists': ['POST', '/api/vectors/exists', '{\n  "ids": ["1", "2"]\n}'],
    'id-exists': ['GET', '/api/vectors/1/exists', ''],
    'count': ['GET', '/api/vectors/count', ''],
    'count-filtered': ['POST', '/api/vectors/count', '{\n  "filters": {"category": "example"}\n}'],
    'metadata-get': ['POST', '/api/vectors/metadata/get', '{\n  "ids": ["1", "2"]\n}'],
    'text-get': ['POST', '/api/vectors/text/get', '{\n  "ids": ["1", "2"]\n}'],
    'metadata-delete': ['POST', '/api/vectors/metadata/delete', '{\n  "ids": ["1", "2"]\n}'],
    'text-delete': ['POST', '/api/vectors/text/delete', '{\n  "ids": ["1", "2"]\n}'],
    'metadata-id-get': ['GET', '/api/vectors/1/metadata', ''],
    'metadata-id-head': ['HEAD', '/api/vectors/1/metadata', ''],
    'metadata-id-put': ['PUT', '/api/vectors/1/metadata', '{\n  "metadata": {"category": "example"}\n}'],
    'metadata-id-patch': ['PATCH', '/api/vectors/1/metadata', '{\n  "metadata": {"category": "example"}\n}'],
    'metadata-id-delete': ['DELETE', '/api/vectors/1/metadata', ''],
    'metadata-set': ['POST', '/api/vectors/metadata', '{\n  "mode": "set",\n  "items": [{"id": "1", "metadata": {"category": "example"}}]\n}'],
    'metadata-update': ['PATCH', '/api/vectors/metadata', '{\n  "mode": "update",\n  "items": [{"id": "1", "metadata": {"category": "example"}}]\n}'],
    'metadata-delete-direct': ['DELETE', '/api/vectors/metadata', '{\n  "ids": ["1", "2"]\n}'],
    'text-set': ['POST', '/api/vectors/text', '{\n  "items": [{"id": "1", "text": "example"}]\n}'],
    'text-id-get': ['GET', '/api/vectors/1/text', ''],
    'text-id-head': ['HEAD', '/api/vectors/1/text', ''],
    'text-id-put': ['PUT', '/api/vectors/1/text', '{\n  "text": "example"\n}'],
    'text-id-delete': ['DELETE', '/api/vectors/1/text', ''],
    'text-delete-direct': ['DELETE', '/api/vectors/text', '{\n  "ids": ["1", "2"]\n}'],
    'create': ['POST', '/api/vectors', '{\n  "id": "1",\n  "vector": [],\n  "metadata": {},\n  "text": ""\n}'],
    'create-bulk': ['POST', '/api/vectors', '{\n  "vectors": [{"id": "1", "vector": [], "metadata": {}, "text": ""}],\n  "threads": 4\n}'],
    'upsert': ['POST', '/api/vectors/upsert', '{\n  "id": "1",\n  "vector": []\n}'],
    'upsert-bulk': ['POST', '/api/vectors/upsert', '{\n  "vectors": [{"id": "1", "vector": []}],\n  "threads": 4\n}'],
    'patch': ['PATCH', '/api/vectors/patch', '{\n  "items": [{"id": "1", "metadata": {"category": "example"}}]\n}'],
    'delete': ['POST', '/api/vectors/delete', '{\n  "ids": ["1"]\n}'],
    'delete-filter': ['POST', '/api/vectors/delete', '{\n  "filters": [{"key": "category", "op": "eq", "value": "example"}]\n}'],
    'delete-direct': ['DELETE', '/api/vectors', '{\n  "ids": ["1"]\n}'],
    'put-vector': ['PUT', '/api/vectors/1', '{\n  "vector": [],\n  "metadata": {},\n  "text": ""\n}'],
    'patch-vector': ['PATCH', '/api/vectors/1', '{\n  "metadata": {"category": "example"},\n  "text": "updated text"\n}'],
    'delete-vector': ['DELETE', '/api/vectors/1', ''],
    'import': ['POST', '/api/vectors/import?threads=4', '{"id": "1", "vector": [], "metadata": {}, "text": ""}\n{"id": "2", "vector": [], "metadata": {}, "text": ""}'],
    'export': ['POST', '/api/vectors/export', '{\n  "includeVectors": true,\n  "includeMetadata": true,\n  "includeText": true\n}'],
    'export-get': ['GET', '/api/vectors/export', ''],
    'vector-search': ['POST', '/api/search', '{\n  "query": [],\n  "k": 5,\n  "includeMetadata": true\n}'],
    'radius-search': ['POST', '/api/search/radius', '{\n  "query": [],\n  "maxDistance": 0.35,\n  "maxResults": 100,\n  "includeMetadata": true\n}'],
    'radius-batch-search': ['POST', '/api/search/radius/batch', '{\n  "queries": [[]],\n  "maxDistance": 0.35,\n  "maxResults": 100,\n  "threads": 0\n}'],
    'metadata-search': ['POST', '/api/search/metadata', '{\n  "filters": {"category": "example"},\n  "offset": 0,\n  "limit": 100,\n  "includeMetadata": true\n}'],
    'text-search': ['POST', '/api/search/text', '{\n  "query": "example search",\n  "k": 5\n}'],
    'text-batch-search': ['POST', '/api/search/text/batch', '{\n  "queries": ["example search"],\n  "k": 5,\n  "threads": 0\n}'],
    'hybrid-search': ['POST', '/api/search/hybrid', '{\n  "query": null,\n  "text": "example search",\n  "k": 5,\n  "alpha": 0.5\n}'],
    'hybrid-batch-search': ['POST', '/api/search/hybrid/batch', '{\n  "queries": [{"text": "example search"}],\n  "k": 5,\n  "alpha": 0.5,\n  "threads": 0\n}'],
    'batch-search': ['POST', '/api/search/batch', '{\n  "queries": [[], []],\n  "k": 5,\n  "threads": 0\n}'],
    'similar': ['POST', '/api/search/similar', '{\n  "ids": ["1", "2"],\n  "k": 5,\n  "threads": 2,\n  "includeMetadata": true,\n  "includeText": true\n}'],
    'id-similar': ['GET', '/api/vectors/1/similar?k=5&includeMetadata=true&includeText=true', ''],
    'id-similar-post': ['POST', '/api/vectors/1/similar', '{\n  "k": 5,\n  "includeMetadata": true\n}'],
    'distance': ['POST', '/api/distance', '{\n  "query": [],\n  "vectors": [[], []]\n}'],
    'rerank': ['POST', '/api/rerank', '{\n  "candidates": [{"id": "1", "distance": 0.25}, {"id": "2", "distance": 0.4}],\n  "method": "diversity",\n  "lambda": 0.5,\n  "k": 2\n}'],
    'relationships': ['POST', '/api/search/relationships', '{\n  "kNeighbors": 5,\n  "maxDistance": 1\n}'],
    'communities': ['POST', '/api/search/communities', '{\n  "kNeighbors": 5,\n  "maxDistance": 1\n}'],
    'save': ['POST', '/api/admin/save', '{}'],
    'checkpoint': ['POST', '/api/admin/checkpoint', '{}'],
    'compact': ['POST', '/api/admin/compact', '{}'],
    'rebuild': ['POST', '/api/admin/rebuild', '{}'],
    'admin-cache': ['POST', '/api/admin/cache', '{\n  "max_entries": 256,\n  "clear": false\n}']
  };
  function applyApiPreset() { const preset = apiPresets[$('#api-preset').value]; if (!preset) return; $('#api-method').value = preset[0]; $('#api-path').value = preset[1]; $('#api-body').value = preset[2]; syncApiBodyVisibility(); }
  function openApiExplorer(method = 'GET', path = '/health', body = '') {
    $('#api-preset').value = 'custom'; $('#api-method').value = method; $('#api-path').value = path; $('#api-body').value = body;
    syncApiBodyVisibility(); openModal('api-explorer-modal');
  }
  function closeApiExplorer() { closeModal('api-explorer-modal'); }
  function isImportApiPath(method, path) { if (method !== 'POST') return false; try { return new URL(path, 'http://localhost').pathname === '/api/vectors/import'; } catch { return false; } }
  function validateNdjsonBody(raw) {
    let lineNumber = 0;
    for (const line of raw.split(/\r?\n/)) {
      lineNumber++; const trimmed = line.trim(); if (!trimmed) continue;
      let parsed;
      try { rejectDuplicateJsonKeys(trimmed); parsed = JSON.parse(trimmed); } catch { throw new Error(`NDJSON line ${lineNumber} must be valid JSON without duplicate object keys.`); }
      if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) throw new Error(`NDJSON line ${lineNumber} must be a JSON object.`);
    }
  }
  function syncApiBodyVisibility() {
    const method = $('#api-method').value; const show = method !== 'GET' && method !== 'HEAD'; const ndjson = isImportApiPath(method, $('#api-path').value.trim());
    $('#api-body').hidden = !show; $('#api-body-label').hidden = !show;
    $('#api-body-label').innerHTML = `${ndjson ? 'NDJSON BODY' : 'JSON BODY'} <span>OPTIONAL</span>`;
    $('#api-body').placeholder = ndjson ? '{"id": "1", "vector": [...]}\n{"id": "2", "vector": [...]}' : '{"query": [...], "k": 5}';
  }
  function setExplorerResponse(text, isJson = false) {
    state.apiResponseRaw = text || '(empty response)'; state.apiResponsePretty = false;
    $('#api-response').textContent = state.apiResponseRaw; $('#api-response-pretty').hidden = !isJson;
    $('#api-response-pretty').textContent = 'Pretty'; $('#api-response-pretty').setAttribute('aria-pressed', 'false');
  }
  async function sendApiExplorerRequest(event) {
    event.preventDefault();
    const generation = state.connectionGeneration;
    const method = $('#api-method').value; const path = $('#api-path').value.trim(); const rawBody = $('#api-body').value.trim();
    if (!path.startsWith('/') || path.startsWith('//') || path.includes('\\') || /[\u0000-\u001f\u007f]/.test(path)) { toast('Enter a same-server path that starts with one / and contains no control characters.'); return; }
    let targetUrl;
    try {
      const serverUrl = new URL(state.base);
      targetUrl = new URL(path, serverUrl);
      if (!['http:', 'https:'].includes(serverUrl.protocol) || targetUrl.origin !== serverUrl.origin) throw new Error('Path must stay on the connected server.');
    } catch (error) { toast(error.message || 'Connection URL is invalid.'); return; }
    let body; let requestContentType = 'application/json';
    if (rawBody && method !== 'GET' && method !== 'HEAD') {
      if (isImportApiPath(method, targetUrl.pathname)) {
        try { validateNdjsonBody(rawBody); body = rawBody; requestContentType = 'application/x-ndjson'; } catch (error) { toast(error.message); return; }
      } else { try { parseUserJson(rawBody); body = rawBody; } catch { toast('Request body must be valid JSON without duplicate object keys.'); return; } }
    }
    const request = ++state.apiExplorerRequest;
    state.apiExplorerController?.abort();
    const controller = new AbortController(); state.apiExplorerController = controller;
    const button = $('#api-send'); const cancelButton = $('#api-cancel'); button.disabled = true; cancelButton.hidden = false; cancelButton.disabled = false; $('#api-response-status').textContent = 'Request in progress'; $('#api-response-status').className = ''; $('#api-response-pretty').hidden = true;
    const started = performance.now();
    try {
      const headers = { ...(body ? { 'Content-Type': requestContentType } : {}), ...(state.key ? { Authorization: `Bearer ${state.key}` } : {}) };
      const response = await fetch(targetUrl, { method, headers, redirect: 'error', signal: controller.signal, ...(body ? { body } : {}) });
      if (generation !== state.connectionGeneration || request !== state.apiExplorerRequest) return;
      const contentType = response.headers.get('content-type') || ''; const elapsed = (performance.now() - started).toFixed(0);
      $('#api-response-status').className = response.ok ? 'response-ok' : 'response-error';
      if (response.ok && /application\/(x-ndjson|ndjson)/i.test(contentType)) {
        const text = await readResponseText(response, 64 * 1024 * 1024, controller.signal); if (generation !== state.connectionGeneration || request !== state.apiExplorerRequest) return; const blob = new Blob([text], { type: 'application/x-ndjson' }); const url = URL.createObjectURL(blob); const anchor = document.createElement('a'); anchor.href = url; anchor.download = `nbase-response-${new Date().toISOString().replace(/[:.]/g, '-')}.ndjson`; document.body.appendChild(anchor); anchor.click(); anchor.remove(); setTimeout(() => URL.revokeObjectURL(url), 1000);
        $('#api-response-status').textContent = `${response.status} ${response.statusText} · ${elapsed} ms · ${formatBytes(blob.size)} downloaded`; setExplorerResponse(`NDJSON response downloaded (${formatBytes(blob.size)}).`);
      } else {
        const text = await readResponseText(response, response.ok ? 64 * 1024 * 1024 : 1024 * 1024, controller.signal); if (generation !== state.connectionGeneration || request !== state.apiExplorerRequest) return; $('#api-response-status').textContent = `${response.status} ${response.statusText} · ${elapsed} ms`; setExplorerResponse(text, /(?:application\/json|\+json)(?:\s*;|$)/i.test(contentType));
      }
    } catch (error) { if (generation === state.connectionGeneration && request === state.apiExplorerRequest) { $('#api-response-status').textContent = controller.signal.aborted ? 'Request cancelled' : 'Request failed'; $('#api-response-status').className = 'response-error'; setExplorerResponse(controller.signal.aborted ? 'The request was cancelled.' : error.message); } }
    finally { if (request === state.apiExplorerRequest) { button.disabled = false; cancelButton.hidden = true; state.apiExplorerController = null; } }
  }
  async function editVector(id) {
    const request = ++state.editRequest;
    try {
      const raw = await api(`/api/vectors/${encodeURIComponent(id)}?includeVector=true&includeMetadata=true&includeText=true`, { responseType: 'raw' });
      if (request !== state.editRequest) return;
      const record = JSON.parse(preserveIdPrecision(raw)); record.metadataRaw = rawObjectProperty(raw, 'metadata');
      openVectorModal(record);
    } catch (error) { if (request === state.editRequest) toast(error.message); }
  }
  async function deleteVector(id) {
    if (!window.confirm(`Delete vector ${id}? This cannot be undone.`)) return;
    try { const body = JSON.stringify({ ids: [String(id)] }); const result = await api('/api/vectors/delete', { method: 'POST', body }); state.selectedIds.delete(String(id)); toast(`Deleted ${result.deleted || 0} vector${result.deleted === 1 ? '' : 's'}`); state.offset = 0; await loadOverview(); }
    catch (error) { if (Number.isInteger(error.deleted) && error.deleted > 0) { state.selectedIds.delete(String(id)); state.offset = 0; await loadOverview(); syncSelectionUi(); } toast(`Delete failed: ${error.message}`); }
  }
  function syncSelectionUi() {
    const count = state.selectedIds.size; const button = $('#delete-selected'); button.disabled = count === 0; button.querySelector('span').textContent = `Delete selected (${formatNumber(count)})`; $('#bulk-edit').disabled = count === 0;
    const similarButton = $('#similar-selected'); similarButton.disabled = count === 0; similarButton.querySelector('span').textContent = count ? `Find similar (${formatNumber(count)})` : 'Find similar'; similarButton.title = count ? `Run /api/search/similar for the ${formatNumber(count)} selected ID${count === 1 ? '' : 's'}` : 'Select vectors to find their neighbors';
    $('#export-button').querySelector('span').textContent = count ? `Export selected (${formatNumber(count)})` : 'Export';
    $('#export-button').title = count ? `Download ${formatNumber(count)} selected vectors as NDJSON` : 'Download all vectors as NDJSON';
    const filterScope = $('#export-filter-scope');
    if (filterScope) { filterScope.disabled = count > 0; filterScope.closest('label').title = count > 0 ? 'Clear the selection to export by metadata filter.' : 'Export only the vectors matching the metadata filter in the filter box.'; }
    const selectAll = $('#select-all-vectors'); const filterText = $('#vector-filter').value.trim(); const filterMode = Boolean(filterText && metadataFilterInput()); const clearing = count > 0 && (filterMode || state.total > 100000 || count >= state.total); selectAll.disabled = !state.total || (!clearing && (state.total > 100000 || count >= state.total)); selectAll.querySelector('span').textContent = clearing ? `Clear selection (${formatNumber(count)})` : state.total > 100000 ? 'Select all (limit 100k)' : `Select all (${formatNumber(state.total)})`; selectAll.title = clearing ? 'Clear the current selection' : filterMode ? `Select all ${formatNumber(state.total)} vectors matching the metadata filter` : 'Select every vector for bulk actions'; selectAll.style.display = filterText && !filterMode && !clearing ? 'none' : '';
    const boxes = [...document.querySelectorAll('[data-select-id]')]; const selected = boxes.filter((box) => state.selectedIds.has(box.dataset.selectId));
    $('#select-page').disabled = boxes.length === 0; $('#select-page').checked = boxes.length > 0 && selected.length === boxes.length; $('#select-page').indeterminate = selected.length > 0 && selected.length < boxes.length;
    boxes.forEach((box) => { box.checked = state.selectedIds.has(box.dataset.selectId); });
  }
  function addSelectedId(id) { if (state.selectedIds.has(id)) return true; if (state.selectedIds.size >= 100000) { toast('Select up to 100,000 vectors per bulk action.'); return false; } state.selectedIds.add(id); return true; }
  async function selectAllFiltered(metaFilter, total) {
    const button = $('#select-all-vectors'); button.disabled = true; const pageSize = 10000; let task;
    try {
      task = beginTask('Selecting matching vectors', total);
      for (let offset = 0; offset < total; offset += pageSize) {
        ensureTaskActive(task);
        const body = `{"filters":${metaFilter.raw},"offset":${offset},"limit":${Math.min(pageSize, total - offset)},"includeVectors":false,"includeMetadata":false,"includeText":false}`;
        const page = await apiWithTaskRetry(task, '/api/search/metadata', { method: 'POST', body });
        ensureTaskActive(task);
        const expectedCount = Math.min(pageSize, total - offset);
        if (Number(page.total) !== total || Number(page.offset) !== offset || !Array.isArray(page.results) || page.results.length !== expectedCount) throw new Error('The vector list changed during selection. Refresh the list and try again.');
        for (const row of page.results) { ensureTaskActive(task); if (!addSelectedId(String(row.id))) throw new Error('Reached the 100,000 vector selection limit.'); task.completed++; }
        updateTask(task);
      }
      ensureTaskActive(task);
      if (state.selectedIds.size !== total) throw new Error('The vector list changed during selection. Refresh the list and try again.');
      toast(`Selected ${formatNumber(state.selectedIds.size)} matching vectors`); finishTask(task, 'Selection complete');
    } catch (error) { if (error.name !== 'AbortError' || !task?.cancelled) toast(`Selection ${task?.cancelled ? 'cancelled' : 'stopped'} at ${formatNumber(state.selectedIds.size)} vectors${error.name === 'AbortError' ? '.' : `: ${error.message}`}`); if (error.message.includes('list changed')) { state.offset = 0; await loadVectors(); } if (task) finishTask(task, task.cancelled ? 'Selection cancelled' : 'Selection stopped'); }
    finally { if (!task || task.connectionGeneration === state.connectionGeneration) syncSelectionUi(); }
  }
  async function selectAllVectors() {
    const metaFilter = metadataFilterInput();
    if (state.selectedIds.size > 0 && (metaFilter || state.total > 100000 || state.selectedIds.size >= state.total)) { state.selectedIds.clear(); syncSelectionUi(); toast('Selection cleared'); return; }
    const total = state.total; if (!total || total > 100000) { toast(total > 100000 ? 'Select all is limited to databases with at most 100,000 vectors.' : 'There are no vectors to select.'); return; }
    if (metaFilter) return selectAllFiltered(metaFilter, total);
    const button = $('#select-all-vectors'); button.disabled = true; const pageSize = 10000; let task;
    try {
      task = beginTask('Selecting vectors', total);
      for (let offset = 0; offset < total; offset += pageSize) {
        ensureTaskActive(task);
        const page = await apiWithTaskRetry(task, `/api/vectors?offset=${offset}&limit=${Math.min(pageSize, total - offset)}`, {});
        ensureTaskActive(task);
        const expectedCount = Math.min(pageSize, total - offset);
        if (Number(page.total) !== total || Number(page.offset) !== offset || !Array.isArray(page.ids) || page.ids.length !== expectedCount) throw new Error('The vector list changed during selection. Refresh the list and try again.');
        for (const id of page.ids) { ensureTaskActive(task); if (!addSelectedId(String(id))) throw new Error('Reached the 100,000 vector selection limit.'); task.completed++; }
        updateTask(task);
      }
      ensureTaskActive(task);
      if (state.selectedIds.size !== total) throw new Error('The vector list changed during selection. Refresh the list and try again.');
      const selectedIds = [...state.selectedIds];
      for (let start = 0; start < selectedIds.length; start += 5000) {
        ensureTaskActive(task);
        const ids = selectedIds.slice(start, start + 5000);
        const missingIds = await findExistingIds(task, ids);
        if (missingIds.length) throw new Error('The vector list changed during selection. Refresh the list and try again.');
      }
      ensureTaskActive(task);
      const finalStats = await apiWithTaskRetry(task, '/stats', {});
      if (Number(finalStats.active_vectors) !== total) throw new Error('The vector list changed during selection. Refresh the list and try again.');
      toast(`Selected ${formatNumber(state.selectedIds.size)} vectors`); finishTask(task, 'Selection complete');
    } catch (error) { if (error.name !== 'AbortError' || !task?.cancelled) toast(`Selection ${task?.cancelled ? 'cancelled' : 'stopped'} at ${formatNumber(state.selectedIds.size)} vectors${error.name === 'AbortError' ? '.' : `: ${error.message}`}`); if (error.message.includes('list changed')) { state.offset = 0; await loadOverview(); } if (task) finishTask(task, task.cancelled ? 'Selection cancelled' : 'Selection stopped'); }
    finally { if (!task || task.connectionGeneration === state.connectionGeneration) syncSelectionUi(); }
  }
  async function deleteSelected() {
    const ids = [...state.selectedIds]; if (!ids.length) return;
    if (!window.confirm(`Delete ${formatNumber(ids.length)} selected vector${ids.length === 1 ? '' : 's'}? This cannot be undone.`)) return;
    const button = $('#delete-selected'); button.disabled = true; const chunkSize = 1000; let deleted = 0; let inFlightBatchSize = 0; let task;
    try {
      task = beginTask('Deleting selected vectors', ids.length);
      const sendDeleteChunk = async (chunk, start) => {
        ensureTaskActive(task); inFlightBatchSize = chunk.length;
        let result;
        try { result = await apiWithTaskRetry(task, '/api/vectors/delete', { method: 'POST', body: JSON.stringify({ ids: chunk.map(String) }) }); }
        catch (error) {
          if (error.status !== 413 || chunk.length <= 1) throw error;
          inFlightBatchSize = 0;
          const midpoint = Math.floor(chunk.length / 2);
          await sendDeleteChunk(chunk.slice(0, midpoint), start);
          await sendDeleteChunk(chunk.slice(midpoint), start + midpoint);
          return;
        }
        ensureTaskActive(task);
        if (result?.success !== true || !Number.isFinite(Number(result.deleted)) || Number(result.deleted) < 0 || Number(result.deleted) > chunk.length) throw new Error('Server did not confirm this delete batch.');
        deleted += Number(result.deleted); chunk.forEach((id) => state.selectedIds.delete(id)); task.completed = start + chunk.length; inFlightBatchSize = 0; updateTask(task);
      };
      for (let start = 0; start < ids.length; start += chunkSize) {
        ensureTaskActive(task);
        await sendDeleteChunk(ids.slice(start, start + chunkSize), start);
      }
      state.offset = 0; toast(`Deleted ${formatNumber(deleted)} selected vectors`); await loadOverview(); finishTask(task, 'Bulk delete complete');
    } catch (error) {
      if (Number.isInteger(error.deleted) && error.deleted > 0) deleted += error.deleted;
      const uncertain = inFlightBatchSize ? (error.status === 413 || error.status === 429 ? ` The current batch of ${formatNumber(inFlightBatchSize)} IDs was rejected before processing; it was not deleted.` : error.status == null ? ` The current request for up to ${formatNumber(inFlightBatchSize)} IDs may still finish; refresh and inspect before retrying.` : ` The failed batch may have partially applied; refresh and inspect before retrying.`) : '';
      const detail = error.deleted ? (error.payload?.error || 'The server reported a partial delete.') : error.message;
      if (error.name !== 'AbortError' || !task?.cancelled || inFlightBatchSize) toast(`Bulk delete ${task?.cancelled ? 'cancelled' : 'stopped'} after ${formatNumber(task?.completed || 0)} of ${formatNumber(ids.length)} IDs${error.deleted ? `; server reports ${formatNumber(error.deleted)} deletions in the failed batch (${formatNumber(deleted)} total)` : ''}${uncertain}${error.name === 'AbortError' ? '.' : `: ${detail}`}`);
      if (inFlightBatchSize && error.status !== 413 && error.status !== 429) ids.slice(task?.completed || 0, (task?.completed || 0) + inFlightBatchSize).forEach((id) => state.selectedIds.delete(id));
      if (task?.completed || task?.cancelled || deleted > 0 || (inFlightBatchSize && error.status == null)) { state.offset = 0; await loadOverview(); }
      if (task) finishTask(task, task.cancelled ? 'Bulk delete cancelled' : 'Bulk delete stopped');
    } finally { if (!task || task.connectionGeneration === state.connectionGeneration) { syncSelectionUi(); button.disabled = state.selectedIds.size === 0; } }
  }
  function applySimilarSearchOptions(payload) {
    const engineMode = $('#search-engine-mode').value; if (engineMode) payload.mode = engineMode;
    const efSearch = $('#ef-search').value.trim();
    if (efSearch) { const ef = Number(efSearch); if (!Number.isInteger(ef) || ef < 1 || ef > 100000) throw new Error('efSearch must be an integer between 1 and 100,000.'); payload.efSearch = ef; }
    if ($('#skip-cache').checked) payload.skipCache = true;
    const metric = $('#search-metric').value; if (metric) payload.metric = metric;
    if ($('#include-vectors').checked) payload.includeVectors = true;
    const maxDistanceField = $('#max-distance');
    if (maxDistanceField && !$('#max-distance-field').hidden && maxDistanceField.value.trim()) {
      const distance = Number(maxDistanceField.value.trim());
      if (!Number.isFinite(distance) || distance < 0) throw new Error('Maximum distance must be a non-negative number.');
      payload.maxDistance = distance;
    }
    let rawFilters = '';
    const filterText = $('#search-filters').value.trim();
    if (filterText) {
      let parsedFilters = null;
      try { parsedFilters = parseUserJson(filterText); } catch { throw new Error('Metadata filters must be valid JSON without duplicate object keys.'); }
      if (parsedFilters && typeof parsedFilters === 'object' && (Array.isArray(parsedFilters) ? parsedFilters.length : Object.keys(parsedFilters).length)) { rawFilters = filterText; payload.filters = '__NBASE_RAW_FILTERS__'; }
    }
    return rawFilters;
  }
  function similarRequestBody(payload, rawFilters) {
    let body = JSON.stringify(payload);
    if (rawFilters) body = body.replace('"filters":"__NBASE_RAW_FILTERS__"', `"filters":${rawFilters}`);
    return body;
  }
  async function findSimilarById(id) {
    const k = Number($('#search-k').value);
    if (!Number.isInteger(k) || k < 1 || k > 10000) { toast('Results must be between 1 and 10,000.'); return; }
    setSearchMode('vector');
    const request = ++state.searchRequest; state.searchController?.abort(); const controller = new AbortController(); state.searchController = controller;
    $('#search-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Finding similar vectors</strong></div>';
    $('#search-pager').hidden = true;
    document.getElementById('search').scrollIntoView({ behavior: 'smooth' });
    try {
      const payload = { k, includeMetadata: $('#search-include-metadata').checked, includeText: $('#search-include-text').checked };
      const rawFilters = applySimilarSearchOptions(payload);
      const data = await api(`/api/vectors/${encodeURIComponent(id)}/similar`, { method: 'POST', body: similarRequestBody(payload, rawFilters), signal: controller.signal });
      if (request !== state.searchRequest) return;
      const results = Array.isArray(data.results) ? data.results : [];
      $('#search-results').innerHTML = results.length
        ? `<div class="similar-group-heading">Neighbors of ${vectorLink(id)}</div>${renderResultRows(results)}`
        : '<div class="results-placeholder"><strong>No similar vectors found</strong><span>Try a larger k or open the vector first.</span></div>';
      toast(`${formatNumber(results.length)} similar vector${results.length === 1 ? '' : 's'} for ${id}`);
    } catch (error) {
      if (request === state.searchRequest && error.name !== 'AbortError') $('#search-results').innerHTML = `<div class="results-placeholder"><strong>Similar search failed</strong><span>${escapeHtml(error.message)}</span></div>`;
      if (error.name !== 'AbortError') toast(error.message);
    } finally {
      if (request === state.searchRequest) { state.searchController = null; }
    }
  }
  async function findSimilarSelected() {
    const ids = [...state.selectedIds].slice(0, 1000);
    if (!ids.length) { toast('Select at least one vector first.'); return; }
    if (state.selectedIds.size > 1000) toast(`The server accepts up to 1,000 IDs; searching from the first 1,000 of ${formatNumber(state.selectedIds.size)}.`);
    const k = Number($('#search-k').value); if (!Number.isInteger(k) || k < 1 || k > 10000) { toast('Results must be between 1 and 10,000.'); return; }
    const threadsRaw = $('#similar-threads').value.trim(); const threads = threadsRaw === '' ? 0 : Number(threadsRaw);
    if (!Number.isInteger(threads) || threads < 0 || threads > 64) { toast('Similar search threads must be an integer between 0 and 64.'); return; }
    const button = $('#similar-selected'); button.disabled = true;
    setSearchMode('vector');
    const request = ++state.searchRequest; state.searchController?.abort(); const controller = new AbortController(); state.searchController = controller;
    $('#search-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Finding similar vectors</strong></div>';
    $('#search-pager').hidden = true;
    document.getElementById('search').scrollIntoView({ behavior: 'smooth' });
    try {
      const payload = { ids: ids.map(String), k, includeMetadata: $('#search-include-metadata').checked, includeText: $('#search-include-text').checked, threads };
      const similarRawFilters = applySimilarSearchOptions(payload);
      const data = await api('/api/search/similar', { method: 'POST', body: similarRequestBody(payload, similarRawFilters), signal: controller.signal });
      if (request !== state.searchRequest) return;
      const groups = Array.isArray(data.results) ? data.results : [];
      const flat = groups.flat ? groups.flat() : [];
      $('#search-results').innerHTML = flat.length ? groups.map((hits, groupIndex) => {
        const heading = groups.length > 1 ? `<div class="similar-group-heading">Neighbors of ${vectorLink(ids[groupIndex])}</div>` : '';
        return heading + renderResultRows(hits);
      }).join('') : '<div class="results-placeholder"><strong>No similar vectors found</strong><span>Try a larger k or a different selection.</span></div>';
      toast(`${formatNumber(flat.length)} similar result${flat.length === 1 ? '' : 's'} for ${formatNumber(ids.length)} ID${ids.length === 1 ? '' : 's'}`);
    } catch (error) {
      if (request === state.searchRequest && error.name !== 'AbortError') $('#search-results').innerHTML = `<div class="results-placeholder"><strong>Similar search failed</strong><span>${escapeHtml(error.message)}</span></div>`;
      if (error.name !== 'AbortError') toast(error.message);
    } finally {
      if (request === state.searchRequest) { state.searchController = null; }
      syncSelectionUi();
    }
  }
  function setFilterDeleteCount(text, tone = 'idle') { const element = $('#filter-delete-count'); element.textContent = text; element.dataset.tone = tone; }
  function filterDeleteInput() {
    const raw = $('#filter-delete-input').value.trim();
    if (!raw) return { raw, message: 'Enter a metadata filter to preview matching vectors.' };
    let filters;
    try { filters = parseUserJson(raw); } catch { return { raw, message: 'Preview appears when the filter is valid JSON without duplicate object keys.' }; }
    if (!filters || typeof filters !== 'object' || (Array.isArray(filters) && !filters.length) || (!Array.isArray(filters) && !Object.keys(filters).length)) return { raw, message: 'Preview appears when the filter is a non-empty JSON object or condition array.' };
    return { raw, message: '' };
  }
  async function refreshFilterDeleteCount() {
    clearTimeout(state.filterDeleteTimer); state.filterDeleteTimer = null;
    const { raw, message } = filterDeleteInput();
    const request = ++state.filterDeleteRequest;
    state.filterDeleteController?.abort(); state.filterDeleteController = null;
    if (message) { setFilterDeleteCount(message); return null; }
    const controller = new AbortController(); state.filterDeleteController = controller; setFilterDeleteCount('Counting matching vectors…', 'loading');
    try {
      const data = await api('/api/vectors/count', { method: 'POST', body: `{"filters":${raw}}`, signal: controller.signal });
      if (request !== state.filterDeleteRequest) return null;
      const count = Number(data.count ?? 0);
      if (!Number.isInteger(count) || count < 0) throw new Error('The server returned an invalid match count.');
      setFilterDeleteCount(`${formatNumber(count)} vector${count === 1 ? '' : 's'} match this filter.`, count ? 'danger' : 'idle');
      return count;
    } catch (error) {
      if (request !== state.filterDeleteRequest || error.name === 'AbortError') return null;
      setFilterDeleteCount(`Match preview unavailable: ${error.message}`, 'error');
      return null;
    } finally { if (request === state.filterDeleteRequest) state.filterDeleteController = null; }
  }
  function scheduleFilterDeleteCount() { clearTimeout(state.filterDeleteTimer); state.filterDeleteTimer = setTimeout(refreshFilterDeleteCount, 250); }
  function openFilterDelete() {
    const count = state.selectedIds.size;
    const metaFilter = metadataFilterInput();
    $('#filter-delete-summary').textContent = count ? `${formatNumber(count)} vector${count === 1 ? '' : 's'} are selected, but this action ignores the selection and deletes every record matching the filter.` : 'Every vector matching the filter is removed from the database.';
    $('#filter-delete-input').value = metaFilter ? metaFilter.raw : '';
    openModal('filter-delete-modal');
    refreshFilterDeleteCount();
  }
  function closeFilterDelete() { closeModal('filter-delete-modal'); }
  async function applyFilterDelete(event) {
    event.preventDefault();
    const raw = $('#filter-delete-input').value.trim();
    if (!raw) { toast('Enter a metadata filter to delete by.'); return; }
    let filters;
    try { filters = parseUserJson(raw); } catch { toast('The filter must be valid JSON.'); return; }
    if (!filters || typeof filters !== 'object' || (Array.isArray(filters) && !filters.length) || (!Array.isArray(filters) && !Object.keys(filters).length)) { toast('Metadata filters must be a non-empty JSON object or condition array.'); return; }
    const preview = await refreshFilterDeleteCount();
    const activeVectors = Number(state.stats?.active_vectors || 0);
    const matchText = Number.isInteger(preview) ? ` (${formatNumber(preview)} matching vector${preview === 1 ? '' : 's'})` : activeVectors ? ` (database currently holds ${formatNumber(activeVectors)} vectors)` : '';
    if (!window.confirm(`Delete every vector matching this filter${matchText}? This cannot be undone.`)) return;
    const button = $('#confirm-filter-delete'); button.disabled = true;
    try {
      const body = `{"filters":${raw}}`;
      const result = await api('/api/vectors/delete', { method: 'POST', body });
      const deleted = Number(result.deleted || 0);
      closeFilterDelete();
      state.selectedIds.clear(); state.offset = 0;
      toast(`Deleted ${formatNumber(deleted)} vector${deleted === 1 ? '' : 's'} matching the filter`);
      await loadOverview();
    } catch (error) { toast(`Delete by filter failed: ${error.message}`); }
    finally { button.disabled = false; }
  }
  function updateBulkEditor() {
    const operation = $('#bulk-operation').value; const noValue = operation.endsWith('-delete'); const isText = operation.startsWith('text-');
    $('#bulk-value').hidden = noValue; $('#bulk-value-label').hidden = noValue; $('#bulk-value-label').textContent = isText ? 'SEARCHABLE TEXT' : 'METADATA JSON';
    $('#bulk-value').placeholder = isText ? 'Text to index for every selected vector…' : '{"category":"books"}';
  }
  function openBulkEditor() { if (!state.selectedIds.size) return; $('#bulk-edit-summary').textContent = `${formatNumber(state.selectedIds.size)} selected vector${state.selectedIds.size === 1 ? '' : 's'} · selection is kept across pages.`; updateBulkEditor(); openModal('bulk-edit-modal'); }
  function closeBulkEditor() { closeModal('bulk-edit-modal'); }
  async function applyBulkEdit(event) {
    event.preventDefault(); const operation = $('#bulk-operation').value; const ids = [...state.selectedIds]; if (!ids.length) { closeBulkEditor(); return; }
    const value = $('#bulk-value').value; let metadataRaw = '';
    if (operation.startsWith('metadata-') && !operation.endsWith('-delete')) {
      try { const metadata = parseUserJson(value); if (!metadata || Array.isArray(metadata) || typeof metadata !== 'object') throw new Error('Metadata must be a JSON object.'); validateMetadataKeys(metadata); metadataRaw = value; }
      catch (error) { toast(error instanceof SyntaxError ? 'Metadata must be valid JSON.' : error.message); return; }
    }
    if (operation === 'text-set' && !value.trim()) { toast('Enter searchable text or choose Delete searchable text.'); return; }
    if (operation === 'metadata-delete' || operation === 'text-delete' || operation === 'metadata-set') {
      const action = operation === 'metadata-delete' ? 'Delete metadata from' : operation === 'text-delete' ? 'Delete searchable text from' : 'Replace metadata on';
      if (!window.confirm(`${action} ${formatNumber(ids.length)} selected vectors?`)) return;
    }
    const button = $('#apply-bulk-edit'); button.disabled = true; let completed = 0; let inFlightBatchSize = 0; const chunkSize = 200; let task;
    try {
      task = beginTask('Updating selected vectors', ids.length);
      const sendChunk = async (chunk) => {
        ensureTaskActive(task);
        let path; let method = 'POST'; let body;
        if (operation === 'metadata-delete' || operation === 'text-delete') {
          path = operation === 'metadata-delete' ? '/api/vectors/metadata/delete' : '/api/vectors/text/delete'; body = JSON.stringify({ ids: chunk.map(String) });
        } else if (operation.startsWith('metadata-')) {
          path = '/api/vectors/metadata'; method = operation === 'metadata-update' ? 'PATCH' : 'POST';
          const items = chunk.map((id) => `{"id":${JSON.stringify(String(id))},"metadata":${metadataRaw}}`).join(','); body = `{"mode":"${operation === 'metadata-update' ? 'update' : 'set'}","items":[${items}]}`;
        } else {
          path = '/api/vectors/text'; const text = JSON.stringify(value); const items = chunk.map((id) => `{"id":${JSON.stringify(String(id))},"text":${text}}`).join(','); body = `{"items":[${items}]}`;
        }
        inFlightBatchSize = chunk.length;
        let result;
        try { result = await apiWithTaskRetry(task, path, { method, body }); }
        catch (error) {
          if (error.status !== 413 || chunk.length <= 1) throw error;
          inFlightBatchSize = 0;
          const midpoint = Math.floor(chunk.length / 2);
          await sendChunk(chunk.slice(0, midpoint)); await sendChunk(chunk.slice(midpoint));
          return;
        }
        ensureTaskActive(task);
        if (result?.success !== true) throw new Error('Server did not confirm this batch.');
        completed += chunk.length; inFlightBatchSize = 0; task.completed = completed; updateTask(task);
      };
      for (let start = 0; start < ids.length; start += chunkSize) {
        ensureTaskActive(task);
        await sendChunk(ids.slice(start, start + chunkSize));
      }
      ensureTaskActive(task);
      state.selectedIds.clear(); closeBulkEditor(); await loadOverview(); toast(`Updated ${formatNumber(completed)} selected vectors`); finishTask(task, 'Bulk update complete');
    } catch (error) {
      const uncertain = inFlightBatchSize ? (error.status === 413 || error.status === 429 ? ` The current batch of ${formatNumber(inFlightBatchSize)} vectors was rejected before processing; it was not updated.` : error.status == null ? ` The request for up to ${formatNumber(inFlightBatchSize)} vectors may still finish; inspect records before retrying.` : ` The failed batch may have partially applied; inspect records before retrying.`) : '';
      if (error.name !== 'AbortError' || !task?.cancelled || inFlightBatchSize) toast(`Bulk update ${task?.cancelled ? 'cancelled' : 'stopped'} after ${formatNumber(completed)} confirmed of ${formatNumber(ids.length)} vectors${uncertain}${error.name === 'AbortError' ? '.' : `: ${error.message}`}`);
      if (completed || task?.cancelled || inFlightBatchSize) { state.offset = 0; await loadOverview(); }
      if (task) finishTask(task, task.cancelled ? 'Bulk update cancelled' : 'Bulk update stopped');
    } finally { if (!task || task.connectionGeneration === state.connectionGeneration) { button.disabled = false; syncSelectionUi(); } }
  }
  function setToolMode(mode) {
    state.toolMode = mode;
    document.querySelectorAll('[data-tool-mode]').forEach((button) => button.classList.toggle('active', button.dataset.toolMode === mode));
    $('#distance-form').hidden = mode !== 'distance';
    $('#distance-results').hidden = mode !== 'distance';
    $('#rerank-form').hidden = mode !== 'rerank';
    $('#rerank-results').hidden = mode !== 'rerank';
  }
  function syncRerankTool() {
    const method = $('#rerank-tool-method').value;
    $('#rerank-tool-lambda-field').hidden = method !== 'diversity';
    $('#rerank-tool-weights-field').hidden = method !== 'weighted';
  }
  async function runDistanceTool() {
    const button = $('#distance-run'); let query; let candidates; let metric;
    try {
      query = parseQuery($('#distance-query').value.trim());
      const raw = $('#distance-vectors').value.trim();
      if (!raw) throw new Error('Enter at least one candidate vector.');
      let parsed;
      try { parsed = parseUserJson(raw); } catch { throw new Error('Candidate vectors must be valid JSON without duplicate keys.'); }
      if (!Array.isArray(parsed) || !parsed.length) throw new Error('Candidate vectors must be a non-empty JSON array of arrays.');
      if (parsed.length > 10000) throw new Error('Up to 10,000 candidate vectors are supported.');
      parsed.forEach((row, index) => validateQueryVector(row, `Candidate ${index + 1}`));
      candidates = parsed; metric = $('#distance-metric').value;
    } catch (error) { toast(error.message); return; }
    const request = ++state.toolRequest; state.toolController?.abort(); const controller = new AbortController(); state.toolController = controller;
    button.disabled = true; button.innerHTML = '<span class="loader"></span> Computing…';
    $('#distance-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Computing distances</strong></div>';
    try {
      const payload = { query, vectors: candidates }; if (metric) payload.metric = metric;
      const data = await api('/api/distance', { method: 'POST', body: JSON.stringify(payload), signal: controller.signal });
      if (request !== state.toolRequest) return;
      const distances = data?.distances;
      if (data?.success !== true || !Array.isArray(distances) || distances.length !== candidates.length || distances.some((value) => typeof value !== 'number' || !Number.isFinite(value))) throw new Error('Server returned an invalid distance response.');
      $('#distance-results').innerHTML = `<div class="graph-result-heading"><strong>${formatNumber(distances.length)} distance${distances.length === 1 ? '' : 's'}</strong><span>${escapeHtml(String(data.metric || metric || 'default'))} · ${formatNumber(data.dimension)} dimensions</span></div>${distances.map((distance, index) => `<div class="result-row"><div><div class="result-id"><span style="color:#aaa">${String(index + 1).padStart(2, '0')}</span> &nbsp;Candidate ${index + 1}</div></div><span class="result-distance">${Number(distance).toFixed(5)}</span></div>`).join('')}`;
      toast(`Computed ${formatNumber(distances.length)} distance${distances.length === 1 ? '' : 's'}`);
    } catch (error) {
      if (request === state.toolRequest && error.name !== 'AbortError') $('#distance-results').innerHTML = `<div class="results-placeholder"><strong>Distance calculation failed</strong><span>${escapeHtml(error.message)}</span></div>`;
    } finally {
      if (request === state.toolRequest) { button.disabled = false; button.innerHTML = `Compute distances ${icon('arrow-right', 'icon icon-xs')}`; state.toolController = null; }
    }
  }
  async function runRerankTool() {
    const button = $('#rerank-tool-run'); let candidates; let payload;
    try {
      const raw = $('#rerank-candidates').value.trim();
      if (!raw) throw new Error('Enter at least one candidate.');
      let parsed;
      try { rejectDuplicateJsonKeys(raw); parsed = JSON.parse(preserveIdPrecision(raw)); } catch { throw new Error('Candidates must be valid JSON without duplicate keys.'); }
      if (!Array.isArray(parsed) || !parsed.length) throw new Error('Candidates must be a non-empty JSON array.');
      if (parsed.length > 10000) throw new Error('Up to 10,000 candidates are supported.');
      candidates = parsed.map((item, index) => {
        if (!item || typeof item !== 'object' || Array.isArray(item)) throw new Error(`Candidate ${index + 1} must be an object.`);
        if (!validId(String(item.id ?? ''))) throw new Error(`Candidate ${index + 1} needs an unsigned 64-bit id.`);
        if (typeof item.distance !== 'number' || !Number.isFinite(item.distance)) throw new Error(`Candidate ${index + 1} needs a finite distance.`);
        return { id: String(item.id), distance: item.distance };
      });
      const method = $('#rerank-tool-method').value; const k = Number($('#rerank-tool-k').value);
      if (!Number.isInteger(k) || k < 1 || k > 10000) throw new Error('Results must be between 1 and 10,000.');
      payload = { candidates, method, k, includeMetadata: $('#rerank-tool-include-metadata').checked, includeText: $('#rerank-tool-include-text').checked, includeVectors: $('#rerank-tool-include-vectors').checked };
      if (method === 'diversity') {
        const lambda = Number($('#rerank-tool-lambda').value);
        if (!Number.isFinite(lambda) || lambda < 0 || lambda > 1) throw new Error('Diversity balance must be between 0 and 1.');
        payload.lambda = lambda;
      }
      if (method === 'weighted') {
        const weightsText = $('#rerank-tool-weights').value.trim();
        if (!weightsText) throw new Error('Enter rerank weights as a JSON object, e.g. {"category": 0.5}.');
        let weights;
        try { weights = parseUserJson(weightsText); } catch { throw new Error('Rerank weights must be valid JSON without duplicate keys.'); }
        validateRerankWeights(weights);
        payload.weights = weights;
      }
    } catch (error) { toast(error.message); return; }
    const request = ++state.toolRequest; state.toolController?.abort(); const controller = new AbortController(); state.toolController = controller;
    button.disabled = true; button.innerHTML = '<span class="loader"></span> Reranking…';
    $('#rerank-results').innerHTML = '<div class="results-placeholder"><span class="loader"></span><strong>Reranking candidates</strong></div>';
    try {
      const data = await api('/api/rerank', { method: 'POST', body: JSON.stringify(payload), signal: controller.signal });
      if (request !== state.toolRequest) return;
      const results = data?.results;
      if (data?.success !== true || !Array.isArray(results) || results.some((row) => !row || typeof row !== 'object' || !validId(String(row.id ?? '')) || typeof row.distance !== 'number' || !Number.isFinite(row.distance))) throw new Error('Server returned an invalid rerank response.');
      $('#rerank-results').innerHTML = `<div class="graph-result-heading"><strong>${formatNumber(results.length)} ranked candidate${results.length === 1 ? '' : 's'}</strong><span>${escapeHtml(String(data.method || payload.method))}${payload.k < payload.candidates.length ? ` · top ${formatNumber(payload.k)}` : ''}</span></div>${results.map((row, index) => `<div class="result-row"><div><div class="result-id"><span style="color:#aaa">${String(index + 1).padStart(2, '0')}</span> &nbsp;${vectorLink(row.id)}</div>${resultDetailHtml(row)}</div><span class="result-distance">${Number(row.distance).toFixed(5)}</span></div>`).join('')}`;
      toast(`Reranked ${formatNumber(results.length)} candidate${results.length === 1 ? '' : 's'}`);
    } catch (error) {
      if (request === state.toolRequest && error.name !== 'AbortError') $('#rerank-results').innerHTML = `<div class="results-placeholder"><strong>Rerank failed</strong><span>${escapeHtml(error.message)}</span></div>`;
    } finally {
      if (request === state.toolRequest) { button.disabled = false; button.innerHTML = `Rerank candidates ${icon('arrow-right', 'icon icon-xs')}`; state.toolController = null; }
    }
  }
  function splitJsonArray(raw) {
    const text = raw.trim();
    if (text[0] !== '[') throw new Error('Records must be a JSON array.');
    const items = [];
    const skipSpace = (index) => { while (/\s/.test(text[index] || '')) index++; return index; };
    const stringEnd = (start) => { let index = start + 1; while (index < text.length) { if (text[index] === '\\') index += 2; else if (text[index++] === '"') break; } return index; };
    const valueEnd = (start) => {
      let index = skipSpace(start); const first = text[index];
      if (first === '"') return stringEnd(index);
      if (first === '{' || first === '[') {
        const stack = [first === '{' ? '}' : ']']; let inString = false;
        for (index++; index < text.length; index++) {
          const char = text[index];
          if (inString) { if (char === '\\') index++; else if (char === '"') inString = false; }
          else if (char === '"') inString = true;
          else if (char === '{') stack.push('}');
          else if (char === '[') stack.push(']');
          else if (char === '}' || char === ']') { stack.pop(); if (!stack.length) return index + 1; }
        }
        return index;
      }
      while (index < text.length && !/[\s,}\]]/.test(text[index])) index++;
      return index;
    };
    let index = skipSpace(1);
    if (text[index] === ']') { index = skipSpace(index + 1); if (index !== text.length) throw new Error('Unexpected data after the record array.'); return items; }
    while (index < text.length) {
      const start = index; const end = valueEnd(start);
      if (end <= start) throw new Error('Expected a JSON record.');
      items.push(text.slice(start, end));
      index = skipSpace(end);
      if (text[index] === ',') { index = skipSpace(index + 1); continue; }
      if (text[index] === ']') { index = skipSpace(index + 1); if (index !== text.length) throw new Error('Unexpected data after the record array.'); return items; }
      throw new Error('Expected a comma or closing bracket between records.');
    }
    throw new Error('Unterminated record array.');
  }
  function validateBulkRecord(raw, index) {
    const label = `Record ${index + 1}`;
    try { rejectDuplicateJsonKeys(raw); } catch (error) { throw new Error(`${label} has invalid JSON: ${error.message}`); }
    let record;
    try { record = JSON.parse(preserveIdPrecision(raw)); } catch { throw new Error(`${label} is not valid JSON.`); }
    if (!record || typeof record !== 'object' || Array.isArray(record)) throw new Error(`${label} must be a JSON object.`);
    if (typeof record.id !== 'string' || !validId(record.id)) throw new Error(`${label} needs an unsigned 64-bit id.`);
    if (!Array.isArray(record.vector) || !record.vector.length || record.vector.some((value) => typeof value !== 'number' || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38)) throw new Error(`${label} needs a non-empty vector array of finite float32 values.`);
    if (state.stats?.dim && record.vector.length !== Number(state.stats.dim)) throw new Error(`${label} has ${record.vector.length} dimensions; this database expects ${state.stats.dim}.`);
    const rawMetadata = rawObjectProperty(raw, 'metadata');
    if (rawMetadata != null && rawMetadata !== 'null') {
      let metadata;
      try { metadata = parseUserJson(rawMetadata); } catch { throw new Error(`${label} metadata is invalid JSON or contains duplicate keys.`); }
      if (!metadata || typeof metadata !== 'object' || Array.isArray(metadata)) throw new Error(`${label} metadata must be a JSON object.`);
      validateMetadataKeys(metadata);
      for (const [key, value] of Object.entries(metadata)) {
        if (value === null || typeof value === 'object') throw new Error(`${label} metadata field “${key}” must be a scalar value.`);
        if (typeof value === 'number') {
          if (!Number.isFinite(value)) throw new Error(`${label} metadata number “${key}” must be finite.`);
          const rawValue = rawObjectProperty(rawMetadata, key);
          if (/^-?\d+$/.test(rawValue || '')) { const exact = BigInt(rawValue); if (exact < -(1n << 63n) || exact > (1n << 63n) - 1n) throw new Error(`${label} metadata integer “${key}” must fit signed 64-bit values.`); }
        }
      }
    }
    if (record.text != null && typeof record.text !== 'string') throw new Error(`${label} text must be a string.`);
  }
  function syncBulkVectorMode() {
    $('#apply-bulk-vector').innerHTML = `${$('#bulk-vector-mode').value === 'upsert' ? 'Upsert' : 'Add'} vectors ${icon('arrow-right', 'icon icon-xs')}`;
  }
  function openBulkVectorModal() {
    if (state.activeTask) { toast('Finish or cancel the current task first.'); return; }
    $('#bulk-vector-form').reset(); $('#bulk-vector-mode').value = 'create'; $('#bulk-vector-threads').value = '0';
    syncBulkVectorMode();
    openModal('bulk-vector-modal');
  }
  function closeBulkVectorModal() { closeModal('bulk-vector-modal'); }
  async function applyBulkVectors(event) {
    event.preventDefault();
    if (state.activeTask) { toast('Finish or cancel the current task first.'); return; }
    const raw = $('#bulk-vector-input').value.trim(); let records;
    try {
      if (!raw) throw new Error('Paste at least one vector record.');
      records = splitJsonArray(raw);
      if (!records.length) throw new Error('The record array is empty.');
      if (records.length > 100000) throw new Error('Up to 100,000 records can be sent at once.');
      records.forEach((record, index) => validateBulkRecord(record, index));
    } catch (error) { toast(error.message); return; }
    const mode = $('#bulk-vector-mode').value; const threads = Number($('#bulk-vector-threads').value);
    if (!Number.isInteger(threads) || threads < 0 || threads > 64) { toast('Threads must be between 0 and 64.'); return; }
    if (mode === 'upsert' && !window.confirm(`Upsert ${formatNumber(records.length)} vectors? Existing IDs will be replaced.`)) return;
    const button = $('#apply-bulk-vector'); button.disabled = true;
    const path = mode === 'upsert' ? '/api/vectors/upsert' : '/api/vectors';
    const action = mode === 'upsert' ? 'upserted' : 'added'; let task; let completed = 0; let inFlight = 0;
    try {
      task = beginTask(mode === 'upsert' ? 'Upserting vectors' : 'Adding vectors', records.length);
      const sendBatch = async (batch) => {
        ensureTaskActive(task);
        const body = `{"vectors":[${batch.join(',')}]${threads ? `,"threads":${threads}` : ''}}`;
        inFlight = batch.length;
        let result;
        try { result = await apiWithTaskRetry(task, path, { method: 'POST', body }); }
        catch (error) {
          if (error.status !== 413 || batch.length <= 1) throw error;
          inFlight = 0;
          const midpoint = Math.floor(batch.length / 2);
          await sendBatch(batch.slice(0, midpoint)); await sendBatch(batch.slice(midpoint));
          return;
        }
        ensureTaskActive(task);
        const confirmed = mode === 'upsert' ? Number(result?.upserted) : Number(result?.added);
        if (result?.success !== true || confirmed !== batch.length) throw new Error(`Server confirmed ${Number.isFinite(confirmed) ? formatNumber(confirmed) : 0} of ${formatNumber(batch.length)} records in this batch.`);
        completed += batch.length; inFlight = 0; task.completed = completed; updateTask(task);
      };
      let batch = []; let batchBytes = 0; const maxBatchBytes = 768 * 1024; const maxBatchRecords = 1000; const encoder = new TextEncoder();
      for (const record of records) {
        const recordBytes = encoder.encode(record).length + 1;
        if (batch.length && (batchBytes + recordBytes > maxBatchBytes || batch.length >= maxBatchRecords)) { await sendBatch(batch); batch = []; batchBytes = 0; }
        batch.push(record); batchBytes += recordBytes;
      }
      if (batch.length) await sendBatch(batch);
      ensureTaskActive(task);
      if (completed !== records.length) throw new Error(`Server confirmed ${formatNumber(completed)} of ${formatNumber(records.length)} records.`);
      closeBulkVectorModal(); state.offset = 0; $('#vector-filter').value = ''; await loadOverview();
      toast(`${mode === 'upsert' ? 'Upserted' : 'Added'} ${formatNumber(completed)} vector${completed === 1 ? '' : 's'}`);
      finishTask(task, mode === 'upsert' ? 'Bulk upsert complete' : 'Bulk add complete');
    } catch (error) {
      const uncertain = inFlight ? (error.status === 413 || error.status === 429 ? ` The current batch of ${formatNumber(inFlight)} records was rejected before processing; it was not written.` : ` The current batch of up to ${formatNumber(inFlight)} records may still be processed; check those IDs before retrying.`) : '';
      if (error.name !== 'AbortError' || !task?.cancelled || inFlight) toast(`Bulk ${mode === 'upsert' ? 'upsert' : 'add'} ${task?.cancelled ? 'cancelled' : 'stopped'}${completed ? ` after ${formatNumber(completed)} confirmed records` : ''}${uncertain}${error.name === 'AbortError' ? '.' : `: ${error.message}`}`);
      if (completed || task?.cancelled || inFlight) { state.offset = 0; await loadOverview(); }
      if (task) finishTask(task, task.cancelled ? 'Bulk write cancelled' : 'Bulk write stopped');
    } finally { if (!task || task.connectionGeneration === state.connectionGeneration) button.disabled = false; }
  }
  $('#refresh-button').addEventListener('click', () => { state.offset = 0; loadOverview(); });
  function updateActiveNavigation() {
    const current = window.location.hash || '#overview';
    document.querySelectorAll('.nav-item[href^="#"]').forEach((item) => {
      const active = item.getAttribute('href') === current;
      item.classList.toggle('active', active);
      if (active) item.setAttribute('aria-current', 'page'); else item.removeAttribute('aria-current');
    });
  }
  window.addEventListener('hashchange', updateActiveNavigation);
  updateActiveNavigation();
  $('#view-all-button').addEventListener('click', () => { state.limit = 20; state.offset = 0; $('#page-size').value = '20'; loadVectors(); });
  $('#page-size').addEventListener('change', () => { state.limit = Math.max(1, Number($('#page-size').value) || 20); state.offset = 0; loadVectors(); });
  $('#prev-page').addEventListener('click', () => { state.offset = Math.max(0, state.offset - state.limit); loadVectors(); });
  $('#next-page').addEventListener('click', () => { state.offset += state.limit; loadVectors(); });
  $('#vector-filter').addEventListener('input', () => { state.offset = 0; clearTimeout(state.filterTimer); state.filterTimer = setTimeout(loadVectors, 180); });
  $('#include-metadata').addEventListener('click', (event) => { state.includeMetadata = !state.includeMetadata; event.currentTarget.classList.toggle('on', state.includeMetadata); loadVectors(); });
  $('#include-text').addEventListener('click', (event) => { state.includeText = !state.includeText; event.currentTarget.classList.toggle('on', state.includeText); loadVectors(); });
  $('#delete-selected').addEventListener('click', deleteSelected);
  $('#select-all-vectors').addEventListener('click', selectAllVectors);
  $('#bulk-edit').addEventListener('click', openBulkEditor); $('#bulk-operation').addEventListener('change', updateBulkEditor); $('#bulk-edit-form').addEventListener('submit', applyBulkEdit); $('#close-bulk-edit').addEventListener('click', closeBulkEditor); $('#cancel-bulk-edit').addEventListener('click', closeBulkEditor);
  $('#similar-selected').addEventListener('click', findSimilarSelected);
  $('#delete-by-filter').addEventListener('click', openFilterDelete); $('#close-filter-delete').addEventListener('click', closeFilterDelete); $('#cancel-filter-delete').addEventListener('click', closeFilterDelete); $('#filter-delete-input').addEventListener('input', scheduleFilterDeleteCount); $('#filter-delete-form').addEventListener('submit', applyFilterDelete);
  $('#reranking-method').addEventListener('change', syncAdvancedVisibility);
  $('#search-pager-prev').addEventListener('click', () => pageSearch(-1));
  $('#search-pager-next').addEventListener('click', () => pageSearch(1));
  $('#open-metrics').addEventListener('click', () => openApiExplorer('GET', '/metrics', ''));
  document.querySelectorAll('[data-tool-mode]').forEach((button) => button.addEventListener('click', () => setToolMode(button.dataset.toolMode)));
  $('#distance-form').addEventListener('submit', (event) => { event.preventDefault(); runDistanceTool(); });
  $('#rerank-tool-method').addEventListener('change', syncRerankTool); syncRerankTool();
  $('#rerank-form').addEventListener('submit', (event) => { event.preventDefault(); runRerankTool(); });
  $('#bulk-add-button').addEventListener('click', openBulkVectorModal); $('#close-bulk-vector').addEventListener('click', closeBulkVectorModal); $('#cancel-bulk-vector').addEventListener('click', closeBulkVectorModal); $('#bulk-vector-form').addEventListener('submit', applyBulkVectors); $('#bulk-vector-mode').addEventListener('change', syncBulkVectorMode);
  setToolMode(state.toolMode);
  setSearchMode('vector');
  $('#cancel-task').addEventListener('click', () => { if ($('#cancel-task').textContent === 'Close') { $('#task-progress').hidden = true; return; } const task = state.activeTask; if (!task || task.cancelled) return; task.cancelled = true; task.controller.abort(); $('#cancel-task').disabled = true; $('#cancel-task').textContent = 'Stopping…'; $('#task-progress-title').textContent = `Stopping ${task.title.toLowerCase()}…`; $('#task-progress-detail').textContent = 'Stopped waiting for the current request. A request already received by the server may still finish; remaining batches will not run.'; });
  $('#select-page').addEventListener('change', (event) => { const boxes = [...document.querySelectorAll('[data-select-id]')]; if (event.target.checked && boxes.reduce((count, box) => count + Number(!state.selectedIds.has(box.dataset.selectId)), 0) + state.selectedIds.size > 100000) { event.target.checked = false; toast('Bulk actions are limited to 100,000 vectors.'); return; } boxes.forEach((box) => { if (event.target.checked) addSelectedId(box.dataset.selectId); else state.selectedIds.delete(box.dataset.selectId); }); syncSelectionUi(); });
  document.addEventListener('change', (event) => { const box = event.target.closest('[data-select-id]'); if (!box) return; if (box.checked && !addSelectedId(box.dataset.selectId)) box.checked = false; else if (!box.checked) state.selectedIds.delete(box.dataset.selectId); syncSelectionUi(); });
  $('#search-form').addEventListener('submit', (event) => { event.preventDefault(); runSearch(); });
  document.querySelectorAll('[data-graph-mode]').forEach((button) => button.addEventListener('click', () => {
    const mode = button.dataset.graphMode;
    if (state.graphMode !== mode) {
      state.graphRequest++; state.graphController?.abort(); state.graphController = null;
      const runButton = $('#graph-run'); runButton.disabled = false; runButton.innerHTML = `Analyze graph ${icon('arrow-right', 'icon icon-xs')}`;
      $('#graph-results').innerHTML = '<div class="results-placeholder"><strong>Ready to analyze</strong><span>Choose a graph view and run the analysis.</span></div>';
    }
    state.graphMode = mode;
    document.querySelectorAll('[data-graph-mode]').forEach((item) => item.classList.toggle('active', item === button));
  }));
  $('#graph-run').addEventListener('click', runGraphAnalysis);
  $('#batch-mode').addEventListener('change', updateBatchMode); $('#batch-run').addEventListener('click', runBatchSearch); $('#batch-include-text').addEventListener('change', (event) => { event.currentTarget.dataset.userTouched = 'true'; }); updateBatchMode();
  $('#batch-queries').addEventListener('keydown', (event) => { if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') { event.preventDefault(); runBatchSearch(); } });
  $('#query-input').addEventListener('keydown', (event) => { if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') { event.preventDefault(); $('#search-form').requestSubmit(); } });
  $('#text-query').addEventListener('keydown', (event) => { if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') { event.preventDefault(); $('#search-form').requestSubmit(); } });
  ['#distance-query', '#distance-vectors'].forEach((selector) => $(selector).addEventListener('keydown', (event) => { if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') { event.preventDefault(); $('#distance-form').requestSubmit(); } }));
  $('#rerank-candidates').addEventListener('keydown', (event) => { if ((event.metaKey || event.ctrlKey) && event.key === 'Enter') { event.preventDefault(); $('#rerank-form').requestSubmit(); } });
  document.querySelectorAll('[data-search-mode]').forEach((button) => button.addEventListener('click', () => setSearchMode(button.dataset.searchMode)));
  $('#export-button').addEventListener('click', exportVectors); $('#import-button').addEventListener('click', () => {
    if (state.activeTask) { toast('Finish or cancel the current task first.'); return; }
    const input = $('#import-file'); input.value = '';
    importVectors(new Promise((resolve) => { input.onchange = () => { input.onchange = null; resolve(input.files?.[0] || null); }; input.click(); }));
  });
  document.querySelectorAll('[data-admin]').forEach((button) => button.addEventListener('click', () => adminAction(button.dataset.admin)));
  $('#save-cache').addEventListener('click', () => configureCache(false)); $('#clear-cache').addEventListener('click', () => configureCache(true));
  $('#settings-form').addEventListener('submit', saveConnection); $('#test-connection').addEventListener('click', testConnection);
  $('#close-settings').addEventListener('click', closeSettings); $('#cancel-settings').addEventListener('click', closeSettings);
  document.querySelectorAll('.modal-backdrop').forEach((backdrop) => backdrop.addEventListener('click', (event) => {
    if (event.target === backdrop && !state.activeTask) closeModal(backdrop.id);
  }));
  $('#api-cancel').addEventListener('click', () => state.apiExplorerController?.abort());
  $('#api-response-pretty').addEventListener('click', () => {
    if (state.apiResponsePretty) { state.apiResponsePretty = false; $('#api-response').textContent = state.apiResponseRaw; $('#api-response-pretty').textContent = 'Pretty'; }
    else { try { $('#api-response').textContent = JSON.stringify(JSON.parse(state.apiResponseRaw), null, 2); state.apiResponsePretty = true; $('#api-response-pretty').textContent = 'Raw'; }
      catch { toast('This response is not valid JSON and cannot be formatted.'); return; } }
    $('#api-response-pretty').setAttribute('aria-pressed', String(state.apiResponsePretty));
  });
  $('#open-api-explorer').addEventListener('click', () => openApiExplorer()); $('#close-api-explorer').addEventListener('click', closeApiExplorer); $('#api-method').addEventListener('change', syncApiBodyVisibility); $('#api-path').addEventListener('input', syncApiBodyVisibility); $('#api-preset').addEventListener('change', applyApiPreset); $('#api-explorer-form').addEventListener('submit', sendApiExplorerRequest);
  $('#add-vector-button').addEventListener('click', () => openVectorModal()); $('#close-vector-modal').addEventListener('click', closeVectorModal); $('#cancel-vector').addEventListener('click', closeVectorModal);
  $('#vector-form').addEventListener('submit', async (event) => {
    event.preventDefault();
    const id = $('#record-id').value.trim(); if (!validId(id)) { toast('Vector ID must be an unsigned 64-bit integer.'); return; }
    try {
      const vector = JSON.parse($('#record-vector').value);
      if (!Array.isArray(vector) || vector.length === 0 || vector.some((value) => typeof value !== 'number' || !Number.isFinite(value) || Math.abs(value) > 3.4028234663852886e38)) throw new Error('Vector must be a non-empty array of finite float32 values.');
      if (state.stats?.dim && vector.length !== Number(state.stats.dim)) throw new Error(`Expected ${state.stats.dim} dimensions, received ${vector.length}.`);
      let metadata; const rawMetadata = $('#record-metadata').value.trim();
      if (rawMetadata) {
        metadata = parseUserJson(rawMetadata);
        if (!metadata || Array.isArray(metadata) || typeof metadata !== 'object') throw new Error('Metadata must be a JSON object.');
        validateMetadataKeys(metadata);
        for (const [key, value] of Object.entries(metadata)) {
          if (value === null || typeof value === 'object') throw new Error(`Metadata field “${key}” must be a scalar value.`);
          if (typeof value === 'number' && !Number.isFinite(value)) throw new Error(`Metadata number “${key}” must be finite.`);
        }
      }
      const text = $('#record-text').value; const fields = { vector }; if (text) fields.text = text;
      const editing = Boolean(state.editingRecord);
      if (editing) {
        const patch = { id, vector };
        patch.metadata = metadata && Object.keys(metadata).length ? '__NBASE_RAW_METADATA__' : null;
        patch.replaceMetadata = true;
        patch.text = text || null;
        let body = JSON.stringify({ items: [patch] });
        if (metadata && Object.keys(metadata).length) body = body.replace('"metadata":"__NBASE_RAW_METADATA__"', `"metadata":${rawMetadata}`);
        await api('/api/vectors/patch', { method: 'PATCH', body });
      } else {
        if (metadata && Object.keys(metadata).length) fields.metadata = '__NBASE_RAW_METADATA__';
        let body = rawIdBody(id, fields);
        if (metadata && Object.keys(metadata).length) body = body.replace('"metadata":"__NBASE_RAW_METADATA__"', `"metadata":${rawMetadata}`);
        await api('/api/vectors', { method: 'POST', body });
      }
      closeVectorModal(); state.offset = 0; $('#vector-filter').value = ''; await loadOverview(); toast(`Vector ${id} saved`);
    } catch (error) { toast(error instanceof SyntaxError ? 'Check the vector and metadata JSON syntax.' : error.message); }
  });
  document.addEventListener('click', (event) => {
    const communityMore = event.target.closest('[data-community-more]'); if (communityMore) { const index = Number(communityMore.dataset.communityMore); state.communityIdPages.set(index, (state.communityIdPages.get(index) || 0) + 1); $('#graph-results').innerHTML = renderCommunityResults(); return; }
    const communityPage = event.target.closest('[data-community-page]'); if (communityPage) { state.communityPage += communityPage.dataset.communityPage === 'next' ? 1 : -1; $('#graph-results').innerHTML = renderCommunityResults(); return; }
    const scroll = event.target.closest('[data-scroll]'); if (scroll) { const id = scroll.dataset.scroll; if (id === 'settings') openSettings(); else document.getElementById(id)?.scrollIntoView({ behavior: 'smooth' }); }
    const endpoint = event.target.closest('[data-explorer-path]'); if (endpoint) openApiExplorer(endpoint.dataset.explorerMethod, endpoint.dataset.explorerPath, endpoint.dataset.explorerBody || '');
    if (event.target.closest('[data-open-settings]')) openSettings();
    const edit = event.target.closest('[data-edit]'); if (edit) editVector(edit.dataset.edit);
    const remove = event.target.closest('[data-delete]'); if (remove) deleteVector(remove.dataset.delete);
    const similar = event.target.closest('[data-similar]'); if (similar) findSimilarById(similar.dataset.similar);
  });
  document.addEventListener('keydown', (event) => {
    const graphNode = event.target.closest?.('.graph-node[data-edit]'); if (graphNode && (event.key === 'Enter' || event.key === ' ')) { event.preventDefault(); editVector(graphNode.dataset.edit); return; }
    const openBackdrop = [...document.querySelectorAll('.modal-backdrop.open')].at(-1);
    if (event.key === 'Tab' && openBackdrop) {
      const dialog = openBackdrop.querySelector('.settings-modal'); const focusable = [...dialog.querySelectorAll('a[href], button:not([disabled]), input:not([disabled]):not([hidden]), select:not([disabled]):not([hidden]), textarea:not([disabled]):not([hidden]), [tabindex]:not([tabindex="-1"])')].filter((element) => element.getClientRects().length);
      if (!focusable.length) { event.preventDefault(); dialog.focus(); return; }
      const first = focusable[0]; const last = focusable[focusable.length - 1];
      if (event.shiftKey && (document.activeElement === first || !dialog.contains(document.activeElement))) { event.preventDefault(); last.focus(); }
      else if (!event.shiftKey && (document.activeElement === last || !dialog.contains(document.activeElement))) { event.preventDefault(); first.focus(); }
      return;
    }
    if (event.key === 'Escape' && openBackdrop) { if (!state.activeTask) { event.preventDefault(); closeModal(openBackdrop.id); } }
  });
  $('#collection-select')?.addEventListener('change', async (event) => {
    const next = event.target.value || 'default';
    state.activeCollection = next;
    state.offset = 0;
    state.selectedIds.clear();
    try { localStorage.setItem('nbase-studio-collection', next); } catch {}
    renderCollectionSelect();
    await loadOverview();
    toast(`Switched to collection "${next}"`);
  });
  const closeCollectionModal = () => closeModal('collection-modal');
  $('#open-collection-modal')?.addEventListener('click', () => {
    $('#col-status').textContent = '';
    $('#col-name').value = '';
    openModal('collection-modal');
    setTimeout(() => $('#col-name')?.focus(), 40);
  });
  $('#close-collection-modal')?.addEventListener('click', closeCollectionModal);
  $('#cancel-collection-modal')?.addEventListener('click', closeCollectionModal);
  $('#collection-form')?.addEventListener('submit', async (event) => {
    event.preventDefault();
    const name = $('#col-name').value.trim();
    const dim = Number($('#col-dim').value);
    const metric = $('#col-metric').value;
    const statusEl = $('#col-status');
    statusEl.textContent = 'Creating…';
    try {
      await requestAt(state.base, state.key, '/api/collections', {
        method: 'POST',
        body: JSON.stringify({ name, dim, metric }),
      });
      state.activeCollection = name;
      state.offset = 0;
      state.selectedIds.clear();
      try { localStorage.setItem('nbase-studio-collection', name); } catch {}
      closeCollectionModal();
      await loadOverview();
      toast(`Collection "${name}" (${dim}d, ${metric}) created`);
    } catch (error) {
      statusEl.textContent = error.message || 'Failed to create collection';
    }
  });
  $('#delete-collection-btn')?.addEventListener('click', async () => {
    const name = state.activeCollection;
    if (!name || name === 'default') return;
    if (!window.confirm(`Delete collection "${name}" and all of its vectors permanently?`)) return;
    try {
      await requestAt(state.base, state.key, `/api/collections/${encodeURIComponent(name)}`, { method: 'DELETE' });
      state.activeCollection = 'default';
      state.offset = 0;
      state.selectedIds.clear();
      try { localStorage.setItem('nbase-studio-collection', 'default'); } catch {}
      await loadOverview();
      toast(`Collection "${name}" deleted`);
    } catch (error) {
      toast(error.message || 'Failed to delete collection');
    }
  });
  $('#check-update-btn')?.addEventListener('click', async () => {
    const statusEl = $('#update-status-text');
    const installBtn = $('#install-update-btn');
    const linkEl = $('#update-release-link');
    const tag = ($('#update-tag-input')?.value || '').trim() || 'latest';
    statusEl.textContent = `Checking ${tag}…`;
    installBtn.hidden = true;
    installBtn.disabled = false;
    linkEl.hidden = true;
    try {
      const res = await requestAt(state.base, state.key, `/api/admin/update?tag=${encodeURIComponent(tag)}`);
      if (res?.update_available) {
        statusEl.textContent = `Update available: v${res.current} → v${res.latest} (${res.asset_name || 'no asset'})`;
      } else {
        statusEl.textContent = `Current: v${res?.current || '—'} · Release: v${res?.latest || '—'} (${res?.asset_name || 'no asset'})`;
      }
      if (res?.release_url) { linkEl.href = res.release_url; linkEl.hidden = false; }
      if (res?.asset_name) { installBtn.dataset.tag = tag; installBtn.dataset.version = res.latest || tag; installBtn.hidden = false; }
    } catch (error) {
      statusEl.textContent = error.message || 'Update check failed';
    }
  });
  $('#install-update-btn')?.addEventListener('click', async () => {
    const statusEl = $('#update-status-text');
    const installBtn = $('#install-update-btn');
    const tag = installBtn.dataset.tag || ($('#update-tag-input')?.value || '').trim() || 'latest';
    const ver = installBtn.dataset.version || tag;
    if (!window.confirm(`Download, verify SHA-256 checksum, and install nbase v${ver}? The service will restart briefly.`)) return;
    installBtn.disabled = true;
    statusEl.textContent = `Starting verified install for ${tag}…`;
    try {
      const res = await requestAt(state.base, state.key, '/api/admin/update', {
        method: 'POST',
        body: JSON.stringify({ tag }),
      });
      statusEl.textContent = res?.message || 'Update started in background';
      toast(statusEl.textContent);
    } catch (error) {
      statusEl.textContent = error.message || 'Failed to start update';
      installBtn.disabled = false;
    }
  });
  setInterval(() => { if (document.visibilityState === 'visible') loadOverview(); }, 30000);
  if (storageUnavailable) toast('Browser storage is unavailable. Studio will use this tab’s default connection settings.');
  loadOverview();
})();
