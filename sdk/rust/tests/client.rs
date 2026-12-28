use std::collections::HashMap;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::{Arc, Mutex};
use std::thread;

use nbase::{
    json, AddOptions, ExportOptions, GetManyOptions, ImportOptions, ListRowsOptions, Map,
    Metadata, NBaseClient, Patch, QueryRowsOptions, RerankCandidate, RerankOptions, RowIfMatch,
    SearchOptions, UpsertRowOptions, Value, VectorRecord,
};

#[derive(Clone, Debug)]
struct Request {
    method: String,
    path: String,
    headers: HashMap<String, String>,
    body: String,
}

struct Server {
    url: String,
    requests: Arc<Mutex<Vec<Request>>>,
}

fn server<F>(handler: F) -> Server
where
    F: Fn(&Request) -> (u16, String) + Send + 'static,
{
    let listener = TcpListener::bind("127.0.0.1:0").expect("bind test server");
    let url = format!("http://{}", listener.local_addr().expect("local address"));
    let requests = Arc::new(Mutex::new(Vec::new()));
    let captured = Arc::clone(&requests);
    thread::spawn(move || {
        for stream in listener.incoming() {
            let Ok(mut stream) = stream else { continue };
            let request = read_request(&mut stream);
            captured.lock().expect("requests lock").push(request.clone());
            let (status, body) = handler(&request);
            write_response(&mut stream, status, &body);
        }
    });
    Server { url, requests }
}

fn read_request(stream: &mut TcpStream) -> Request {
    let mut reader = BufReader::new(stream);
    let mut request_line = String::new();
    reader.read_line(&mut request_line).expect("request line");
    let mut parts = request_line.split_whitespace();
    let method = parts.next().unwrap_or_default().to_string();
    let path = parts.next().unwrap_or_default().to_string();
    let mut headers = HashMap::new();
    loop {
        let mut line = String::new();
        reader.read_line(&mut line).expect("header line");
        if line == "\r\n" || line.is_empty() {
            break;
        }
        if let Some((key, value)) = line.trim_end().split_once(':') {
            headers.insert(key.trim().to_ascii_lowercase(), value.trim().to_string());
        }
    }
    let length = headers
        .get("content-length")
        .and_then(|value| value.parse::<usize>().ok())
        .unwrap_or(0);
    let mut body = vec![0u8; length];
    reader.read_exact(&mut body).expect("request body");
    Request {
        method,
        path,
        headers,
        body: String::from_utf8(body).expect("utf-8 request body"),
    }
}

fn write_response(stream: &mut TcpStream, status: u16, body: &str) {
    let reason = match status {
        200 => "OK",
        302 => "Found",
        404 => "Not Found",
        _ => "Error",
    };
    let response = format!(
        "HTTP/1.1 {status} {reason}\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
        body.len()
    );
    stream
        .write_all(response.as_bytes())
        .expect("write response");
}

fn body_json(request: &Request) -> Value {
    serde_json::from_str(&request.body).expect("request body is JSON")
}

#[test]
fn validates_inputs_locally() {
    let client = NBaseClient::new("http://127.0.0.1:1");

    assert!(client.search(&[], 5, SearchOptions::default()).is_err());
    assert!(client
        .search(&[f32::NAN], 5, SearchOptions::default())
        .is_err());
    assert!(client.search(&[1.0], 0, SearchOptions::default()).is_err());
    assert!(client
        .search_radius(&[1.0], f32::INFINITY, SearchOptions::default())
        .is_err());

    let mut metadata = Map::new();
    metadata.insert(String::new(), json!(1));
    assert!(client
        .add(
            1,
            &[1.0],
            AddOptions {
                metadata: Some(metadata),
                text: None,
            }
        )
        .is_err());

    let mut reserved = Map::new();
    reserved.insert("__proto__".to_string(), json!(1));
    assert!(client
        .add(
            1,
            &[1.0],
            AddOptions {
                metadata: Some(reserved),
                text: None,
            }
        )
        .is_err());

    let mut too_large = Map::new();
    too_large.insert("big".to_string(), json!(u64::MAX));
    assert!(client
        .add(
            1,
            &[1.0],
            AddOptions {
                metadata: Some(too_large),
                text: None,
            }
        )
        .is_err());

    let bad_filter = SearchOptions::default()
        .filters(json!([{ "key": "tag", "op": "regex", "value": "a" }]));
    assert!(client.search(&[1.0], 5, bad_filter).is_err());
    let bad_prefix = SearchOptions::default()
        .filters(json!([{ "key": "tag", "op": "prefix", "value": 1 }]));
    assert!(client.search(&[1.0], 5, bad_prefix).is_err());

    assert!(client.patch(&Patch::new(1)).is_err());
    assert!(client
        .patch(&Patch::new(1).replace_metadata(true))
        .is_err());
    assert!(client.distance(&[1.0], &[vec![1.0, 2.0]], None).is_err());
    assert!(client
        .distance(&[1.0], &[vec![1.0]], Some("bogus"))
        .is_err());
    assert!(client
        .rerank(
            &[RerankCandidate::new(1, 0.5)],
            RerankOptions::default().method("bad"),
        )
        .is_err());
    assert!(client
        .rerank(
            &[RerankCandidate::new(1, 0.5)],
            RerankOptions::default().lambda(1.5),
        )
        .is_err());
    assert!(client
        .import_vectors(
            &[
                VectorRecord::new(1, vec![1.0, 2.0]),
                VectorRecord::new(2, vec![1.0, 2.0, 3.0]),
            ],
            ImportOptions::default(),
        )
        .is_err());

    assert_eq!(
        NBaseClient::parse_id("18446744073709551615").unwrap(),
        u64::MAX
    );
    assert!(NBaseClient::parse_id("18446744073709551616").is_err());
    assert!(NBaseClient::parse_id("not-a-number").is_err());
    assert!(NBaseClient::parse_id("").is_err());
}

#[test]
fn add_sends_json_metadata_and_api_key() {
    let server = server(|request| {
        assert_eq!(request.method, "POST");
        assert_eq!(request.path, "/api/vectors");
        (
            200,
            r#"{"success":true,"id":7}"#.to_string(),
        )
    });
    let client = NBaseClient::new(&server.url).with_api_key("secret-key");
    let mut metadata = Map::new();
    metadata.insert("kind".to_string(), json!("demo"));

    let response = client
        .add(
            7,
            &[0.25, -1.5],
            AddOptions {
                metadata: Some(metadata),
                text: Some("hello world".to_string()),
            },
        )
        .expect("add succeeds");

    assert_eq!(response["success"], json!(true));
    let requests = server.requests.lock().expect("requests lock");
    assert_eq!(requests.len(), 1);
    let request = &requests[0];
    assert_eq!(
        request.headers.get("authorization").expect("auth header"),
        "Bearer secret-key"
    );
    assert_eq!(
        request.headers.get("content-type").expect("content type"),
        "application/json"
    );
    let body = body_json(request);
    assert_eq!(body["id"], json!(7));
    assert_eq!(body["vector"], json!([0.25, -1.5]));
    assert_eq!(body["metadata"]["kind"], json!("demo"));
    assert_eq!(body["text"], json!("hello world"));
}

#[test]
fn preserves_uint64_ids_and_signed_metadata() {
    let server = server(|request| {
        assert_eq!(request.path, "/api/vectors/get");
        (
            200,
            format!(
                r#"{{"vectors":[{{"id":{},"vector":[0.5],"metadata":{{"big":{},"neg":{},"small":7}}}}]}}"#,
                u64::MAX,
                i64::MAX,
                i64::MIN
            ),
        )
    });
    let client = NBaseClient::new(&server.url);

    let response = client
        .get_many(&[u64::MAX, 1], GetManyOptions::default())
        .expect("get_many succeeds");

    assert_eq!(response["vectors"][0]["id"].as_u64(), Some(u64::MAX));
    assert_eq!(
        response["vectors"][0]["metadata"]["big"].as_i64(),
        Some(i64::MAX)
    );
    assert_eq!(
        response["vectors"][0]["metadata"]["neg"].as_i64(),
        Some(i64::MIN)
    );
    assert_eq!(response["vectors"][0]["metadata"]["small"].as_i64(), Some(7));

    let requests = server.requests.lock().expect("requests lock");
    let body = body_json(&requests[0]);
    assert_eq!(body["ids"][0].as_u64(), Some(u64::MAX));
    assert_eq!(body["ids"][1].as_u64(), Some(1));
}

#[test]
fn search_forwards_advanced_options() {
    let server = server(|request| {
        assert_eq!(request.method, "POST");
        assert_eq!(request.path, "/api/search");
        (200, r#"{"results":[]}"#.to_string())
    });
    let client = NBaseClient::new(&server.url);

    client
        .search(
            &[0.5, 0.5],
            3,
            SearchOptions::default()
                .filters(json!({ "category": "books" }))
                .metric("cosine")
                .mode("exact")
                .ef_search(64)
                .skip_cache(true)
                .include_metadata(true)
                .include_vectors(true)
                .include_text(true)
                .extra("kNeighbors", json!(2)),
        )
        .expect("search succeeds");

    let requests = server.requests.lock().expect("requests lock");
    let body = body_json(&requests[0]);
    assert_eq!(body["query"], json!([0.5, 0.5]));
    assert_eq!(body["k"], json!(3));
    assert_eq!(body["filters"]["category"], json!("books"));
    assert_eq!(body["metric"], json!("cosine"));
    assert_eq!(body["mode"], json!("exact"));
    assert_eq!(body["efSearch"], json!(64));
    assert_eq!(body["skipCache"], json!(true));
    assert_eq!(body["includeMetadata"], json!(true));
    assert_eq!(body["includeVectors"], json!(true));
    assert_eq!(body["includeText"], json!(true));
    assert_eq!(body["kNeighbors"], json!(2));
}

#[test]
fn http_errors_expose_status_and_payload() {
    let server = server(|_| {
        (
            404,
            r#"{"error":"vector not found","partial":true}"#.to_string(),
        )
    });
    let client = NBaseClient::new(&server.url);

    let error = client
        .get(9, Default::default())
        .expect_err("missing vector fails");

    assert_eq!(error.status(), Some(404));
    assert_eq!(error.message(), "vector not found");
    assert_eq!(error.payload().expect("payload")["partial"], json!(true));
}

#[test]
fn export_and_import_ndjson() {
    let server = server(|request| match request.path.as_str() {
        "/api/vectors/export" => (
            200,
            format!(
                "{{\"id\":{},\"vector\":[1.0],\"text\":\"first\"}}\n{{\"id\":2,\"vector\":[0.5]}}\n",
                u64::MAX
            ),
        ),
        "/api/vectors/import?upsert=true&threads=2" => {
            assert_eq!(
                request.headers.get("content-type").expect("content type"),
                "application/x-ndjson"
            );
            (
                200,
                r#"{"success":true,"imported":2}"#.to_string(),
            )
        }
        other => panic!("unexpected path {other}"),
    });
    let client = NBaseClient::new(&server.url);

    let raw = client
        .export_ndjson(ExportOptions::default())
        .expect("export succeeds");
    assert!(raw.contains(&u64::MAX.to_string()));

    let records = client
        .export_vectors(ExportOptions::default())
        .expect("export decodes");
    assert_eq!(records.len(), 2);
    assert_eq!(records[0]["id"].as_u64(), Some(u64::MAX));
    assert_eq!(records[0]["text"], json!("first"));

    let result = client
        .import_vectors(
            &[
                VectorRecord::new(1, vec![0.1, 0.2]).text("first"),
                VectorRecord::new(u64::MAX, vec![0.3, 0.4]),
            ],
            ImportOptions {
                upsert: true,
                threads: Some(2),
            },
        )
        .expect("import succeeds");
    assert_eq!(result["imported"], json!(2));

    let requests = server.requests.lock().expect("requests lock");
    let import = requests
        .iter()
        .find(|request| request.path.starts_with("/api/vectors/import"))
        .expect("import request");
    let lines: Vec<&str> = import.body.lines().collect();
    assert_eq!(lines.len(), 2);
    let first: Value = serde_json::from_str(lines[0]).expect("first record");
    assert_eq!(first["id"], json!(1));
    assert_eq!(first["text"], json!("first"));
    let second: Value = serde_json::from_str(lines[1]).expect("second record");
    assert_eq!(second["id"].as_u64(), Some(u64::MAX));
}

#[test]
fn rejects_redirects_without_forwarding_credentials() {
    let server = server(|request| {
        assert_eq!(request.headers.get("authorization").expect("auth"), "Bearer key");
        (
            302,
            r#"{"error":"redirect refused"}"#.to_string(),
        )
    });
    let client = NBaseClient::new(&server.url).with_api_key("key");

    let error = client.health().expect_err("redirects are rejected");

    assert_eq!(error.status(), Some(302));
    let requests = server.requests.lock().expect("requests lock");
    assert_eq!(requests.len(), 1);
}

#[test]
fn patch_and_metadata_helpers_serialize_expected_bodies() {
    let server = server(|_| (200, r#"{"success":true}"#.to_string()));
    let client = NBaseClient::new(&server.url);

    client
        .patch(&Patch::new(5).clear_metadata())
        .expect("patch succeeds");
    let mut metadata = Map::new();
    metadata.insert("category".to_string(), json!("books"));
    client
        .set_metadata(5, &metadata, true)
        .expect("metadata update succeeds");

    let requests = server.requests.lock().expect("requests lock");
    assert_eq!(requests[0].method, "PATCH");
    assert_eq!(requests[0].path, "/api/vectors/patch");
    let patch = body_json(&requests[0]);
    assert_eq!(patch["items"][0]["id"], json!(5));
    assert!(patch["items"][0]["metadata"].is_null());

    assert_eq!(requests[1].method, "PATCH");
    assert_eq!(requests[1].path, "/api/vectors/metadata");
    let update = body_json(&requests[1]);
    assert_eq!(update["items"][0]["metadata"]["category"], json!("books"));
}

#[test]
fn patch_clear_text_and_replace_metadata_flags() {
    let server = server(|_| (200, r#"{"success":true}"#.to_string()));
    let client = NBaseClient::new(&server.url);
    let mut metadata = Map::new();
    metadata.insert("a".to_string(), json!(1));

    client
        .patch(
            &Patch::new(6)
                .metadata(metadata)
                .replace_metadata(true)
                .clear_text(),
        )
        .expect("patch succeeds");

    let requests = server.requests.lock().expect("requests lock");
    let body = body_json(&requests[0]);
    assert_eq!(body["items"][0]["metadata"]["a"], json!(1));
    assert_eq!(body["items"][0]["replaceMetadata"], json!(true));
    assert!(body["items"][0]["text"].is_null());
}

#[test]
fn multi_collection_crud_and_scoping() {
    let server = server(|_| (200, r#"{"success":true}"#.to_string()));
    let client = NBaseClient::new(&server.url).with_api_key("secret");

    client.list_collections().expect("list collections");
    client
        .create_collection("qwen3", 1024, "cosine", Some(128))
        .expect("create collection");
    client.get_collection("qwen3").expect("get collection");
    client
        .delete_collection("qwen3")
        .expect("delete collection");

    let scoped = client.collection("qwen3");
    scoped.stats().expect("scoped stats");
    scoped
        .search(&[1.0, 0.0], 3, SearchOptions::default())
        .expect("scoped search");
    scoped.health().expect("unscoped health");
    scoped.list_collections().expect("unscoped list");

    let requests = server.requests.lock().expect("requests lock");
    let paths: Vec<String> = requests
        .iter()
        .map(|r| format!("{} {}", r.method, r.path))
        .collect();
    assert_eq!(
        paths,
        vec![
            "GET /api/collections",
            "POST /api/collections",
            "GET /api/collections/qwen3",
            "DELETE /api/collections/qwen3",
            "GET /api/collections/qwen3/stats",
            "POST /api/collections/qwen3/search",
            "GET /health",
            "GET /api/collections",
        ]
    );
    assert!(client.get_collection("../bad").is_err());
    assert!(client.create_collection("ok", 0, "cosine", None).is_err());
    assert!(client.create_collection("ok", 4, "invalid_metric", None).is_err());
    assert!(client.delete_collection("default").is_err());

    let exists_srv = self::server(|req| {
        if req.method == "GET" && req.path == "/api/collections/qwen3" {
            (200, r#"{"name":"qwen3","dim":128}"#.to_string())
        } else if req.method == "GET" && req.path == "/api/collections/missing" {
            (404, r#"{"error":"not found"}"#.to_string())
        } else if req.method == "POST" && req.path == "/api/collections" {
            (201, r#"{"name":"missing","dim":64}"#.to_string())
        } else {
            (404, r#"{"error":"not found"}"#.to_string())
        }
    });
    let c2 = NBaseClient::new(&exists_srv.url).with_api_key("secret");
    assert_eq!(c2.collection_exists("qwen3").unwrap(), true);
    assert_eq!(c2.collection_exists("missing").unwrap(), false);
    assert_eq!(
        c2.ensure_collection("missing", 64, "cosine", None).unwrap()["name"],
        "missing"
    );
}

#[test]
fn agent_memory_and_mcp_config() {
    let server = server(|_| (200, r#"{"success":true}"#.to_string()));
    let client = NBaseClient::new(&server.url).with_api_key("secret");

    client
        .remember(101, "Prefers C11", Some(&[1.0, 0.0]), Some("pref"), Some("codex"))
        .expect("remember upsert");
    client
        .remember(101, "Updated text", None, None, None)
        .expect("remember text");
    client
        .recall("C11", None, 3, Some("pref"), None)
        .expect("recall bm25");
    client
        .recall("C11", Some(&[1.0, 0.0]), 3, None, Some("codex"))
        .expect("recall hybrid");
    client
        .list_memories(10, 0, Some("pref"), Some("codex"))
        .expect("list memories");
    client.forget(101).expect("forget");

    let cfg = client.mcp_config("nbase-mcp", "nbase");
    assert_eq!(cfg["mcpServers"]["nbase"]["command"], "nbase-mcp");
    assert_eq!(
        cfg["mcpServers"]["nbase"]["args"],
        serde_json::json!(["--url", server.url, "--api-key", "secret"])
    );

    let requests = server.requests.lock().expect("requests lock");
    let routes: Vec<String> = requests
        .iter()
        .map(|r| format!("{} {}", r.method, r.path))
        .collect();
    assert_eq!(
        routes,
        vec![
            "POST /api/vectors/upsert",
            "POST /api/vectors/text",
            "POST /api/search/text",
            "POST /api/search/hybrid",
            "POST /api/search/metadata",
            "DELETE /api/vectors/101",
        ]
    );
    let b0: serde_json::Value = serde_json::from_str(&requests[0].body).unwrap();
    assert_eq!(b0["metadata"]["kind"], "agent_memory");
    let b2: serde_json::Value = serde_json::from_str(&requests[2].body).unwrap();
    assert_eq!(b2["filters"]["kind"], "agent_memory");
    assert_eq!(b2["filters"]["category"], "pref");
    let b3: serde_json::Value = serde_json::from_str(&requests[3].body).unwrap();
    assert_eq!(b3["filters"]["agent_id"], "codex");
    assert_eq!(b3["alpha"], 0.5);
}

#[test]
fn table_collections_and_rows_api() {
    let server = server(|req| {
        if req.method == "GET" && req.path == "/api/collections/sessions" {
            (404, r#"{"error":"not found"}"#.to_string())
        } else if req.method == "POST" && req.path == "/api/collections" {
            (201, r#"{"success":true,"kind":"table","dim":0}"#.to_string())
        } else {
            (200, r#"{"success":true}"#.to_string())
        }
    });
    let client = NBaseClient::new(&server.url).with_api_key("secret");

    client.create_table("sessions").expect("create table");
    let ensured = client.ensure_table("sessions").expect("ensure table");
    assert_eq!(ensured["kind"], "table");

    let tbl = client.collection("sessions");
    let mut fields = Metadata::new();
    fields.insert("user".to_string(), Value::from("alice"));
    let mut inc = Metadata::new();
    inc.insert("visits".to_string(), Value::from(1));
    tbl.upsert_row(
        "user:a/b?c",
        Some(fields),
        UpsertRowOptions::default()
            .ttl_sec(60)
            .if_absent(false)
            .if_match(RowIfMatch::new("tier", "pro"))
            .atomic_inc(inc)
            .replace_all(false),
    )
    .expect("upsert row");
    tbl.get_row("user:a/b?c").expect("get row");
    tbl.list_rows(
        ListRowsOptions::default()
            .limit(10)
            .offset(2)
            .sort_by("visits")
            .sort_desc(true),
    )
    .expect("list rows");
    tbl.query_rows(
        QueryRowsOptions::default()
            .filter(serde_json::json!([{"key":"user","op":"eq","value":"alice"}]))
            .sort_by("visits")
            .sort_desc(false)
            .limit(5)
            .offset(1),
    )
    .expect("query rows");
    tbl.sweep_expired().expect("sweep expired");
    tbl.delete_row("user:a/b?c").expect("delete row");

    let requests = server.requests.lock().expect("requests lock");
    let routes: Vec<String> = requests
        .iter()
        .map(|r| format!("{} {}", r.method, r.path))
        .collect();
    assert_eq!(
        routes,
        vec![
            "POST /api/collections",
            "GET /api/collections/sessions",
            "POST /api/collections",
            "POST /api/collections/sessions/rows/upsert",
            "GET /api/collections/sessions/rows/user%3Aa%2Fb%3Fc",
            "GET /api/collections/sessions/rows?limit=10&offset=2&sort_by=visits&sort_desc=true",
            "POST /api/collections/sessions/rows/query",
            "POST /api/collections/sessions/admin/sweep",
            "DELETE /api/collections/sessions/rows/user%3Aa%2Fb%3Fc",
        ]
    );
    let create_body: serde_json::Value = serde_json::from_str(&requests[0].body).unwrap();
    assert_eq!(create_body["dim"], 0);
    assert_eq!(create_body["kind"], "table");
    assert!(create_body.get("metric").is_none());

    let upsert_body: serde_json::Value = serde_json::from_str(&requests[3].body).unwrap();
    assert_eq!(upsert_body["pk"], "user:a/b?c");
    assert_eq!(upsert_body["ttl_sec"], 60);
    assert_eq!(upsert_body["if_match"]["key"], "tier");
    assert_eq!(upsert_body["atomic_inc"]["visits"], 1);

    // Client-side validation checks
    assert!(client.upsert_row("k", None, Default::default()).is_err());
    assert!(client.collection("default").get_row("k").is_err());
    assert!(tbl.get_row("").is_err());
    assert!(tbl.get_row(&"a".repeat(256)).is_err());
    assert!(tbl.get_row("bad\npk").is_err());
    assert!(tbl
        .upsert_row("u", None, UpsertRowOptions::default().ttl_sec(-2))
        .is_err());
    let mut bad_inc = Metadata::new();
    bad_inc.insert("bad".to_string(), Value::from(true));
    assert!(tbl
        .upsert_row("u", None, UpsertRowOptions::default().atomic_inc(bad_inc))
        .is_err());
    assert!(tbl
        .list_rows(ListRowsOptions::default().limit(1001))
        .is_err());
    assert!(client
        .create_collection_with_kind("bad_tbl", 4, Some("table"), "cosine", None)
        .is_err());
    assert!(client
        .create_collection_with_kind("bad_kind", 4, Some("graph"), "cosine", None)
        .is_err());
}
