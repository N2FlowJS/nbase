//! Blocking Rust client for an nbase `nbased` server.
//!
//! The client is a thin, typed wrapper over the REST API. Responses are returned
//! as [`serde_json::Value`] so callers can inspect any field without maintaining
//! a local schema.
//!
//! ```no_run
//! use nbase::{NBaseClient, SearchOptions};
//!
//! let db = NBaseClient::new("http://127.0.0.1:1307").with_api_key("secret");
//! db.add(1, &[0.1, 0.2, 0.3], Default::default())?;
//! let hits = db.search(&[0.1, 0.2, 0.3], 5, SearchOptions::default().include_metadata(true))?;
//! println!("{hits}");
//! # Ok::<(), nbase::NBaseError>(())
//! ```
//!
//! Vector IDs use the full unsigned 64-bit range, and metadata integers use the
//! signed 64-bit range. The client validates inputs before sending a request and
//! rejects HTTP redirects so an API key is never forwarded to another host.

mod client;
mod error;
mod options;
mod validate;

pub use client::NBaseClient;
pub use error::NBaseError;
pub use options::{
    AddManyOptions, AddOptions, ExportOptions, GetManyOptions, GetOptions, HybridQuery,
    ImportOptions, ListRowsOptions, MetadataItem, MetadataSearchOptions, Patch, PatchValue,
    QueryRowsOptions, RerankCandidate, RerankOptions, RowIfMatch, SearchOptions, TextItem,
    UpsertRowOptions, VectorRecord,
};
pub use serde_json::{json, Map, Value};

/// Scalar metadata attached to a vector.
pub type Metadata = Map<String, Value>;
