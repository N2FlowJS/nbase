import test from "node:test";
import assert from "node:assert/strict";
import http from "node:http";

import { NBaseClient, NBaseError } from "../src/index.js";

const MAX_UINT64_STR = "18446744073709551615";
const MAX_UINT64_BIGINT = 18446744073709551615n;
const MAX_INT64_STR = "9223372036854775807";
const MIN_INT64_STR = "-9223372036854775808";

async function withMockServer(handler, fn) {
  const requests = [];
  const server = http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (chunk) => chunks.push(chunk));
    req.on("end", () => {
      const bodyText = Buffer.concat(chunks).toString("utf8");
      requests.push({
        method: req.method,
        url: req.url,
        headers: req.headers,
        bodyText,
      });
      handler(req, res, bodyText);
    });
  });

  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  const { port } = server.address();
  const baseUrl = `http://127.0.0.1:${port}`;
  try {
    await fn({ baseUrl, requests });
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
}

test("Node.js SDK validates IDs, vectors, metadata, and filters locally", async () => {
  const client = new NBaseClient({ url: "http://127.0.0.1:1" });

  assert.throws(() => client.exists(-1), TypeError);
  assert.throws(() => client.exists(1.5), TypeError);
  assert.throws(() => client.exists(Number.MAX_SAFE_INTEGER + 1), TypeError);
  assert.throws(() => client.exists(-1n), RangeError);
  assert.throws(() => client.exists(1n << 64n), RangeError);
  assert.throws(() => client.exists("18446744073709551616"), TypeError);
  assert.throws(() => client.exists("not-a-number"), TypeError);

  assert.throws(() => client.add(1, []), TypeError);
  assert.throws(() => client.add(1, [Number.NaN]), TypeError);
  assert.throws(() => client.add(1, [1e39]), TypeError);

  assert.throws(() => client.add(1, [1, 2], { metadata: { "": 1 } }), TypeError);
  assert.throws(() => client.add(1, [1, 2], { metadata: JSON.parse('{"__proto__":1}') }), TypeError);
  assert.throws(() => client.add(1, [1, 2], { metadata: { constructor: "x" } }), TypeError);
  assert.throws(() => client.add(1, [1, 2], { metadata: { prototype: true } }), TypeError);
  assert.throws(() => client.add(1, [1, 2], { metadata: { big: Number.MAX_SAFE_INTEGER + 1 } }), TypeError);
  assert.throws(() => client.add(1, [1, 2], { metadata: { big: 1n << 63n } }), RangeError);

  assert.throws(() => client.deleteByFilter({}), TypeError);
  assert.throws(() => client.deleteByFilter([]), TypeError);
  assert.throws(() => client.search([1, 2], 5, { filters: [{ key: "tag", op: "regex", value: "a" }] }), TypeError);
  assert.throws(() => client.search([1, 2], 5, { filters: [{ key: "tag", op: "prefix", value: 123 }] }), TypeError);
  assert.throws(() => client.search([1, 2], 5, { filters: [{ key: "tag", op: "suffix", value: true }] }), TypeError);
  assert.throws(() => client.search([1, 2], 5, { filters: [{ key: "tag", op: "exists", value: "yes" }] }), TypeError);
  assert.throws(() => client.search([1, 2], 0), RangeError);
  assert.throws(() => client.searchRadius([1, 2], Number.POSITIVE_INFINITY), TypeError);

  assert.throws(() => client.searchMetadata({}, { offset: -1 }), RangeError);
  assert.throws(() => client.searchMetadata({}, { offset: -1n }), RangeError);
  assert.throws(() => client.searchMetadata({}, { offset: 1n << 64n }), RangeError);
  assert.throws(() => client.searchMetadata({}, { limit: 0 }), RangeError);

  assert.throws(() => client.patch(1, {}), TypeError);
  assert.throws(() => client.patch(1, { vector: [1, 2], replaceMetadata: true }), TypeError);
  assert.throws(() => client.distance([1, 2], [[1, 2, 3]]), RangeError);
  assert.throws(() => client.distance([1, 2], [[1, 2]], { metric: "bogus" }), TypeError);
  assert.throws(() => client.rerank([{ id: 1, distance: 0.1 }], { method: "bad" }), TypeError);
  assert.throws(() => client.rerank([{ id: 1, distance: 0.1 }], { lambda: 1.5 }), RangeError);
  assert.throws(() => client.configureCache({ maxEntries: -1 }), RangeError);
  assert.throws(() => client.importVectors([{ id: 1, vector: [1, 2] }, { id: 2, vector: [1, 2, 3] }]), RangeError);
  await assert.rejects(() => client.exportNdjson({ filters: [{ key: "a", op: "bad", value: 1 }] }), TypeError);
  await assert.rejects(() => client.importNdjson(123), TypeError);
});

test("Node.js SDK preserves uint64 IDs and signed 64-bit metadata integers", async () => {
  await withMockServer((req, res) => {
    res.setHeader("Content-Type", "application/json");
    if (req.url === "/api/vectors/get") {
      res.end(
        `{"vectors":[{"id":${MAX_UINT64_STR},"vector":[0.5,0.25],"metadata":{"big":${MAX_INT64_STR},"neg":${MIN_INT64_STR},"small":7}}]}`,
      );
      return;
    }
    if (req.url === "/api/search/relationships") {
      res.end(`{"edges":[{"src":${MAX_UINT64_STR},"dst":9007199254740992,"weight":0.125}]}`);
      return;
    }
    if (req.url === "/api/search/metadata") {
      res.end(`{"total":2,"offset":1,"limit":10,"ids":[1,${MAX_UINT64_STR}],"vectors":[{"id":${MAX_UINT64_STR}}]}`);
      return;
    }
    res.statusCode = 404;
    res.end('{"error":"not found"}');
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret-key" });

    const got = await client.getMany([MAX_UINT64_BIGINT, "1"]);
    assert.equal(requests[0].headers.authorization, "Bearer secret-key");
    assert.equal(requests[0].bodyText, `{"ids":["${MAX_UINT64_STR}","1"],"includeVectors":true,"includeMetadata":true,"includeText":false}`);
    assert.equal(got.vectors[0].id, MAX_UINT64_STR);
    assert.equal(got.vectors[0].metadata.big, MAX_INT64_STR);
    assert.equal(got.vectors[0].metadata.neg, MIN_INT64_STR);
    assert.equal(got.vectors[0].metadata.small, 7);

    const rels = await client.searchRelationships({ kNeighbors: 2 });
    assert.equal(rels.edges[0].src, MAX_UINT64_STR);
    assert.equal(rels.edges[0].dst, "9007199254740992");

    const metaRes = await client.searchMetadata(
      [
        { key: "title", op: "prefix", value: "vec" },
        { key: "title", op: "startsWith", value: "v" },
        { key: "title", op: "starts_with", value: "v" },
        { key: "ext", op: "suffix", value: ".bin" },
        { key: "ext", op: "endsWith", value: "in" },
        { key: "ext", op: "ends_with", value: "n" },
        { key: "note", op: "exists" },
      ],
      { offset: 18446744073709551610n, limit: 10, includeText: true },
    );
    assert.deepEqual(metaRes.ids, [1, MAX_UINT64_STR]);
    assert.match(requests[2].bodyText, /"offset":18446744073709551610/);
    assert.match(requests[2].bodyText, /"includeText":true/);
  });
});

test("Node.js SDK handles patch, CRUD, search, NDJSON export/import, redirects, and NBaseError", async () => {
  await withMockServer((req, res) => {
    if (req.url === "/redirect-target") {
      res.statusCode = 200;
      res.end('{"status":"ok"}');
      return;
    }
    if (req.url === "/health") {
      res.statusCode = 302;
      res.setHeader("Location", "/redirect-target");
      res.end();
      return;
    }
    if (req.url === "/api/vectors/patch") {
      res.setHeader("Content-Type", "application/json");
      res.end('{"updated":1}');
      return;
    }
    if (req.url === "/api/vectors/export") {
      res.setHeader("Content-Type", "application/x-ndjson");
      res.end(`{"id":1,"vector":[1,0],"metadata":{"k":"v"},"text":"hello"}\n{"id":${MAX_UINT64_STR},"vector":[0,1]}\n`);
      return;
    }
    if (req.url.startsWith("/api/vectors/import")) {
      res.setHeader("Content-Type", "application/json");
      if (req.url.includes("upsert=true")) {
        res.end('{"success":true,"imported":2}');
      } else {
        res.end('{"success":true,"imported":1}');
      }
      return;
    }
    if (req.url === "/api/vectors") {
      res.statusCode = 409;
      res.setHeader("Content-Type", "application/json");
      res.end('{"error":"duplicate id","partial":true,"vectors_written":1}');
      return;
    }
    res.setHeader("Content-Type", "application/json");
    res.end('{"ok":true}');
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret-key" });

    await assert.rejects(
      () => client.health(),
      (err) => err instanceof NBaseError,
    );
    assert.equal(requests.some((r) => r.url === "/redirect-target"), false);

    await client.patch(MAX_UINT64_BIGINT, { metadata: { a: 1 }, text: null, replaceMetadata: true });
    const patchBody = JSON.parse(requests[1].bodyText);
    assert.equal(patchBody.items[0].id, MAX_UINT64_STR);
    assert.equal(patchBody.items[0].text, null);
    assert.equal(patchBody.items[0].replaceMetadata, true);

    await client.addMany([{ id: 1, vector: [1, 0] }, { id: MAX_UINT64_BIGINT, vector: [0, 1] }], { upsert: true, threads: 2 });
    await client.patchMany([{ id: 1, metadata: { x: 2 }, replaceMetadata: true }]);
    await client.setMetadataMany([{ id: 1, metadata: { x: 3 } }], { update: true });
    await client.getMetadataMany([1, MAX_UINT64_BIGINT]);
    await client.deleteMetadataMany([1]);
    await client.setTextMany([{ id: 1, text: "doc" }]);
    await client.getTextMany([1, MAX_UINT64_BIGINT]);
    await client.deleteTextMany([1]);
    await client.existsMany([1, MAX_UINT64_BIGINT]);
    await client.deleteMany([1]);
    await client.deleteByFilter({ x: 3 });

    await client.search([1, 0], 5, { filters: [{ key: "tag", op: "prefix", value: "a" }], skipCache: true });
    await client.searchBatch([[1, 0]], 3, { maxDistance: 0.5 });
    await client.searchSimilar([1, MAX_UINT64_BIGINT], 4, { metric: "cosine" });
    await client.searchRadius([1, 0], 0.75);
    await client.searchRadiusBatch([[1, 0]], 0.75);
    await client.searchText("hello", 5);
    await client.searchTextBatch(["hello"], 5);
    await client.searchHybrid(null, "hello", 5);
    await client.searchHybridBatch([{ query: [1, 0], text: null }], 5);
    await client.distance([1, 0], [[0, 1]], { metric: "euclidean" });
    await client.rerank([{ id: MAX_UINT64_BIGINT, distance: 0.2 }], { method: "weighted", weights: { score: 1.5 }, k: 1 });
    await client.configureCache({ maxEntries: 128, clear: true });

    const exported = await client.exportVectors({ ids: [1, MAX_UINT64_BIGINT] });
    assert.equal(exported.length, 2);
    assert.equal(exported[0].id, 1);
    assert.equal(exported[1].id, MAX_UINT64_STR);

    const imported = await client.importVectors(
      [
        { id: 1, vector: [1, 0], metadata: { k: "v" }, text: "hello" },
        { id: MAX_UINT64_BIGINT, vector: [0, 1], text: null },
      ],
      { upsert: true, threads: 2 },
    );
    assert.equal(imported.imported, 2);
    const importReq = requests.find((r) => r.url.startsWith("/api/vectors/import"));
    assert.equal(importReq.headers["content-type"], "application/x-ndjson");
    assert.equal(importReq.url, "/api/vectors/import?upsert=true&threads=2");

    await assert.rejects(
      () => client.importNdjson('{"id":1,"vector":[1,0]}\n{"id":2,"vector":[0,1]}\n'),
      (err) => err instanceof NBaseError && err.payload?.imported === 1,
    );

    await assert.rejects(
      () => client.add(1, [1, 0]),
      (err) =>
        err instanceof NBaseError &&
        err.status === 409 &&
        err.message === "duplicate id" &&
        err.payload?.partial === true &&
        err.payload?.vectors_written === 1,
    );
  });
});

test("Node.js SDK supports multi-collection CRUD and path scoping", async () => {
  await withMockServer((req, res) => {
    res.setHeader("Content-Type", "application/json");
    res.end(JSON.stringify({ ok: true, method: req.method, url: req.url }));
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret" });
    await client.listCollections();
    await client.createCollection({ name: "qwen3", dim: 1024, metric: "cosine", cacheSize: 128 });
    await client.getCollection("qwen3");
    await client.deleteCollection("qwen3");

    const scoped = client.collection("qwen3");
    await scoped.stats();
    await scoped.search([1, 0], 3);
    await scoped.health();
    await scoped.listCollections();

    assert.deepEqual(
      requests.map((r) => `${r.method} ${r.url}`),
      [
        "GET /api/collections",
        "POST /api/collections",
        "GET /api/collections/qwen3",
        "DELETE /api/collections/qwen3",
        "GET /api/collections/qwen3/stats",
        "POST /api/collections/qwen3/search",
        "GET /health",
        "GET /api/collections",
      ],
    );
    assert.throws(() => client.collection("../bad"), TypeError);
    assert.throws(() => client.createCollection({ name: "bad name", dim: 4 }), TypeError);
    assert.throws(() => client.createCollection({ name: "valid", dim: -1 }), RangeError);
    assert.throws(() => client.createCollection({ name: "valid", dim: 4, kind: "table" }), RangeError);
    assert.throws(() => client.createCollection({ name: "valid", dim: 0, kind: "vector" }), RangeError);
    assert.throws(() => client.createCollection({ name: "valid", dim: 4, cacheSize: -1 }), RangeError);
    assert.throws(() => client.deleteCollection("default"), TypeError);
  });

  const existing = new Set(["qwen3"]);
  await withMockServer((req, res) => {
    res.setHeader("Content-Type", "application/json");
    if (req.method === "GET" && req.url.startsWith("/api/collections/")) {
      const name = decodeURIComponent(req.url.slice("/api/collections/".length));
      if (existing.has(name)) {
        res.end(JSON.stringify({ name, dim: 128 }));
      } else {
        res.statusCode = 404;
        res.end(JSON.stringify({ error: "not found" }));
      }
      return;
    }
    if (req.method === "POST" && req.url === "/api/collections") {
      existing.add("new_col");
      res.statusCode = 201;
      res.end(JSON.stringify({ name: "new_col", dim: 64 }));
      return;
    }
    res.end(JSON.stringify({ ok: true }));
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret" });
    assert.equal(await client.collectionExists("qwen3"), true);
    assert.equal(await client.collectionExists("new_col"), false);
    const created = await client.ensureCollection({ name: "new_col", dim: 64, metric: "cosine" });
    assert.equal(created.name, "new_col");
    const fetched = await client.ensureCollection({ name: "new_col", dim: 64, metric: "cosine" });
    assert.equal(fetched.name, "new_col");
    assert.equal(requests.filter((r) => r.method === "POST").length, 1);
  });
});

test("Node.js SDK supports Agent Memory helpers and mcpConfig", async () => {
  await withMockServer((req, res) => {
    res.setHeader("Content-Type", "application/json");
    res.end(JSON.stringify({ ok: true, method: req.method, url: req.url }));
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret" });
    await client.remember(101, "Prefers C11", { vector: [1, 0], category: "pref", agentId: "codex" });
    await client.remember(101, "Updated text");
    await client.recall("C11", { k: 3, category: "pref" });
    await client.recall("C11", { vector: [1, 0], k: 3, agentId: "codex" });
    await client.listMemories({ limit: 10, offset: 0, category: "pref", agentId: "codex" });
    await client.forget(101);

    const cfg = client.mcpConfig();
    assert.deepEqual(cfg.mcpServers.nbase, {
      command: "nbase-mcp",
      args: ["--url", baseUrl, "--api-key", "secret"],
    });
    assert.deepEqual(
      requests.map((r) => `${r.method} ${r.url}`),
      [
        "POST /api/vectors/upsert",
        "POST /api/vectors/text",
        "POST /api/search/text",
        "POST /api/search/hybrid",
        "POST /api/search/metadata",
        "DELETE /api/vectors/101",
      ],
    );
    assert.equal(JSON.parse(requests[0].bodyText).metadata.kind, "agent_memory");
    assert.deepEqual(JSON.parse(requests[2].bodyText).filters, { kind: "agent_memory", category: "pref" });
    assert.deepEqual(JSON.parse(requests[3].bodyText).filters, { kind: "agent_memory", agent_id: "codex" });
    assert.equal(JSON.parse(requests[3].bodyText).alpha, 0.5);
    assert.deepEqual(JSON.parse(requests[4].bodyText).filters, { kind: "agent_memory", category: "pref", agent_id: "codex" });
  });
});

test("Node.js SDK supports dim=0 table collections and rows CRUD/CAS/TTL/query", async () => {
  await withMockServer((req, res) => {
    res.setHeader("Content-Type", "application/json");
    if (req.method === "GET" && req.url === "/api/collections/kv_auto") {
      res.statusCode = 404;
      res.end(JSON.stringify({ error: "not found" }));
      return;
    }
    res.end(JSON.stringify({ success: true, method: req.method, url: req.url }));
  }, async ({ baseUrl, requests }) => {
    const client = new NBaseClient({ url: baseUrl, apiKey: "secret" });
    await client.createCollection({ name: "kv_state", dim: 0 });
    await client.createTable("sessions");
    await client.ensureTable("kv_auto");

    const tbl = client.collection("kv_state");
    await tbl.upsertRow("user:1", { role: "admin", version: 1, hits: 5 }, {
      ttlSec: 60,
      ifAbsent: true,
      ifMatch: { key: "version", value: 1 },
      atomicInc: { version: 1, hits: 2 },
      replaceAll: false,
    });
    await tbl.getRow("user:1");
    await tbl.listRows({ limit: 10, offset: 0, sortBy: "hits", sortDesc: true });
    await tbl.queryRows({ filter: [{ key: "hits", op: "gte", value: 5 }], sortBy: "hits", sortDesc: true, limit: 5, offset: 0 });
    await tbl.sweepExpired();
    await tbl.deleteRow("user:1");

    assert.deepEqual(
      requests.map((r) => `${r.method} ${r.url}`),
      [
        "POST /api/collections",
        "POST /api/collections",
        "GET /api/collections/kv_auto",
        "POST /api/collections",
        "POST /api/collections/kv_state/rows/upsert",
        "GET /api/collections/kv_state/rows/user%3A1",
        "GET /api/collections/kv_state/rows?limit=10&offset=0&sort_by=hits&sort_desc=true",
        "POST /api/collections/kv_state/rows/query",
        "POST /api/collections/kv_state/admin/sweep",
        "DELETE /api/collections/kv_state/rows/user%3A1",
      ],
    );

    assert.deepEqual(JSON.parse(requests[0].bodyText), { name: "kv_state", dim: 0 });
    assert.deepEqual(JSON.parse(requests[1].bodyText), { name: "sessions", dim: 0, kind: "table" });
    assert.deepEqual(JSON.parse(requests[4].bodyText), {
      pk: "user:1",
      fields: { role: "admin", version: 1, hits: 5 },
      ttl_sec: 60,
      if_absent: true,
      if_match: { key: "version", value: 1 },
      atomic_inc: { version: 1, hits: 2 },
      replace_all: false,
    });

    assert.throws(() => client.upsertRow("user:1", {}), TypeError);
    assert.throws(() => tbl.upsertRow("", {}), TypeError);
    assert.throws(() => tbl.upsertRow("a".repeat(256), {}), TypeError);
    assert.throws(() => tbl.upsertRow("u", {}, { atomicInc: { note: "bad" } }), TypeError);
    assert.throws(() => tbl.upsertRow("u", {}, { ttlSec: -2 }), RangeError);
  });
});
