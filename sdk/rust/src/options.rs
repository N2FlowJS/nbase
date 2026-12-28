use serde::Serialize;
use serde_json::{Map, Value};

use crate::Metadata;

/// Metadata, text, and other fields stored with a new vector.
#[derive(Debug, Clone, Default)]
pub struct AddOptions {
    pub metadata: Option<Metadata>,
    pub text: Option<String>,
}

/// Options for [`crate::NBaseClient::get`].
#[derive(Debug, Clone)]
pub struct GetOptions {
    pub include_vector: bool,
    pub include_metadata: bool,
    pub include_text: bool,
}

impl Default for GetOptions {
    fn default() -> Self {
        Self {
            include_vector: true,
            include_metadata: true,
            include_text: false,
        }
    }
}

/// Options for [`crate::NBaseClient::get_many`].
#[derive(Debug, Clone)]
pub struct GetManyOptions {
    pub include_vectors: bool,
    pub include_metadata: bool,
    pub include_text: bool,
}

impl Default for GetManyOptions {
    fn default() -> Self {
        Self {
            include_vectors: true,
            include_metadata: true,
            include_text: false,
        }
    }
}

/// Options for [`crate::NBaseClient::add_many`].
#[derive(Debug, Clone, Default)]
pub struct AddManyOptions {
    /// Replace vectors that already exist instead of failing on duplicates.
    pub upsert: bool,
    /// Worker threads, `0..=64`. `None` uses the server default.
    pub threads: Option<u32>,
}

/// A vector supplied to [`crate::NBaseClient::add_many`].
#[derive(Debug, Clone)]
pub struct VectorRecord {
    pub id: u64,
    pub vector: Vec<f32>,
    pub metadata: Option<Metadata>,
    pub text: Option<String>,
}

impl VectorRecord {
    /// Create a record with an ID and vector.
    pub fn new(id: u64, vector: impl Into<Vec<f32>>) -> Self {
        Self {
            id,
            vector: vector.into(),
            metadata: None,
            text: None,
        }
    }

    /// Attach scalar metadata.
    pub fn metadata(mut self, metadata: Metadata) -> Self {
        self.metadata = Some(metadata);
        self
    }

    /// Attach searchable text.
    pub fn text(mut self, text: impl Into<String>) -> Self {
        self.text = Some(text.into());
        self
    }
}

/// A field in a patch request: leave it untouched, clear it, or set a value.
#[derive(Debug, Clone, PartialEq)]
pub enum PatchValue<T> {
    /// Leave the stored value unchanged.
    Unset,
    /// Clear the stored value.
    Null,
    /// Replace the stored value.
    Value(T),
}

impl<T> Default for PatchValue<T> {
    fn default() -> Self {
        Self::Unset
    }
}

/// A partial update for a single vector.
#[derive(Debug, Clone, Default)]
pub struct Patch {
    pub id: u64,
    pub vector: Option<Vec<f32>>,
    pub metadata: PatchValue<Metadata>,
    pub text: PatchValue<String>,
    pub replace_metadata: Option<bool>,
}

impl Patch {
    /// Start a patch for `id`.
    pub fn new(id: u64) -> Self {
        Self {
            id,
            ..Default::default()
        }
    }

    /// Replace the vector.
    pub fn vector(mut self, vector: impl Into<Vec<f32>>) -> Self {
        self.vector = Some(vector.into());
        self
    }

    /// Merge metadata into the stored object, or replace it when
    /// [`replace_metadata`](Self::replace_metadata) is enabled.
    pub fn metadata(mut self, metadata: Metadata) -> Self {
        self.metadata = PatchValue::Value(metadata);
        self
    }

    /// Clear the stored metadata.
    pub fn clear_metadata(mut self) -> Self {
        self.metadata = PatchValue::Null;
        self
    }

    /// Replace the searchable text.
    pub fn text(mut self, text: impl Into<String>) -> Self {
        self.text = PatchValue::Value(text.into());
        self
    }

    /// Clear the searchable text.
    pub fn clear_text(mut self) -> Self {
        self.text = PatchValue::Null;
        self
    }

    /// Replace the complete metadata object instead of merging it.
    pub fn replace_metadata(mut self, replace: bool) -> Self {
        self.replace_metadata = Some(replace);
        self
    }
}

/// Options forwarded with search requests.
///
/// Only fields that are set are serialized. Use [`extra`](Self::extra) for
/// server options that do not have a dedicated field.
#[derive(Debug, Clone, Default, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SearchOptions {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub filters: Option<Value>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub metric: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub mode: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub ef_search: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub max_distance: Option<f32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub skip_cache: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_metadata: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_vectors: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_text: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub alpha: Option<f32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rrf_k: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rerank: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub reranking_method: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rerank_lambda: Option<f32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub rerank_weights: Option<Map<String, Value>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub threads: Option<u32>,
    #[serde(flatten)]
    pub extra: Map<String, Value>,
}

impl SearchOptions {
    /// Filter by metadata during the search.
    pub fn filters(mut self, filters: Value) -> Self {
        self.filters = Some(filters);
        self
    }

    /// Distance metric such as `cosine` or `euclidean`.
    pub fn metric(mut self, metric: impl Into<String>) -> Self {
        self.metric = Some(metric.into());
        self
    }

    /// Search mode: `auto`, `exact`, or `hnsw`.
    pub fn mode(mut self, mode: impl Into<String>) -> Self {
        self.mode = Some(mode.into());
        self
    }

    /// HNSW search breadth.
    pub fn ef_search(mut self, ef_search: u32) -> Self {
        self.ef_search = Some(ef_search);
        self
    }

    /// Maximum distance for radius searches.
    pub fn max_distance(mut self, max_distance: f32) -> Self {
        self.max_distance = Some(max_distance);
        self
    }

    /// Bypass the query cache.
    pub fn skip_cache(mut self, skip: bool) -> Self {
        self.skip_cache = Some(skip);
        self
    }

    /// Include metadata in each result.
    pub fn include_metadata(mut self, include: bool) -> Self {
        self.include_metadata = Some(include);
        self
    }

    /// Include vectors in each result.
    pub fn include_vectors(mut self, include: bool) -> Self {
        self.include_vectors = Some(include);
        self
    }

    /// Include searchable text in each result.
    pub fn include_text(mut self, include: bool) -> Self {
        self.include_text = Some(include);
        self
    }

    /// Vector weight for hybrid search.
    pub fn alpha(mut self, alpha: f32) -> Self {
        self.alpha = Some(alpha);
        self
    }

    /// Reciprocal-rank-fusion constant for hybrid search.
    pub fn rrf_k(mut self, rrf_k: u32) -> Self {
        self.rrf_k = Some(rrf_k);
        self
    }

    /// Enable reranking for vector search.
    pub fn rerank(mut self, rerank: bool) -> Self {
        self.rerank = Some(rerank);
        self
    }

    /// Reranking method: `standard`, `diversity`, or `weighted`.
    pub fn reranking_method(mut self, method: impl Into<String>) -> Self {
        self.reranking_method = Some(method.into());
        self
    }

    /// MMR balance for diversity reranking.
    pub fn rerank_lambda(mut self, lambda: f32) -> Self {
        self.rerank_lambda = Some(lambda);
        self
    }

    /// Metadata weights for weighted reranking.
    pub fn rerank_weights(mut self, weights: Map<String, Value>) -> Self {
        self.rerank_weights = Some(weights);
        self
    }

    /// Worker threads for batch requests.
    pub fn threads(mut self, threads: u32) -> Self {
        self.threads = Some(threads);
        self
    }

    /// Set a server option without a dedicated field.
    pub fn extra(mut self, key: impl Into<String>, value: Value) -> Self {
        self.extra.insert(key.into(), value);
        self
    }
}

/// Options for metadata scans.
#[derive(Debug, Clone)]
pub struct MetadataSearchOptions {
    pub offset: u64,
    pub limit: u32,
    pub include_vectors: bool,
    pub include_metadata: bool,
    pub include_text: bool,
}

impl Default for MetadataSearchOptions {
    fn default() -> Self {
        Self {
            offset: 0,
            limit: 100,
            include_vectors: false,
            include_metadata: true,
            include_text: false,
        }
    }
}

/// One query in a hybrid batch.
#[derive(Debug, Clone, Default)]
pub struct HybridQuery {
    pub query: Option<Vec<f32>>,
    pub text: Option<String>,
}

impl HybridQuery {
    /// A text-only hybrid query.
    pub fn text(text: impl Into<String>) -> Self {
        Self {
            query: None,
            text: Some(text.into()),
        }
    }

    /// A vector-only hybrid query.
    pub fn vector(vector: impl Into<Vec<f32>>) -> Self {
        Self {
            query: Some(vector.into()),
            text: None,
        }
    }

    /// A hybrid query combining a vector and text.
    pub fn combined(vector: impl Into<Vec<f32>>, text: impl Into<String>) -> Self {
        Self {
            query: Some(vector.into()),
            text: Some(text.into()),
        }
    }
}

/// A candidate passed to [`crate::NBaseClient::rerank`].
#[derive(Debug, Clone)]
pub struct RerankCandidate {
    pub id: u64,
    pub distance: f32,
}

impl RerankCandidate {
    /// Create a candidate from an ID and its current distance.
    pub fn new(id: u64, distance: f32) -> Self {
        Self { id, distance }
    }
}

/// Options for [`crate::NBaseClient::rerank`].
#[derive(Debug, Clone, Default, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct RerankOptions {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub method: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub lambda: Option<f32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub weights: Option<Map<String, Value>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub k: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_metadata: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_vectors: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub include_text: Option<bool>,
    #[serde(flatten)]
    pub extra: Map<String, Value>,
}

impl RerankOptions {
    /// Reranking method: `standard`, `diversity`, or `weighted`.
    pub fn method(mut self, method: impl Into<String>) -> Self {
        self.method = Some(method.into());
        self
    }

    /// MMR balance for diversity reranking.
    pub fn lambda(mut self, lambda: f32) -> Self {
        self.lambda = Some(lambda);
        self
    }

    /// Metadata weights for weighted reranking.
    pub fn weights(mut self, weights: Map<String, Value>) -> Self {
        self.weights = Some(weights);
        self
    }

    /// Number of candidates to return.
    pub fn k(mut self, k: u32) -> Self {
        self.k = Some(k);
        self
    }

    /// Set a server option without a dedicated field.
    pub fn extra(mut self, key: impl Into<String>, value: Value) -> Self {
        self.extra.insert(key.into(), value);
        self
    }
}

/// Options for NDJSON export.
#[derive(Debug, Clone)]
pub struct ExportOptions {
    pub ids: Option<Vec<u64>>,
    pub filters: Option<Value>,
    pub include_vectors: bool,
    pub include_metadata: bool,
    pub include_text: bool,
}

impl Default for ExportOptions {
    fn default() -> Self {
        Self {
            ids: None,
            filters: None,
            include_vectors: true,
            include_metadata: true,
            include_text: true,
        }
    }
}

/// Options for NDJSON import.
#[derive(Debug, Clone, Default)]
pub struct ImportOptions {
    pub upsert: bool,
    pub threads: Option<u32>,
}

/// A metadata update item.
#[derive(Debug, Clone)]
pub struct MetadataItem {
    pub id: u64,
    pub metadata: Metadata,
}

impl MetadataItem {
    /// Create a metadata update for `id`.
    pub fn new(id: u64, metadata: Metadata) -> Self {
        Self { id, metadata }
    }
}

/// A searchable-text update item.
#[derive(Debug, Clone)]
pub struct TextItem {
    pub id: u64,
    pub text: String,
}

impl TextItem {
    /// Create a text update for `id`.
    pub fn new(id: u64, text: impl Into<String>) -> Self {
        Self {
            id,
            text: text.into(),
        }
    }
}

/// Conditional compare-and-swap check on an existing row field for [`crate::NBaseClient::upsert_row`].
#[derive(Debug, Clone, PartialEq)]
pub struct RowIfMatch {
    pub key: String,
    pub value: Value,
}

impl RowIfMatch {
    /// Create an `if_match` precondition checking `key == value`.
    pub fn new(key: impl Into<String>, value: impl Into<Value>) -> Self {
        Self {
            key: key.into(),
            value: value.into(),
        }
    }
}

/// Options for [`crate::NBaseClient::upsert_row`].
#[derive(Debug, Clone, Default)]
pub struct UpsertRowOptions {
    pub ttl_sec: Option<i64>,
    pub if_absent: Option<bool>,
    pub if_match: Option<RowIfMatch>,
    pub atomic_inc: Option<Metadata>,
    pub replace_all: Option<bool>,
}

impl UpsertRowOptions {
    /// Set row TTL in seconds (`0` removes expiration, `-1` preserves existing TTL on updates).
    pub fn ttl_sec(mut self, ttl_sec: i64) -> Self {
        self.ttl_sec = Some(ttl_sec);
        self
    }

    /// Only insert when the primary key does not already exist.
    pub fn if_absent(mut self, if_absent: bool) -> Self {
        self.if_absent = Some(if_absent);
        self
    }

    /// Only apply the update when field `key` currently equals `value`.
    pub fn if_match(mut self, cond: RowIfMatch) -> Self {
        self.if_match = Some(cond);
        self
    }

    /// Atomically increment numeric fields by signed deltas.
    pub fn atomic_inc(mut self, atomic_inc: Metadata) -> Self {
        self.atomic_inc = Some(atomic_inc);
        self
    }

    /// Replace all existing fields instead of merging on update.
    pub fn replace_all(mut self, replace_all: bool) -> Self {
        self.replace_all = Some(replace_all);
        self
    }
}

/// Options for [`crate::NBaseClient::list_rows`].
#[derive(Debug, Clone, Default)]
pub struct ListRowsOptions {
    pub limit: Option<u32>,
    pub offset: Option<u32>,
    pub sort_by: Option<String>,
    pub sort_desc: Option<bool>,
}

impl ListRowsOptions {
    /// Maximum rows to return (`0..=1000`).
    pub fn limit(mut self, limit: u32) -> Self {
        self.limit = Some(limit);
        self
    }

    /// Pagination offset.
    pub fn offset(mut self, offset: u32) -> Self {
        self.offset = Some(offset);
        self
    }

    /// Field name to sort by.
    pub fn sort_by(mut self, sort_by: impl Into<String>) -> Self {
        self.sort_by = Some(sort_by.into());
        self
    }

    /// Sort descending when `true`.
    pub fn sort_desc(mut self, sort_desc: bool) -> Self {
        self.sort_desc = Some(sort_desc);
        self
    }
}

/// Options for [`crate::NBaseClient::query_rows`].
#[derive(Debug, Clone, Default)]
pub struct QueryRowsOptions {
    pub filter: Option<Value>,
    pub sort_by: Option<String>,
    pub sort_desc: Option<bool>,
    pub limit: Option<u32>,
    pub offset: Option<u32>,
}

impl QueryRowsOptions {
    /// Metadata filter object or condition array.
    pub fn filter(mut self, filter: Value) -> Self {
        self.filter = Some(filter);
        self
    }

    /// Field name to sort by.
    pub fn sort_by(mut self, sort_by: impl Into<String>) -> Self {
        self.sort_by = Some(sort_by.into());
        self
    }

    /// Sort descending when `true`.
    pub fn sort_desc(mut self, sort_desc: bool) -> Self {
        self.sort_desc = Some(sort_desc);
        self
    }

    /// Maximum rows to return (`0..=1000`).
    pub fn limit(mut self, limit: u32) -> Self {
        self.limit = Some(limit);
        self
    }

    /// Pagination offset.
    pub fn offset(mut self, offset: u32) -> Self {
        self.offset = Some(offset);
        self
    }
}
