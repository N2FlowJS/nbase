use serde_json::{Map, Value};

use crate::{Metadata, NBaseError};

pub(crate) const VALID_METRICS: &[&str] = &[
    "euclidean",
    "squared_euclidean",
    "cosine",
    "inner_product",
    "dot",
    "manhattan",
    "chebyshev",
    "hamming",
];

const VALID_FILTER_OPS: &[&str] = &[
    "eq", "ne", "gt", "gte", "lt", "lte", "exists", "contains", "prefix", "startsWith",
    "starts_with", "suffix", "endsWith", "ends_with",
];

const STRING_FILTER_OPS: &[&str] = &[
    "contains",
    "prefix",
    "startsWith",
    "starts_with",
    "suffix",
    "endsWith",
    "ends_with",
];

const RESERVED_KEYS: &[&str] = &["__proto__", "constructor", "prototype"];

pub(crate) fn validate_vector(vector: &[f32], path: &str) -> Result<(), NBaseError> {
    if vector.is_empty() {
        return Err(NBaseError::validation(format!(
            "{path} must be a non-empty vector"
        )));
    }
    if vector.iter().any(|value| !value.is_finite()) {
        return Err(NBaseError::validation(format!(
            "{path} must contain finite float32 values"
        )));
    }
    Ok(())
}

pub(crate) fn validate_metadata(metadata: &Metadata, path: &str) -> Result<(), NBaseError> {
    for (key, value) in metadata {
        if key.is_empty() {
            return Err(NBaseError::validation(format!(
                "{path} keys must not be empty"
            )));
        }
        if RESERVED_KEYS.contains(&key.as_str()) {
            return Err(NBaseError::validation(format!(
                "{path}.{key} is a reserved key"
            )));
        }
        validate_metadata_value(value, &format!("{path}.{key}"))?;
    }
    Ok(())
}

fn validate_metadata_value(value: &Value, path: &str) -> Result<(), NBaseError> {
    match value {
        Value::String(_) | Value::Bool(_) => Ok(()),
        Value::Number(number) => {
            if (number.is_i64() || number.is_u64()) && number.as_i64().is_none() {
                Err(NBaseError::validation(format!(
                    "{path} must fit signed 64-bit integers"
                )))
            } else {
                Ok(())
            }
        }
        _ => Err(NBaseError::validation(format!(
            "{path} must be a scalar value"
        ))),
    }
}

pub(crate) fn validate_filter(
    filters: &Value,
    path: &str,
    allow_empty: bool,
) -> Result<(), NBaseError> {
    match filters {
        Value::Object(map) => {
            if !allow_empty && map.is_empty() {
                return Err(NBaseError::validation(format!(
                    "{path} must not be empty"
                )));
            }
            validate_metadata(map, path)
        }
        Value::Array(conditions) => {
            if !allow_empty && conditions.is_empty() {
                return Err(NBaseError::validation(format!(
                    "{path} must not be empty"
                )));
            }
            for (index, condition) in conditions.iter().enumerate() {
                validate_condition(condition, &format!("{path}[{index}]"))?;
            }
            Ok(())
        }
        _ => Err(NBaseError::validation(format!(
            "{path} must be an object or an array of conditions"
        ))),
    }
}

fn validate_condition(condition: &Value, path: &str) -> Result<(), NBaseError> {
    let object = condition.as_object().ok_or_else(|| {
        NBaseError::validation(format!("{path} must be a metadata condition object"))
    })?;
    let key = object
        .get("key")
        .and_then(Value::as_str)
        .filter(|key| !key.is_empty())
        .ok_or_else(|| {
            NBaseError::validation(format!("{path} must include a non-empty string key"))
        })?;
    if RESERVED_KEYS.contains(&key) {
        return Err(NBaseError::validation(format!("{path}.key is reserved")));
    }
    let op = object
        .get("op")
        .and_then(Value::as_str)
        .ok_or_else(|| NBaseError::validation(format!("{path}.op is invalid")))?;
    if !VALID_FILTER_OPS.contains(&op) {
        return Err(NBaseError::validation(format!("{path}.op is invalid")));
    }
    match object.get("value") {
        None if op != "exists" => {
            return Err(NBaseError::validation(format!(
                "{path} must include a value"
            )));
        }
        None => {}
        Some(value) if op == "exists" => {
            if !value.is_boolean() {
                return Err(NBaseError::validation(format!(
                    "{path}.value must be a boolean when op is exists"
                )));
            }
        }
        Some(value) => {
            if STRING_FILTER_OPS.contains(&op) && !value.is_string() {
                return Err(NBaseError::validation(format!(
                    "{path}.value must be a string when op is {op}"
                )));
            }
            let mut single = Map::new();
            single.insert("value".to_string(), value.clone());
            validate_metadata(&single, path)?;
        }
    }
    Ok(())
}

pub(crate) fn validate_k(k: u32) -> Result<(), NBaseError> {
    if !(1..=10_000).contains(&k) {
        return Err(NBaseError::validation(
            "k must be an integer in 1..10000",
        ));
    }
    Ok(())
}

pub(crate) fn validate_max_distance(value: f32, path: &str) -> Result<(), NBaseError> {
    if !value.is_finite() {
        return Err(NBaseError::validation(format!(
            "{path} must be a finite float32 value"
        )));
    }
    Ok(())
}

pub(crate) fn validate_batch<T>(items: &[T], name: &str, maximum: usize) -> Result<(), NBaseError> {
    if items.is_empty() || items.len() > maximum {
        return Err(NBaseError::validation(format!(
            "{name} requires 1 to {maximum} items"
        )));
    }
    Ok(())
}

pub(crate) fn validate_threads(threads: Option<u32>) -> Result<(), NBaseError> {
    if let Some(threads) = threads {
        if threads > 64 {
            return Err(NBaseError::validation(
                "threads must be an integer in 0..64",
            ));
        }
    }
    Ok(())
}

pub(crate) fn validate_metric(metric: Option<&str>) -> Result<(), NBaseError> {
    if let Some(metric) = metric {
        if !VALID_METRICS.contains(&metric) {
            return Err(NBaseError::validation("metric is not supported"));
        }
    }
    Ok(())
}

pub(crate) fn validate_rerank_options(
    method: Option<&str>,
    lambda: Option<f32>,
    k: Option<u32>,
    weights: Option<&Map<String, Value>>,
) -> Result<(), NBaseError> {
    if let Some(method) = method {
        if !["standard", "diversity", "weighted"].contains(&method) {
            return Err(NBaseError::validation(
                "method must be standard, diversity, or weighted",
            ));
        }
    }
    if let Some(lambda) = lambda {
        if !lambda.is_finite() || !(0.0..=1.0).contains(&lambda) {
            return Err(NBaseError::validation(
                "lambda must be a finite number in [0, 1]",
            ));
        }
    }
    if let Some(k) = k {
        validate_k(k)?;
    }
    if let Some(weights) = weights {
        if weights.len() > 1024 {
            return Err(NBaseError::validation(
                "weights must have at most 1,024 entries",
            ));
        }
        for (key, value) in weights {
            let number = value.as_f64().ok_or_else(|| {
                NBaseError::validation(format!(
                    "weights.{key} must be a finite float32 value with a non-empty key"
                ))
            })?;
            if key.is_empty() || !number.is_finite() {
                return Err(NBaseError::validation(format!(
                    "weights.{key} must be a finite float32 value with a non-empty key"
                )));
            }
        }
    }
    Ok(())
}

pub(crate) fn validate_row_pk(pk: &str) -> Result<(), NBaseError> {
    if pk.is_empty() || pk.len() >= 256 || pk.bytes().any(|b| b == 0 || b == b'\r' || b == b'\n') {
        return Err(NBaseError::validation(
            "Row primary key must be 1..=255 bytes without NUL/CR/LF",
        ));
    }
    Ok(())
}

pub(crate) fn validate_row_atomic_inc(atomic_inc: &Metadata) -> Result<(), NBaseError> {
    validate_metadata(atomic_inc, "atomic_inc")?;
    for (key, value) in atomic_inc {
        if !value.is_number() {
            return Err(NBaseError::validation(format!(
                "atomic_inc.{key} must be numeric"
            )));
        }
    }
    Ok(())
}

pub(crate) fn validate_row_if_match(key: &str, value: &Value) -> Result<(), NBaseError> {
    if key.is_empty() {
        return Err(NBaseError::validation("if_match.key must not be empty"));
    }
    let mut single = Map::new();
    single.insert(key.to_string(), value.clone());
    validate_metadata(&single, "if_match")
}

pub(crate) fn validate_row_pagination(
    limit: Option<u32>,
    sort_by: Option<&str>,
) -> Result<(), NBaseError> {
    if let Some(limit) = limit {
        if limit > 1000 {
            return Err(NBaseError::validation(
                "limit must be an integer in 0..=1000",
            ));
        }
    }
    if let Some(sort_by) = sort_by {
        if sort_by.is_empty() || sort_by.len() >= 64 {
            return Err(NBaseError::validation(
                "sort_by must be a non-empty string (< 64 bytes)",
            ));
        }
    }
    Ok(())
}
