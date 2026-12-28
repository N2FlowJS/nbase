use std::io::Read;
use std::time::Duration;

use serde::Serialize;
use serde_json::{Map, Value};
use ureq::Agent;

use crate::error::NBaseError;
use crate::options::{
    AddManyOptions, AddOptions, ExportOptions, GetManyOptions, GetOptions, HybridQuery,
    ImportOptions, ListRowsOptions, MetadataItem, MetadataSearchOptions, Patch, PatchValue,
    QueryRowsOptions, RerankCandidate, RerankOptions, SearchOptions, TextItem, UpsertRowOptions,
    VectorRecord,
};
use crate::validate;
use crate::Metadata;

/// Blocking client for an nbase `nbased` server.
///
/// The client keeps a pooled HTTP agent and can be shared between threads.
pub struct NBaseClient {
    base_url: String,
    api_key: Option<String>,
    timeout: Duration,
    collection: Option<String>,
    agent: Agent,
}

impl NBaseClient {
    /// Create a client for `url`, for example `http://127.0.0.1:1307`.
    pub fn new(url: impl Into<String>) -> Self {
        let base_url = url.into().trim_end_matches('/').to_string();
        let timeout = Duration::from_secs(30);
        Self {
            base_url,
            api_key: None,
            timeout,
            collection: None,
            agent: Self::build_agent(timeout),
        }
    }

    /// Scope requests to a specific collection (rewrites `/api/*` and `/stats`).
    pub fn with_collection(mut self, name: impl Into<String>) -> Self {
        let name = name.into();
        if name.is_empty() || name == "default" {
            self.collection = None;
        } else {
            self.collection = Some(name);
        }
        self
    }

    /// Return a cloned client scoped to `name`.
    pub fn collection(&self, name: impl Into<String>) -> Self {
        Self {
            base_url: self.base_url.clone(),
            api_key: self.api_key.clone(),
            timeout: self.timeout,
            collection: None,
            agent: Self::build_agent(self.timeout),
        }
        .with_collection(name)
    }

    fn scope_path(&self, path: &str) -> String {
        let Some(col) = &self.collection else {
            return path.to_string();
        };
        if path == "/stats" || path.starts_with("/stats?") {
            return format!("/api/collections/{col}/{}", &path[1..]);
        }
        if path.starts_with("/api/")
            && !path.starts_with("/api/collections")
            && !path.starts_with("/api/admin/update")
        {
            return format!("/api/collections/{col}/{}", &path[5..]);
        }
        path.to_string()
    }

    fn build_agent(timeout: Duration) -> Agent {
        ureq::AgentBuilder::new()
            .timeout(timeout)
            .redirects(0)
            .build()
    }

    /// Send `Authorization: Bearer` with every request.
    pub fn with_api_key(mut self, api_key: impl Into<String>) -> Self {
        self.api_key = Some(api_key.into());
        self
    }

    /// Replace the request timeout. The default is 30 seconds.
    pub fn with_timeout(mut self, timeout: Duration) -> Self {
        self.timeout = timeout;
        self.agent = Self::build_agent(timeout);
        self
    }

    /// List all collections on the server (`GET /api/collections`).
    pub fn list_collections(&self) -> Result<Value, NBaseError> {
        self.request_json("GET", "/api/collections", None)
    }

    /// Inspect one collection (`GET /api/collections/:name`).
    pub fn get_collection(&self, name: &str) -> Result<Value, NBaseError> {
        validate_collection_name(name)?;
        self.request_json("GET", &format!("/api/collections/{name}"), None)
    }

    /// Create a collection (`POST /api/collections`) with explicit kind (`"vector"` or `"table"`).
    pub fn create_collection_with_kind(
        &self,
        name: &str,
        dim: u32,
        kind: Option<&str>,
        metric: &str,
        cache_size: Option<u64>,
    ) -> Result<Value, NBaseError> {
        validate_collection_name(name)?;
        let is_table = match kind {
            None | Some("vector") => {
                if dim == 0 || dim > 65536 {
                    return Err(NBaseError::validation("dim must be in 1..=65536"));
                }
                validate_metric(metric)?;
                false
            }
            Some("table") => {
                if dim != 0 {
                    return Err(NBaseError::validation(
                        "Table collections must use dim = 0",
                    ));
                }
                true
            }
            Some(other) => {
                return Err(NBaseError::validation(format!(
                    "Unsupported collection kind: {other}"
                )));
            }
        };
        let mut body = Map::new();
        body.insert("name".to_string(), Value::from(name));
        body.insert("dim".to_string(), Value::from(dim));
        if let Some(kind_str) = kind {
            body.insert("kind".to_string(), Value::from(kind_str));
        }
        if !is_table {
            body.insert("metric".to_string(), Value::from(metric));
        }
        if let Some(cache_size) = cache_size {
            body.insert("cacheSize".to_string(), Value::from(cache_size));
        }
        self.request_json("POST", "/api/collections", Some(&Value::Object(body)))
    }

    /// Create a vector collection (`POST /api/collections`).
    pub fn create_collection(
        &self,
        name: &str,
        dim: u32,
        metric: &str,
        cache_size: Option<u64>,
    ) -> Result<Value, NBaseError> {
        self.create_collection_with_kind(name, dim, None, metric, cache_size)
    }

    /// Create a vectorless state/relational table collection (`dim = 0`, `kind = "table"`).
    pub fn create_table(&self, name: &str) -> Result<Value, NBaseError> {
        self.create_collection_with_kind(name, 0, Some("table"), "cosine", None)
    }

    /// Delete a non-default collection (`DELETE /api/collections/:name`).
    pub fn delete_collection(&self, name: &str) -> Result<Value, NBaseError> {
        validate_collection_name(name)?;
        if name == "default" {
            return Err(NBaseError::validation("Cannot delete the default collection."));
        }
        self.request_json("DELETE", &format!("/api/collections/{name}"), None)
    }

    /// Return `true` if a collection exists on the server, `false` on HTTP 404.
    pub fn collection_exists(&self, name: &str) -> Result<bool, NBaseError> {
        match self.get_collection(name) {
            Ok(_) => Ok(true),
            Err(err) if err.status() == Some(404) => Ok(false),
            Err(err) => Err(err),
        }
    }

    /// Get an existing collection, or create it if it returns HTTP 404.
    pub fn ensure_collection(
        &self,
        name: &str,
        dim: u32,
        metric: &str,
        cache_size: Option<u64>,
    ) -> Result<Value, NBaseError> {
        match self.get_collection(name) {
            Ok(val) => Ok(val),
            Err(err) if err.status() == Some(404) => {
                self.create_collection(name, dim, metric, cache_size)
            }
            Err(err) => Err(err),
        }
    }

    /// Get an existing table collection, or create a `dim = 0` table if it returns HTTP 404.
    pub fn ensure_table(&self, name: &str) -> Result<Value, NBaseError> {
        match self.get_collection(name) {
            Ok(val) => Ok(val),
            Err(err) if err.status() == Some(404) => self.create_table(name),
            Err(err) => Err(err),
        }
    }

    fn require_named_collection(&self) -> Result<(), NBaseError> {
        match &self.collection {
            Some(col) if !col.is_empty() && col != "default" => Ok(()),
            _ => Err(NBaseError::validation(
                "Table rows API requires selecting a named table collection via client.collection(name)",
            )),
        }
    }

    /// Insert or update a row in the selected `dim = 0` table collection (`POST /api/rows/upsert`).
    pub fn upsert_row(
        &self,
        pk: &str,
        fields: Option<Metadata>,
        options: UpsertRowOptions,
    ) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        validate::validate_row_pk(pk)?;
        let mut body = Map::new();
        body.insert("pk".to_string(), Value::from(pk));
        if let Some(fields) = fields {
            validate::validate_metadata(&fields, "fields")?;
            body.insert("fields".to_string(), Value::Object(fields));
        }
        if let Some(ttl_sec) = options.ttl_sec {
            if ttl_sec < -1 {
                return Err(NBaseError::validation("ttl_sec must be >= -1"));
            }
            body.insert("ttl_sec".to_string(), Value::from(ttl_sec));
        }
        if let Some(if_absent) = options.if_absent {
            body.insert("if_absent".to_string(), Value::from(if_absent));
        }
        if let Some(if_match) = &options.if_match {
            validate::validate_row_if_match(&if_match.key, &if_match.value)?;
            let mut mobj = Map::new();
            mobj.insert("key".to_string(), Value::from(if_match.key.as_str()));
            mobj.insert("value".to_string(), if_match.value.clone());
            body.insert("if_match".to_string(), Value::Object(mobj));
        }
        if let Some(atomic_inc) = &options.atomic_inc {
            validate::validate_row_atomic_inc(atomic_inc)?;
            body.insert("atomic_inc".to_string(), Value::Object(atomic_inc.clone()));
        }
        if let Some(replace_all) = options.replace_all {
            body.insert("replace_all".to_string(), Value::from(replace_all));
        }
        self.request_json("POST", "/api/rows/upsert", Some(&Value::Object(body)))
    }

    /// Fetch a single row by primary key (`GET /api/rows/:pk`).
    pub fn get_row(&self, pk: &str) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        validate::validate_row_pk(pk)?;
        let enc = encode_uri_component(pk);
        self.request_json("GET", &format!("/api/rows/{enc}"), None)
    }

    /// Delete a single row by primary key (`DELETE /api/rows/:pk`).
    pub fn delete_row(&self, pk: &str) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        validate::validate_row_pk(pk)?;
        let enc = encode_uri_component(pk);
        self.request_json("DELETE", &format!("/api/rows/{enc}"), None)
    }

    /// List/paginate rows from the selected table (`GET /api/rows`).
    pub fn list_rows(&self, options: ListRowsOptions) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        validate::validate_row_pagination(options.limit, options.sort_by.as_deref())?;
        let mut params = Vec::new();
        if let Some(limit) = options.limit {
            params.push(format!("limit={limit}"));
        }
        if let Some(offset) = options.offset {
            params.push(format!("offset={offset}"));
        }
        if let Some(sort_by) = &options.sort_by {
            params.push(format!("sort_by={}", encode_uri_component(sort_by)));
        }
        if let Some(sort_desc) = options.sort_desc {
            params.push(format!("sort_desc={sort_desc}"));
        }
        let path = if params.is_empty() {
            "/api/rows".to_string()
        } else {
            format!("/api/rows?{}", params.join("&"))
        };
        self.request_json("GET", &path, None)
    }

    /// Query rows with a metadata filter, sort, and pagination (`POST /api/rows/query`).
    pub fn query_rows(&self, options: QueryRowsOptions) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        validate::validate_row_pagination(options.limit, options.sort_by.as_deref())?;
        let mut body = Map::new();
        if let Some(filter) = options.filter {
            validate::validate_filter(&filter, "filter", true)?;
            body.insert("filter".to_string(), filter);
        }
        if let Some(sort_by) = options.sort_by {
            body.insert("sort_by".to_string(), Value::from(sort_by));
        }
        if let Some(sort_desc) = options.sort_desc {
            body.insert("sort_desc".to_string(), Value::from(sort_desc));
        }
        if let Some(limit) = options.limit {
            body.insert("limit".to_string(), Value::from(limit));
        }
        if let Some(offset) = options.offset {
            body.insert("offset".to_string(), Value::from(offset));
        }
        self.request_json("POST", "/api/rows/query", Some(&Value::Object(body)))
    }

    /// Sweep expired TTL rows on the selected table collection (`POST /api/admin/sweep`).
    pub fn sweep_expired(&self) -> Result<Value, NBaseError> {
        self.require_named_collection()?;
        self.request_json("POST", "/api/admin/sweep", Some(&serde_json::json!({})))
    }

    // -- agent memory & MCP ------------------------------------------------

    fn memory_filter(category: Option<&str>, agent_id: Option<&str>) -> Value {
        let mut filters = Map::new();
        filters.insert("kind".to_string(), Value::from("agent_memory"));
        if let Some(cat) = category.filter(|s| !s.is_empty()) {
            filters.insert("category".to_string(), Value::from(cat));
        }
        if let Some(aid) = agent_id.filter(|s| !s.is_empty()) {
            filters.insert("agent_id".to_string(), Value::from(aid));
        }
        Value::Object(filters)
    }

    /// Store or update an agent memory record (`kind = "agent_memory"`).
    /// Pass `vector: Some(...)` to create/upsert; pass `None` to update text on an existing ID.
    pub fn remember(
        &self,
        id: u64,
        text: &str,
        vector: Option<&[f32]>,
        category: Option<&str>,
        agent_id: Option<&str>,
    ) -> Result<Value, NBaseError> {
        if text.is_empty() {
            return Err(NBaseError::validation("text must be a non-empty string"));
        }
        if let Some(vec) = vector {
            let mut meta = crate::Metadata::new();
            meta.insert("kind".to_string(), Value::from("agent_memory"));
            if let Some(cat) = category.filter(|s| !s.is_empty()) {
                meta.insert("category".to_string(), Value::from(cat));
            }
            if let Some(aid) = agent_id.filter(|s| !s.is_empty()) {
                meta.insert("agent_id".to_string(), Value::from(aid));
            }
            self.upsert(
                id,
                vec,
                AddOptions {
                    metadata: Some(meta),
                    text: Some(text.to_string()),
                },
            )
        } else {
            self.set_text(id, text)
        }
    }

    /// Recall agent memories via Hybrid RRF (when `vector` is `Some`) or BM25 text search.
    pub fn recall(
        &self,
        query: &str,
        vector: Option<&[f32]>,
        k: u32,
        category: Option<&str>,
        agent_id: Option<&str>,
    ) -> Result<Value, NBaseError> {
        if query.is_empty() {
            return Err(NBaseError::validation("query must be a non-empty string"));
        }
        let mut opts = SearchOptions {
            filters: Some(Self::memory_filter(category, agent_id)),
            include_metadata: Some(true),
            include_text: Some(true),
            ..SearchOptions::default()
        };
        if let Some(vec) = vector {
            opts.alpha = Some(0.5);
            opts.rrf_k = Some(60);
            self.search_hybrid(Some(vec), Some(query), k, opts)
        } else {
            self.search_text(query, k, opts)
        }
    }

    /// List stored agent memories (`kind = "agent_memory"`) with pagination.
    pub fn list_memories(
        &self,
        limit: u32,
        offset: u64,
        category: Option<&str>,
        agent_id: Option<&str>,
    ) -> Result<Value, NBaseError> {
        let filters = Self::memory_filter(category, agent_id);
        self.search_metadata(
            Some(&filters),
            MetadataSearchOptions {
                offset,
                limit,
                include_vectors: false,
                include_metadata: true,
                include_text: true,
            },
        )
    }

    /// Delete an agent memory record by ID.
    pub fn forget(&self, id: u64) -> Result<Value, NBaseError> {
        self.delete(id)
    }

    /// Return a ready-to-paste `mcpServers` JSON config for coding agents.
    pub fn mcp_config(&self, command: &str, server_name: &str) -> Value {
        let mut args = vec!["--url".to_string(), self.base_url.clone()];
        if let Some(key) = &self.api_key {
            args.push("--api-key".to_string());
            args.push(key.clone());
        }
        serde_json::json!({
            "mcpServers": {
                server_name: {
                    "command": command,
                    "args": args
                }
            }
        })
    }

    /// Base URL without a trailing slash.
    pub fn base_url(&self) -> &str {
        &self.base_url
    }

    /// Parse a decimal string into a full-range unsigned 64-bit vector ID.
    pub fn parse_id(value: &str) -> Result<u64, NBaseError> {
        if value.is_empty() || !value.bytes().all(|byte| byte.is_ascii_digit()) {
            return Err(NBaseError::validation(
                "Vector IDs must be unsigned 64-bit integers",
            ));
        }
        value
            .parse::<u64>()
            .map_err(|_| NBaseError::validation("Vector IDs must fit the unsigned 64-bit range"))
    }

    // -- transport ---------------------------------------------------------

    fn send(
        &self,
        method: &str,
        path: &str,
        body: Option<Vec<u8>>,
        content_type: Option<&str>,
        accept: &str,
    ) -> Result<Vec<u8>, NBaseError> {
        let scoped = self.scope_path(path);
        let url = format!("{}{}", self.base_url, scoped);
        let mut request = self.agent.request(method, &url).set("Accept", accept);
        if let Some(api_key) = &self.api_key {
            request = request.set("Authorization", &format!("Bearer {api_key}"));
        }
        if let Some(content_type) = content_type {
            request = request.set("Content-Type", content_type);
        }
        let result = match body {
            Some(body) => {
                let text = String::from_utf8(body)
                    .map_err(|error| NBaseError::transport("Request body must be UTF-8", error))?;
                request.send_string(&text)
            }
            None => request.call(),
        };
        match result {
            Ok(response) => {
                let status = response.status();
                if (200..300).contains(&status) {
                    read_body(response)
                } else {
                    Err(status_error(status, response))
                }
            }
            Err(ureq::Error::Status(status, response)) => Err(status_error(status, response)),
            Err(ureq::Error::Transport(error)) => {
                Err(NBaseError::transport(error.to_string(), error))
            }
        }
    }

    fn request_json(
        &self,
        method: &str,
        path: &str,
        body: Option<&Value>,
    ) -> Result<Value, NBaseError> {
        let encoded = match body {
            Some(body) => Some(serde_json::to_vec(body).map_err(|error| {
                NBaseError::validation(format!("could not encode request body: {error}"))
            })?),
            None => None,
        };
        let content_type = encoded.as_ref().map(|_| "application/json");
        let bytes = self.send(method, path, encoded, content_type, "application/json")?;
        parse_json(&bytes)
    }

    fn request_text(
        &self,
        method: &str,
        path: &str,
        body: Option<&Value>,
    ) -> Result<String, NBaseError> {
        let encoded = match body {
            Some(body) => Some(serde_json::to_vec(body).map_err(|error| {
                NBaseError::validation(format!("could not encode request body: {error}"))
            })?),
            None => None,
        };
        let content_type = encoded.as_ref().map(|_| "application/json");
        let bytes = self.send(
            method,
            path,
            encoded,
            content_type,
            "application/x-ndjson, text/plain",
        )?;
        String::from_utf8(bytes)
            .map_err(|error| NBaseError::transport("Server returned invalid UTF-8 text", error))
    }

    fn request_ndjson(&self, path: &str, ndjson: &str) -> Result<Value, NBaseError> {
        let bytes = self.send(
            "POST",
            path,
            Some(ndjson.as_bytes().to_vec()),
            Some("application/x-ndjson"),
            "application/json",
        )?;
        parse_json(&bytes)
    }

    // -- health ------------------------------------------------------------

    /// `GET /health`.
    pub fn health(&self) -> Result<Value, NBaseError> {
        self.request_json("GET", "/health", None)
    }

    /// `GET /stats`.
    pub fn stats(&self) -> Result<Value, NBaseError> {
        self.request_json("GET", "/stats", None)
    }

    // -- vector CRUD -------------------------------------------------------

    /// Insert a vector. Fails if the ID already exists.
    pub fn add(
        &self,
        id: u64,
        vector: &[f32],
        options: AddOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_vector(vector, "vector")?;
        let mut body = Map::new();
        body.insert("id".to_string(), Value::from(id));
        body.insert("vector".to_string(), vector_value(vector));
        insert_add_fields(&mut body, options)?;
        self.request_json("POST", "/api/vectors", Some(&Value::Object(body)))
    }

    /// Insert or replace a vector.
    pub fn upsert(
        &self,
        id: u64,
        vector: &[f32],
        options: AddOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_vector(vector, "vector")?;
        let mut body = Map::new();
        body.insert("id".to_string(), Value::from(id));
        body.insert("vector".to_string(), vector_value(vector));
        insert_add_fields(&mut body, options)?;
        self.request_json("POST", "/api/vectors/upsert", Some(&Value::Object(body)))
    }

    /// Apply a partial update to one vector.
    pub fn patch(&self, patch: &Patch) -> Result<Value, NBaseError> {
        let item = patch_value(patch)?;
        let body = serde_json::json!({ "items": [item] });
        self.request_json("PATCH", "/api/vectors/patch", Some(&body))
    }

    /// Apply partial updates to up to 100,000 vectors.
    pub fn patch_many(&self, patches: &[Patch]) -> Result<Value, NBaseError> {
        validate::validate_batch(patches, "patch_many", 100_000)?;
        let items = patches
            .iter()
            .map(patch_value)
            .collect::<Result<Vec<_>, _>>()?;
        let body = serde_json::json!({ "items": items });
        self.request_json("PATCH", "/api/vectors/patch", Some(&body))
    }

    /// Insert or upsert up to 100,000 vectors in one request.
    pub fn add_many(
        &self,
        records: &[VectorRecord],
        options: AddManyOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(records, "add_many", 100_000)?;
        validate::validate_threads(options.threads)?;
        let mut dimension = None;
        let mut encoded = Vec::with_capacity(records.len());
        for (index, record) in records.iter().enumerate() {
            validate::validate_vector(&record.vector, &format!("vectors[{index}].vector"))?;
            if let Some(expected) = dimension {
                if record.vector.len() != expected {
                    return Err(NBaseError::validation(format!(
                        "vectors[{index}] has a different vector dimension"
                    )));
                }
            } else {
                dimension = Some(record.vector.len());
            }
            let mut item = Map::new();
            item.insert("id".to_string(), Value::from(record.id));
            item.insert("vector".to_string(), vector_value(&record.vector));
            insert_optional_fields(&mut item, record.metadata.as_ref(), record.text.as_deref())?;
            encoded.push(Value::Object(item));
        }
        let mut body = Map::new();
        body.insert("vectors".to_string(), Value::Array(encoded));
        if let Some(threads) = options.threads {
            body.insert("threads".to_string(), Value::from(threads));
        }
        let path = if options.upsert {
            "/api/vectors/upsert"
        } else {
            "/api/vectors"
        };
        self.request_json("POST", path, Some(&Value::Object(body)))
    }

    /// Fetch one vector.
    pub fn get(&self, id: u64, options: GetOptions) -> Result<Value, NBaseError> {
        let path = format!(
            "/api/vectors/{id}?includeVector={}&includeMetadata={}&includeText={}",
            options.include_vector, options.include_metadata, options.include_text
        );
        self.request_json("GET", &path, None)
    }

    /// Fetch up to 100,000 vectors.
    pub fn get_many(
        &self,
        ids: &[u64],
        options: GetManyOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(ids, "get_many", 100_000)?;
        let body = serde_json::json!({
            "ids": ids,
            "includeVectors": options.include_vectors,
            "includeMetadata": options.include_metadata,
            "includeText": options.include_text,
        });
        self.request_json("POST", "/api/vectors/get", Some(&body))
    }

    /// Check whether a vector exists.
    pub fn exists(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("GET", &format!("/api/vectors/{id}/exists"), None)
    }

    /// Check up to 100,000 IDs in one request.
    pub fn exists_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "exists_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json("POST", "/api/vectors/exists", Some(&serde_json::json!({ "ids": ids })))
    }

    /// Delete one vector.
    pub fn delete(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("DELETE", &format!("/api/vectors/{id}"), None)
    }

    /// Delete up to 100,000 vectors by ID.
    pub fn delete_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "delete_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json("POST", "/api/vectors/delete", Some(&serde_json::json!({ "ids": ids })))
    }

    /// Delete every vector matching a metadata filter.
    pub fn delete_by_filter(&self, filters: &Value) -> Result<Value, NBaseError> {
        validate::validate_filter(filters, "filters", false)?;
        self.request_json(
            "POST",
            "/api/vectors/delete",
            Some(&serde_json::json!({ "filters": filters })),
        )
    }

    /// Count vectors, optionally matching a filter.
    pub fn count(&self, filters: Option<&Value>) -> Result<Value, NBaseError> {
        match filters {
            None => self.request_json("GET", "/api/vectors/count", None),
            Some(filters) => {
                validate::validate_filter(filters, "filters", true)?;
                self.request_json(
                    "POST",
                    "/api/vectors/count",
                    Some(&serde_json::json!({ "filters": filters })),
                )
            }
        }
    }

    // -- search ------------------------------------------------------------

    /// Vector k-NN search.
    pub fn search(
        &self,
        query: &[f32],
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_vector(query, "query")?;
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        body.insert("query".to_string(), vector_value(query));
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search", Some(&Value::Object(body)))
    }

    /// Paginated metadata scan.
    pub fn search_metadata(
        &self,
        filters: Option<&Value>,
        options: MetadataSearchOptions,
    ) -> Result<Value, NBaseError> {
        if !(1..=10_000).contains(&options.limit) {
            return Err(NBaseError::validation(
                "search_metadata limit must be an integer in 1..10000",
            ));
        }
        let filters = filters.cloned().unwrap_or_else(|| Value::Object(Map::new()));
        validate::validate_filter(&filters, "filters", true)?;
        let body = serde_json::json!({
            "filters": filters,
            "offset": options.offset,
            "limit": options.limit,
            "includeVectors": options.include_vectors,
            "includeMetadata": options.include_metadata,
            "includeText": options.include_text,
        });
        self.request_json("POST", "/api/search/metadata", Some(&body))
    }

    /// Vector batch search for up to 10,000 queries.
    pub fn search_batch(
        &self,
        queries: &[Vec<f32>],
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(queries, "search_batch", 10_000)?;
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        for (index, query) in queries.iter().enumerate() {
            validate::validate_vector(query, &format!("queries[{index}]"))?;
        }
        let mut body = options_map(&options)?;
        body.insert("queries".to_string(), vectors_value(queries));
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search/batch", Some(&Value::Object(body)))
    }

    /// Find neighbors of existing vectors.
    pub fn search_similar(
        &self,
        ids: &[u64],
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        if ids.is_empty() || ids.len() > 1_000 {
            return Err(NBaseError::validation(
                "search_similar requires 1 to 1,000 vector IDs",
            ));
        }
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        body.insert("ids".to_string(), serde_json::json!(ids));
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search/similar", Some(&Value::Object(body)))
    }

    /// Radius search around a query vector.
    pub fn search_radius(
        &self,
        query: &[f32],
        max_distance: f32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_vector(query, "query")?;
        validate::validate_max_distance(max_distance, "maxDistance")?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        body.insert("query".to_string(), vector_value(query));
        body.insert("maxDistance".to_string(), Value::from(max_distance));
        self.request_json("POST", "/api/search/radius", Some(&Value::Object(body)))
    }

    /// Radius search for up to 10,000 query vectors.
    pub fn search_radius_batch(
        &self,
        queries: &[Vec<f32>],
        max_distance: f32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(queries, "search_radius_batch", 10_000)?;
        validate::validate_max_distance(max_distance, "maxDistance")?;
        validate_search_options(&options)?;
        for (index, query) in queries.iter().enumerate() {
            validate::validate_vector(query, &format!("queries[{index}]"))?;
        }
        let mut body = options_map(&options)?;
        body.insert("queries".to_string(), vectors_value(queries));
        body.insert("maxDistance".to_string(), Value::from(max_distance));
        self.request_json(
            "POST",
            "/api/search/radius/batch",
            Some(&Value::Object(body)),
        )
    }

    /// BM25 text search.
    pub fn search_text(
        &self,
        query: &str,
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        body.insert("query".to_string(), Value::from(query));
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search/text", Some(&Value::Object(body)))
    }

    /// BM25 text batch search for up to 1,000 queries.
    pub fn search_text_batch(
        &self,
        queries: &[String],
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(queries, "search_text_batch", 1_000)?;
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        body.insert("queries".to_string(), serde_json::json!(queries));
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search/text/batch", Some(&Value::Object(body)))
    }

    /// Hybrid vector and BM25 search. Provide a vector, text, or both.
    pub fn search_hybrid(
        &self,
        query: Option<&[f32]>,
        text: Option<&str>,
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        if let Some(query) = query {
            validate::validate_vector(query, "query")?;
        }
        if query.is_none() && text.map(str::is_empty).unwrap_or(true) {
            return Err(NBaseError::validation(
                "Provide a query vector or non-empty text",
            ));
        }
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut body = options_map(&options)?;
        if let Some(query) = query {
            body.insert("query".to_string(), vector_value(query));
        }
        if let Some(text) = text {
            body.insert("text".to_string(), Value::from(text));
        }
        body.insert("k".to_string(), Value::from(k));
        self.request_json("POST", "/api/search/hybrid", Some(&Value::Object(body)))
    }

    /// Hybrid search for up to 1,000 query objects.
    pub fn search_hybrid_batch(
        &self,
        queries: &[HybridQuery],
        k: u32,
        options: SearchOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(queries, "search_hybrid_batch", 1_000)?;
        validate::validate_k(k)?;
        validate_search_options(&options)?;
        let mut encoded = Vec::with_capacity(queries.len());
        for (index, query) in queries.iter().enumerate() {
            if let Some(vector) = &query.query {
                validate::validate_vector(vector, &format!("queries[{index}].query"))?;
            }
            if query.query.is_none() && query.text.as_deref().map(str::is_empty).unwrap_or(true) {
                return Err(NBaseError::validation(format!(
                    "queries[{index}] needs a vector or non-empty text"
                )));
            }
            let mut item = Map::new();
            if let Some(vector) = &query.query {
                item.insert("query".to_string(), vector_value(vector));
            }
            if let Some(text) = &query.text {
                item.insert("text".to_string(), Value::from(text.as_str()));
            }
            encoded.push(Value::Object(item));
        }
        let mut body = options_map(&options)?;
        body.insert("queries".to_string(), Value::Array(encoded));
        body.insert("k".to_string(), Value::from(k));
        self.request_json(
            "POST",
            "/api/search/hybrid/batch",
            Some(&Value::Object(body)),
        )
    }

    /// Graph relationship search.
    pub fn search_relationships(&self, options: SearchOptions) -> Result<Value, NBaseError> {
        validate_search_options(&options)?;
        self.request_json(
            "POST",
            "/api/search/relationships",
            Some(&Value::Object(options_map(&options)?)),
        )
    }

    /// Community search.
    pub fn search_communities(&self, options: SearchOptions) -> Result<Value, NBaseError> {
        validate_search_options(&options)?;
        self.request_json(
            "POST",
            "/api/search/communities",
            Some(&Value::Object(options_map(&options)?)),
        )
    }

    /// Compute distances from one query vector to many candidates.
    pub fn distance(
        &self,
        query: &[f32],
        vectors: &[Vec<f32>],
        metric: Option<&str>,
    ) -> Result<Value, NBaseError> {
        validate::validate_vector(query, "query")?;
        if vectors.len() > 10_000 {
            return Err(NBaseError::validation(
                "distance accepts at most 10,000 vectors",
            ));
        }
        for (index, vector) in vectors.iter().enumerate() {
            validate::validate_vector(vector, &format!("vectors[{index}]"))?;
            if vector.len() != query.len() {
                return Err(NBaseError::validation(format!(
                    "vectors[{index}] must match query dimension {}",
                    query.len()
                )));
            }
        }
        validate::validate_metric(metric)?;
        let mut body = Map::new();
        body.insert("query".to_string(), vector_value(query));
        body.insert("vectors".to_string(), vectors_value(vectors));
        if let Some(metric) = metric {
            body.insert("metric".to_string(), Value::from(metric));
        }
        self.request_json("POST", "/api/distance", Some(&Value::Object(body)))
    }

    /// Rerank existing candidates.
    pub fn rerank(
        &self,
        candidates: &[RerankCandidate],
        options: RerankOptions,
    ) -> Result<Value, NBaseError> {
        if candidates.len() > 10_000 {
            return Err(NBaseError::validation(
                "rerank accepts at most 10,000 candidates",
            ));
        }
        validate::validate_rerank_options(
            options.method.as_deref(),
            options.lambda,
            options.k,
            options.weights.as_ref(),
        )?;
        let encoded = candidates
            .iter()
            .enumerate()
            .map(|(index, candidate)| {
                validate::validate_max_distance(
                    candidate.distance,
                    &format!("candidates[{index}].distance"),
                )?;
                Ok(serde_json::json!({
                    "id": candidate.id,
                    "distance": candidate.distance,
                }))
            })
            .collect::<Result<Vec<_>, NBaseError>>()?;
        let mut body = options_map(&options)?;
        body.insert("candidates".to_string(), Value::Array(encoded));
        self.request_json("POST", "/api/rerank", Some(&Value::Object(body)))
    }

    // -- administration ----------------------------------------------------

    /// Persist the database to disk.
    pub fn save(&self) -> Result<Value, NBaseError> {
        self.request_json("POST", "/api/admin/save", Some(&serde_json::json!({})))
    }

    /// Flush a write-ahead checkpoint.
    pub fn checkpoint(&self) -> Result<Value, NBaseError> {
        self.request_json(
            "POST",
            "/api/admin/checkpoint",
            Some(&serde_json::json!({})),
        )
    }

    /// Compact the database.
    pub fn compact(&self) -> Result<Value, NBaseError> {
        self.request_json("POST", "/api/admin/compact", Some(&serde_json::json!({})))
    }

    /// Rebuild indexes.
    pub fn rebuild(&self) -> Result<Value, NBaseError> {
        self.request_json("POST", "/api/admin/rebuild", Some(&serde_json::json!({})))
    }

    /// Configure the query cache. `max_entries` must fit `u32`.
    pub fn configure_cache(
        &self,
        max_entries: Option<u32>,
        clear: bool,
    ) -> Result<Value, NBaseError> {
        let mut body = Map::new();
        body.insert("clear".to_string(), Value::from(clear));
        if let Some(max_entries) = max_entries {
            body.insert("max_entries".to_string(), Value::from(max_entries));
        }
        self.request_json("POST", "/api/admin/cache", Some(&Value::Object(body)))
    }

    /// Set the cache capacity.
    pub fn set_cache_capacity(&self, max_entries: u32) -> Result<Value, NBaseError> {
        self.configure_cache(Some(max_entries), false)
    }

    /// Clear the query cache.
    pub fn clear_cache(&self) -> Result<Value, NBaseError> {
        self.configure_cache(None, true)
    }

    // -- metadata ----------------------------------------------------------

    /// Set or merge metadata for one vector.
    pub fn set_metadata(
        &self,
        id: u64,
        metadata: &Metadata,
        update: bool,
    ) -> Result<Value, NBaseError> {
        validate::validate_metadata(metadata, "metadata")?;
        let body = serde_json::json!({
            "items": [{ "id": id, "metadata": metadata }],
        });
        self.request_json(
            if update { "PATCH" } else { "POST" },
            "/api/vectors/metadata",
            Some(&body),
        )
    }

    /// Set or merge metadata for up to 100,000 vectors.
    pub fn set_metadata_many(
        &self,
        items: &[MetadataItem],
        update: bool,
    ) -> Result<Value, NBaseError> {
        validate::validate_batch(items, "set_metadata_many", 100_000)?;
        let encoded = items
            .iter()
            .enumerate()
            .map(|(index, item)| {
                validate::validate_metadata(
                    &item.metadata,
                    &format!("items[{index}].metadata"),
                )?;
                Ok(serde_json::json!({ "id": item.id, "metadata": item.metadata }))
            })
            .collect::<Result<Vec<_>, NBaseError>>()?;
        let body = serde_json::json!({ "items": encoded });
        self.request_json(
            if update { "PATCH" } else { "POST" },
            "/api/vectors/metadata",
            Some(&body),
        )
    }

    /// Fetch metadata for up to 100,000 IDs.
    pub fn get_metadata_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "get_metadata_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json(
            "POST",
            "/api/vectors/metadata/get",
            Some(&serde_json::json!({ "ids": ids })),
        )
    }

    /// Delete metadata for up to 100,000 IDs.
    pub fn delete_metadata_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "delete_metadata_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json(
            "POST",
            "/api/vectors/metadata/delete",
            Some(&serde_json::json!({ "ids": ids })),
        )
    }

    /// Fetch metadata for one vector.
    pub fn get_metadata(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("GET", &format!("/api/vectors/{id}/metadata"), None)
    }

    /// Delete metadata for one vector.
    pub fn delete_metadata(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("DELETE", &format!("/api/vectors/{id}/metadata"), None)
    }

    // -- text --------------------------------------------------------------

    /// Fetch searchable text for one vector.
    pub fn get_text(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("GET", &format!("/api/vectors/{id}/text"), None)
    }

    /// Set searchable text for one vector.
    pub fn set_text(&self, id: u64, text: &str) -> Result<Value, NBaseError> {
        let body = serde_json::json!({
            "items": [{ "id": id, "text": text }],
        });
        self.request_json("POST", "/api/vectors/text", Some(&body))
    }

    /// Delete searchable text for one vector.
    pub fn delete_text(&self, id: u64) -> Result<Value, NBaseError> {
        self.request_json("DELETE", &format!("/api/vectors/{id}/text"), None)
    }

    /// Set searchable text for up to 100,000 vectors.
    pub fn set_text_many(&self, items: &[TextItem]) -> Result<Value, NBaseError> {
        validate::validate_batch(items, "set_text_many", 100_000)?;
        let encoded: Vec<Value> = items
            .iter()
            .map(|item| serde_json::json!({ "id": item.id, "text": item.text }))
            .collect();
        self.request_json(
            "POST",
            "/api/vectors/text",
            Some(&serde_json::json!({ "items": encoded })),
        )
    }

    /// Fetch searchable text for up to 100,000 IDs.
    pub fn get_text_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "get_text_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json(
            "POST",
            "/api/vectors/text/get",
            Some(&serde_json::json!({ "ids": ids })),
        )
    }

    /// Delete searchable text for up to 100,000 IDs.
    pub fn delete_text_many(&self, ids: &[u64]) -> Result<Value, NBaseError> {
        if ids.len() > 100_000 {
            return Err(NBaseError::validation(
                "delete_text_many accepts at most 100,000 IDs",
            ));
        }
        self.request_json(
            "POST",
            "/api/vectors/text/delete",
            Some(&serde_json::json!({ "ids": ids })),
        )
    }

    // -- NDJSON ------------------------------------------------------------

    /// Export raw NDJSON.
    pub fn export_ndjson(&self, options: ExportOptions) -> Result<String, NBaseError> {
        if let Some(filters) = &options.filters {
            validate::validate_filter(filters, "filters", true)?;
        }
        if let Some(ids) = &options.ids {
            if ids.len() > 100_000 {
                return Err(NBaseError::validation(
                    "export_ndjson accepts at most 100,000 IDs",
                ));
            }
        }
        let mut body = Map::new();
        body.insert(
            "includeVectors".to_string(),
            Value::from(options.include_vectors),
        );
        body.insert(
            "includeMetadata".to_string(),
            Value::from(options.include_metadata),
        );
        body.insert("includeText".to_string(), Value::from(options.include_text));
        if let Some(ids) = options.ids {
            body.insert("ids".to_string(), serde_json::json!(ids));
        }
        if let Some(filters) = options.filters {
            body.insert("filters".to_string(), filters);
        }
        self.request_text("POST", "/api/vectors/export", Some(&Value::Object(body)))
    }

    /// Export and decode NDJSON into JSON records.
    pub fn export_vectors(&self, options: ExportOptions) -> Result<Vec<Value>, NBaseError> {
        let raw = self.export_ndjson(options)?;
        raw.lines()
            .filter(|line| !line.is_empty())
            .map(|line| {
                serde_json::from_str(line).map_err(|error| {
                    NBaseError::transport("Server returned invalid NDJSON", error)
                })
            })
            .collect()
    }

    /// Import raw NDJSON and verify that every record was applied.
    pub fn import_ndjson(
        &self,
        ndjson: &str,
        options: ImportOptions,
    ) -> Result<Value, NBaseError> {
        validate::validate_threads(options.threads)?;
        let count = ndjson
            .lines()
            .filter(|line| !line.trim().is_empty())
            .count();
        if count > 10_000 {
            return Err(NBaseError::validation(
                "import_ndjson accepts at most 10,000 records per request",
            ));
        }
        let mut path = String::from("/api/vectors/import");
        let mut query = Vec::new();
        if options.upsert {
            query.push("upsert=true".to_string());
        }
        if let Some(threads) = options.threads {
            query.push(format!("threads={threads}"));
        }
        if !query.is_empty() {
            path.push('?');
            path.push_str(&query.join("&"));
        }
        let result = self.request_ndjson(&path, ndjson)?;
        let imported = result.get("imported").and_then(Value::as_u64);
        if result.get("success").and_then(Value::as_bool) != Some(true)
            || imported != Some(count as u64)
        {
            return Err(NBaseError::http(
                format!(
                    "Server imported {} of {count} NDJSON records",
                    imported.unwrap_or(0)
                ),
                200,
                Some(result),
            ));
        }
        Ok(result)
    }

    /// Validate and import up to 10,000 vector records.
    pub fn import_vectors(
        &self,
        records: &[VectorRecord],
        options: ImportOptions,
    ) -> Result<Value, NBaseError> {
        if records.len() > 10_000 {
            return Err(NBaseError::validation(
                "import_vectors accepts at most 10,000 records per request",
            ));
        }
        let mut dimension = None;
        let mut lines = Vec::with_capacity(records.len());
        for (index, record) in records.iter().enumerate() {
            validate::validate_vector(&record.vector, &format!("record {index} vector"))?;
            if let Some(expected) = dimension {
                if record.vector.len() != expected {
                    return Err(NBaseError::validation(format!(
                        "record {index} has a different vector dimension"
                    )));
                }
            } else {
                dimension = Some(record.vector.len());
            }
            if let Some(metadata) = &record.metadata {
                validate::validate_metadata(metadata, &format!("record {index} metadata"))?;
            }
            let mut line = Map::new();
            line.insert("id".to_string(), Value::from(record.id));
            line.insert("vector".to_string(), vector_value(&record.vector));
            insert_optional_fields(&mut line, record.metadata.as_ref(), record.text.as_deref())?;
            lines.push(
                serde_json::to_string(&Value::Object(line)).map_err(|error| {
                    NBaseError::validation(format!(
                        "could not encode record {index}: {error}"
                    ))
                })?,
            );
        }
        self.import_ndjson(&lines.join("\n"), options)
    }
}

fn read_body(response: ureq::Response) -> Result<Vec<u8>, NBaseError> {
    let mut body = Vec::new();
    response
        .into_reader()
        .read_to_end(&mut body)
        .map_err(|error| NBaseError::transport(error.to_string(), error))?;
    Ok(body)
}

fn status_error(status: u16, response: ureq::Response) -> NBaseError {
    let body = read_body(response).unwrap_or_default();
    let payload = parse_error_payload(&body);
    let message = payload
        .as_ref()
        .and_then(|payload| payload.get("error").or_else(|| payload.get("message")))
        .and_then(Value::as_str)
        .map(ToOwned::to_owned)
        .unwrap_or_else(|| format!("HTTP {status}"));
    NBaseError::http(message, status, payload)
}

fn parse_json(body: &[u8]) -> Result<Value, NBaseError> {
    if body.is_empty() {
        return Ok(Value::Null);
    }
    serde_json::from_slice(body)
        .map_err(|error| NBaseError::transport("Server returned invalid JSON", error))
}

fn parse_error_payload(body: &[u8]) -> Option<Value> {
    if body.is_empty() {
        return None;
    }
    match serde_json::from_slice(body) {
        Ok(value) => Some(value),
        Err(_) => Some(serde_json::json!({
            "error": String::from_utf8_lossy(body),
        })),
    }
}

fn options_map<T: Serialize>(options: &T) -> Result<Map<String, Value>, NBaseError> {
    match serde_json::to_value(options)
        .map_err(|error| NBaseError::validation(format!("could not encode options: {error}")))?
    {
        Value::Object(map) => Ok(map),
        _ => Ok(Map::new()),
    }
}

fn vector_value(vector: &[f32]) -> Value {
    Value::Array(vector.iter().map(|value| Value::from(*value)).collect())
}

fn vectors_value(vectors: &[Vec<f32>]) -> Value {
    Value::Array(vectors.iter().map(|vector| vector_value(vector)).collect())
}

fn insert_add_fields(body: &mut Map<String, Value>, options: AddOptions) -> Result<(), NBaseError> {
    insert_optional_fields(body, options.metadata.as_ref(), options.text.as_deref())
}

fn insert_optional_fields(
    body: &mut Map<String, Value>,
    metadata: Option<&Metadata>,
    text: Option<&str>,
) -> Result<(), NBaseError> {
    if let Some(metadata) = metadata {
        validate::validate_metadata(metadata, "metadata")?;
        body.insert("metadata".to_string(), Value::Object(metadata.clone()));
    }
    if let Some(text) = text {
        body.insert("text".to_string(), Value::from(text));
    }
    Ok(())
}

fn patch_value(patch: &Patch) -> Result<Value, NBaseError> {
    let unset_metadata = matches!(&patch.metadata, PatchValue::Unset);
    let unset_text = matches!(&patch.text, PatchValue::Unset);
    if patch.vector.is_none() && unset_metadata && unset_text {
        return Err(NBaseError::validation(
            "Provide at least one of vector, metadata, or text to patch",
        ));
    }
    let mut item = Map::new();
    item.insert("id".to_string(), Value::from(patch.id));
    if let Some(vector) = &patch.vector {
        validate::validate_vector(vector, "vector")?;
        item.insert("vector".to_string(), vector_value(vector));
    }
    match &patch.metadata {
        PatchValue::Unset => {}
        PatchValue::Null => {
            item.insert("metadata".to_string(), Value::Null);
        }
        PatchValue::Value(metadata) => {
            validate::validate_metadata(metadata, "metadata")?;
            item.insert("metadata".to_string(), Value::Object(metadata.clone()));
        }
    }
    match &patch.text {
        PatchValue::Unset => {}
        PatchValue::Null => {
            item.insert("text".to_string(), Value::Null);
        }
        PatchValue::Value(text) => {
            item.insert("text".to_string(), Value::from(text.as_str()));
        }
    }
    if let Some(replace_metadata) = patch.replace_metadata {
        if replace_metadata && unset_metadata {
            return Err(NBaseError::validation(
                "replace_metadata requires a metadata value",
            ));
        }
        item.insert(
            "replaceMetadata".to_string(),
            Value::from(replace_metadata),
        );
    }
    Ok(Value::Object(item))
}

fn validate_collection_name(name: &str) -> Result<(), NBaseError> {
    if name.is_empty()
        || name.len() > 64
        || !name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-')
    {
        return Err(NBaseError::validation(
            "Collection name must match [A-Za-z0-9_-]{1,64}",
        ));
    }
    Ok(())
}

fn validate_metric(metric: &str) -> Result<(), NBaseError> {
    match metric {
        "euclidean" | "squared_euclidean" | "cosine" | "inner_product" | "dot" | "manhattan"
        | "chebyshev" | "hamming" => Ok(()),
        _ => Err(NBaseError::validation(format!("Unsupported metric: {metric}"))),
    }
}

fn validate_search_options(options: &SearchOptions) -> Result<(), NBaseError> {
    if let Some(filters) = &options.filters {
        validate::validate_filter(filters, "filters", true)?;
    }
    if let Some(max_distance) = options.max_distance {
        validate::validate_max_distance(max_distance, "maxDistance")?;
    }
    if let Some(lambda) = options.rerank_lambda {
        if !lambda.is_finite() || !(0.0..=1.0).contains(&lambda) {
            return Err(NBaseError::validation(
                "rerankLambda must be a finite number in [0, 1]",
            ));
        }
    }
    validate::validate_threads(options.threads)
}

fn encode_uri_component(input: &str) -> String {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    let mut out = String::with_capacity(input.len());
    for &b in input.as_bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push('%');
            out.push(HEX[(b >> 4) as usize] as char);
            out.push(HEX[(b & 0x0f) as usize] as char);
        }
    }
    out
}
