use std::error::Error;
use std::fmt;

use serde_json::Value;

/// An HTTP, transport, or local validation error raised by the client.
///
/// Validation failures have no [`status`](Self::status). HTTP failures expose the
/// response status and parsed payload; transport failures expose the underlying
/// error through [`Error::source`].
#[derive(Debug)]
pub struct NBaseError {
    message: String,
    status: Option<u16>,
    payload: Option<Value>,
    source: Option<Box<dyn Error + Send + Sync>>,
}

impl NBaseError {
    pub(crate) fn validation(message: impl Into<String>) -> Self {
        Self {
            message: message.into(),
            status: None,
            payload: None,
            source: None,
        }
    }

    pub(crate) fn http(message: impl Into<String>, status: u16, payload: Option<Value>) -> Self {
        Self {
            message: message.into(),
            status: Some(status),
            payload,
            source: None,
        }
    }

    pub(crate) fn transport(
        message: impl Into<String>,
        source: impl Error + Send + Sync + 'static,
    ) -> Self {
        Self {
            message: message.into(),
            status: None,
            payload: None,
            source: Some(Box::new(source)),
        }
    }

    /// Human-readable error message.
    pub fn message(&self) -> &str {
        &self.message
    }

    /// HTTP status code for server errors.
    pub fn status(&self) -> Option<u16> {
        self.status
    }

    /// Parsed JSON payload returned by the server, when available.
    pub fn payload(&self) -> Option<&Value> {
        self.payload.as_ref()
    }
}

impl fmt::Display for NBaseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.message)
    }
}

impl Error for NBaseError {
    fn source(&self) -> Option<&(dyn Error + 'static)> {
        self.source
            .as_deref()
            .map(|source| source as &(dyn Error + 'static))
    }
}
