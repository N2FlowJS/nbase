#include "test_common.h"
#include "nbase_internal.h"
#include "rel_table.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct http_resp {
  int status;
  char *body;
  size_t body_len;
} http_resp_t;

static bool http_req(
    uint16_t port,
    const char *method,
    const char *path,
    const char *api_key,
    const char *body,
    http_resp_t *out) {
  memset(out, 0, sizeof(*out));
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    return false;
  }

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return false;
  }

  size_t body_len = body ? strlen(body) : 0U;
  char hdr[1024];
  int hlen;
  if (api_key != NULL) {
    hlen = snprintf(
        hdr,
        sizeof(hdr),
        "%s %s HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Authorization: Bearer %s\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n\r\n",
        method,
        path,
        api_key,
        body_len);
  } else {
    hlen = snprintf(
        hdr,
        sizeof(hdr),
        "%s %s HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n\r\n",
        method,
        path,
        body_len);
  }
  if (hlen <= 0) {
    close(fd);
    return false;
  }

  size_t off = 0U;
  while (off < (size_t)hlen) {
    ssize_t wr = send(fd, hdr + off, (size_t)hlen - off, 0);
    if (wr <= 0) {
      close(fd);
      return false;
    }
    off += (size_t)wr;
  }
  off = 0U;
  while (off < body_len) {
    ssize_t wr = send(fd, body + off, body_len - off, 0);
    if (wr <= 0) {
      close(fd);
      return false;
    }
    off += (size_t)wr;
  }

  size_t cap = 4096U;
  size_t len = 0U;
  char *buf = malloc(cap);
  if (!buf) {
    close(fd);
    return false;
  }
  while (true) {
    if (len + 1024U >= cap) {
      cap *= 2U;
      char *next = realloc(buf, cap);
      if (!next) {
        free(buf);
        close(fd);
        return false;
      }
      buf = next;
    }
    ssize_t n = recv(fd, buf + len, cap - len - 1U, 0);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      free(buf);
      close(fd);
      return false;
    }
    if (n == 0) {
      break;
    }
    len += (size_t)n;
  }
  close(fd);
  buf[len] = '\0';

  char *sep = strstr(buf, "\r\n\r\n");
  if (!sep) {
    free(buf);
    return false;
  }
  int code = 0;
  if (sscanf(buf, "HTTP/1.1 %d", &code) != 1) {
    free(buf);
    return false;
  }
  out->status = code;
  size_t blen = len - (size_t)(sep + 4 - buf);
  out->body = malloc(blen + 1U);
  if (!out->body) {
    free(buf);
    return false;
  }
  memcpy(out->body, sep + 4, blen);
  out->body[blen] = '\0';
  out->body_len = blen;
  free(buf);
  return true;
}

static void test_http_server_crud_search_auth_and_admin(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 4U;
  hcfg.max_body_bytes = 4096U;
  hcfg.api_key = "secret-token";
  hcfg.save_dir = dir;

  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port != 0U);

  http_resp_t r;

  /* /health is accessible without API key; HEAD returns empty 200, POST returns 405. */
  ASSERT_TRUE(http_req(port, "GET", "/health", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, nbase_version()) != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/health", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/health", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  /* Protected endpoint requires Bearer token. */
  ASSERT_TRUE(http_req(port, "GET", "/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 401);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/stats", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"dim\":3") != NULL);
  free(r.body);

  /* Single add + metadata */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors",
      "secret-token",
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"cat\":\"ml\",\"score\":95}}",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  /* Duplicate ID returns 409 Conflict */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors",
      "secret-token",
      "{\"id\":1,\"vector\":[1,0,0]}",
      &r));
  ASSERT_EQ_I64(r.status, 409);
  free(r.body);

  /* Bulk add */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors",
      "secret-token",
      "{\"vectors\":[{\"id\":2,\"vector\":[0.99,0.01,0],\"metadata\":{\"cat\":\"ml\",\"score\":80}},"
      "{\"id\":3,\"vector\":[0,1,0],\"metadata\":{\"cat\":\"db\",\"score\":92}}]}",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"added\":2") != NULL);
  free(r.body);

  /* Upsert & metadata patch */
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/2", "secret-token", "{\"vector\":[0.98,0.02,0]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/2/metadata", "secret-token", "{\"score\":91}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* Get + exists */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/exists", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"exists\":true") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"dimension\":3") != NULL);
  free(r.body);

  /* Search with metadata filter */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      "secret-token",
      "{\"query\":[1,0,0],\"k\":2,\"filters\":{\"cat\":\"db\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") != NULL);
  free(r.body);

  /* Search with MMR diversity rerank */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      "secret-token",
      "{\"query\":[1,0,0],\"k\":2,\"rerank\":true,\"rerankLambda\":0.2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") != NULL);
  free(r.body);

  /* Batch search & relationships */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      "secret-token",
      "{\"queries\":[[1,0,0],[0,1,0]],\"k\":1,\"threads\":2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/relationships",
      "secret-token",
      "{\"kNeighbors\":2,\"maxDistance\":0.5}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"src\":1") != NULL);
  free(r.body);

  /* Delete & admin endpoints */
  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/3", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/3", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/compact", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/checkpoint", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/save", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"success\":true") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"success\":true") != NULL);
  free(r.body);

  const char *admin_post_only[] = {
      "/api/admin/save",
      "/api/admin/checkpoint",
      "/api/admin/compact",
      "/api/admin/rebuild",
      "/api/admin/cache",
  };
  for (size_t i = 0U; i < sizeof(admin_post_only) / sizeof(admin_post_only[0]); i++) {
    ASSERT_TRUE(http_req(port, "GET", admin_post_only[i], "secret-token", NULL, &r));
    ASSERT_EQ_I64(r.status, 404);
    free(r.body);
  }

  /* v0.5.0 parity endpoints: includeMetadata/includeVectors, /similar, /search/metadata, /search/communities, /metrics */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1?includeVector=false&includeMetadata=true", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"cat\":\"ml\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\"") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/similar?k=1&includeMetadata=true&includeVectors=true", "secret-token", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      "secret-token",
      "{\"query\":[1,0,0],\"k\":1,\"includeMetadata\":true,\"includeVectors\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      "secret-token",
      "{\"filters\":[{\"key\":\"score\",\"op\":\"gte\",\"value\":90}],\"limit\":10,\"includeVectors\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/communities", "secret-token", "{\"kNeighbors\":2,\"maxDistance\":0.5}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"community_count\":1") != NULL);
  free(r.body);

  /* Prometheus /metrics is accessible without API key */
  ASSERT_TRUE(http_req(port, "GET", "/metrics", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "nbase_requests_total") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_vectors_active 2") != NULL);
  free(r.body);

  /* Oversized body returns 413 */
  char big[5000];
  memset(big, ' ', sizeof(big));
  big[0] = '{';
  big[sizeof(big) - 2U] = '}';
  big[sizeof(big) - 1U] = '\0';
  ASSERT_TRUE(http_req(port, "POST", "/api/search", "secret-token", big, &r));
  ASSERT_EQ_I64(r.status, 413);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
  test_rm_rf(dir);
}

typedef struct http_stress_ctx {
  uint16_t port;
  uint32_t tid;
  atomic_int errors;
} http_stress_ctx_t;

static void *http_stress_worker(void *raw) {
  http_stress_ctx_t *ctx = (http_stress_ctx_t *)raw;
  for (uint32_t i = 0U; i < 20U; i++) {
    http_resp_t r;
    if (i % 2U == 0U) {
      char body[128];
      snprintf(body, sizeof(body), "{\"id\":%u,\"vector\":[0.5,0.25,0.125,0.1]}", 1000U + ctx->tid * 100U + i);
      if (!http_req(ctx->port, "POST", "/api/vectors", NULL, body, &r) || r.status != 201) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      }
      free(r.body);
    } else {
      if (!http_req(ctx->port, "POST", "/api/search", NULL, "{\"query\":[0.5,0.25,0.125,0.1],\"k\":3}", &r) || r.status != 200) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      }
      free(r.body);
    }
  }
  return NULL;
}

static void test_http_server_concurrent_clients_tsan(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float seed_v[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, seed_v, 4U), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 4U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  pthread_t tids[4];
  http_stress_ctx_t ctxs[4];
  for (uint32_t t = 0U; t < 4U; t++) {
    ctxs[t].port = port;
    ctxs[t].tid = t;
    atomic_init(&ctxs[t].errors, 0);
    ASSERT_TRUE(pthread_create(&tids[t], NULL, http_stress_worker, &ctxs[t]) == 0);
  }
  for (uint32_t t = 0U; t < 4U; t++) {
    pthread_join(tids[t], NULL);
    ASSERT_EQ_I64(atomic_load(&ctxs[t].errors), 0LL);
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_cors_and_ratelimit(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.max_requests_per_sec = 2U;
  hcfg.cors_origin = "*";

  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "OPTIONS", "/api/search", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 204);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors", NULL, "{\"id\":1,\"vector\":[1,0,0]}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search", NULL, "{\"query\":[1,0,0],\"k\":1}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* 3rd API search request in the same second hits 429; /health stays exempt. */
  ASSERT_TRUE(http_req(port, "POST", "/api/search", NULL, "{\"query\":[1,0,0],\"k\":1}", &r));
  ASSERT_EQ_I64(r.status, 429);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/health", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static bool http_req_ka(
    int fd,
    const char *method,
    const char *path,
    const char *body,
    char *rx_buf,
    size_t *rx_len,
    size_t rx_cap,
    http_resp_t *out,
    bool *out_saw_ka) {
  memset(out, 0, sizeof(*out));
  *out_saw_ka = false;

  size_t body_len = body ? strlen(body) : 0U;
  char req[1024];
  int hlen = snprintf(
      req,
      sizeof(req),
      "%s %s HTTP/1.1\r\n"
      "Host: 127.0.0.1\r\n"
      "Connection: keep-alive\r\n"
      "Content-Type: application/json\r\n"
      "Content-Length: %zu\r\n\r\n",
      method,
      path,
      body_len);
  if (hlen <= 0 || (size_t)hlen >= sizeof(req)) {
    return false;
  }

  size_t off = 0U;
  while (off < (size_t)hlen) {
    ssize_t wr = send(fd, req + off, (size_t)hlen - off, 0);
    if (wr <= 0) {
      return false;
    }
    off += (size_t)wr;
  }
  off = 0U;
  while (off < body_len) {
    ssize_t wr = send(fd, body + off, body_len - off, 0);
    if (wr <= 0) {
      return false;
    }
    off += (size_t)wr;
  }

  rx_buf[*rx_len] = '\0';
  char *sep = strstr(rx_buf, "\r\n\r\n");
  while (sep == NULL) {
    if (*rx_len + 1U >= rx_cap) {
      return false;
    }
    ssize_t n = recv(fd, rx_buf + *rx_len, rx_cap - *rx_len - 1U, 0);
    if (n <= 0) {
      return false;
    }
    *rx_len += (size_t)n;
    rx_buf[*rx_len] = '\0';
    sep = strstr(rx_buf, "\r\n\r\n");
  }

  int code = 0;
  if (sscanf(rx_buf, "HTTP/1.1 %d", &code) != 1) {
    return false;
  }
  size_t hdr_len = (size_t)(sep - rx_buf) + 4U;

  size_t clen = 0U;
  const char *p = rx_buf;
  while (p < sep) {
    const char *eol = strstr(p, "\r\n");
    if (!eol || eol > sep) {
      eol = sep;
    }
    size_t l = (size_t)(eol - p);
    if (l > 15U && strncasecmp(p, "Content-Length:", 15U) == 0) {
      clen = (size_t)strtoull(p + 15, NULL, 10);
    } else if (l > 11U && strncasecmp(p, "Connection:", 11U) == 0) {
      const char *v = p + 11;
      while (v < eol && (*v == ' ' || *v == '\t')) {
        v++;
      }
      if ((size_t)(eol - v) >= 10U && strncasecmp(v, "keep-alive", 10U) == 0) {
        *out_saw_ka = true;
      }
    }
    if (eol == sep) {
      break;
    }
    p = eol + 2;
  }

  while (*rx_len < hdr_len + clen) {
    if (*rx_len + 1U >= rx_cap) {
      return false;
    }
    ssize_t n = recv(fd, rx_buf + *rx_len, rx_cap - *rx_len - 1U, 0);
    if (n <= 0) {
      return false;
    }
    *rx_len += (size_t)n;
  }

  char *resp_body = malloc(clen + 1U);
  if (!resp_body) {
    return false;
  }
  if (clen > 0U) {
    memcpy(resp_body, rx_buf + hdr_len, clen);
  }
  resp_body[clen] = '\0';

  size_t rem = *rx_len - (hdr_len + clen);
  if (rem > 0U) {
    memmove(rx_buf, rx_buf + hdr_len + clen, rem);
  }
  *rx_len = rem;
  rx_buf[*rx_len] = '\0';

  out->status = code;
  out->body = resp_body;
  out->body_len = clen;
  return true;
}

static void test_http_server_keepalive_and_hybrid(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.socket_timeout_ms = 5000U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  ASSERT_TRUE(fd >= 0);
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  ASSERT_TRUE(connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) == 0);

  char *rx = malloc(65536U);
  ASSERT_TRUE(rx != NULL);
  size_t rx_len = 0U;
  http_resp_t r;
  bool ka = false;

  ASSERT_TRUE(http_req_ka(
      fd,
      "POST",
      "/api/vectors",
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"cat\":\"sys\"},\"text\":\"pure c11 avx2 vector engine\"},"
      "{\"id\":2,\"vector\":[0.9,0.1,0],\"metadata\":{\"cat\":\"ml\"}}"
      "]}",
      rx,
      &rx_len,
      65536U,
      &r,
      &ka));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(ka);
  free(r.body);

  ASSERT_TRUE(http_req_ka(
      fd,
      "PUT",
      "/api/vectors/2/text",
      "{\"text\":\"neural transformer embeddings\"}",
      rx,
      &rx_len,
      65536U,
      &r,
      &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  free(r.body);

  ASSERT_TRUE(http_req_ka(
      fd,
      "GET",
      "/api/vectors/1?includeVector=false&includeMetadata=false&includeText=true",
      NULL,
      rx,
      &rx_len,
      65536U,
      &r,
      &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  ASSERT_TRUE(strstr(r.body, "pure c11 avx2 vector engine") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req_ka(
      fd,
      "POST",
      "/api/search/text",
      "{\"query\":\"avx2 engine\",\"k\":2,\"includeText\":true}",
      rx,
      &rx_len,
      65536U,
      &r,
      &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "pure c11 avx2 vector engine") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req_ka(
      fd,
      "POST",
      "/api/search/hybrid",
      "{\"query\":[0.9,0.1,0],\"text\":\"neural embeddings\",\"k\":2,\"alpha\":0.5,\"rrfK\":60,\"includeMetadata\":true,\"includeText\":true}",
      rx,
      &rx_len,
      65536U,
      &r,
      &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req_ka(fd, "DELETE", "/api/vectors/2/text", NULL, rx, &rx_len, 65536U, &r, &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  free(r.body);

  ASSERT_TRUE(http_req_ka(fd, "GET", "/metrics", NULL, rx, &rx_len, 65536U, &r, &ka));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(ka);
  ASSERT_TRUE(strstr(r.body, "nbase_keepalive_requests_total 6") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_text_docs_active 1") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_memory_bytes ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_search_latency_p95_microseconds ") != NULL);
  free(r.body);

  /* Stop the server while the idle keep-alive socket is still open: must return in < 1s. */
  struct timespec ts0;
  struct timespec ts1;
  clock_gettime(CLOCK_MONOTONIC, &ts0);
  nbase_http_server_stop(srv);
  clock_gettime(CLOCK_MONOTONIC, &ts1);
  double stop_ms = (double)(ts1.tv_sec - ts0.tv_sec) * 1000.0 + (double)(ts1.tv_nsec - ts0.tv_nsec) / 1e6;
  ASSERT_TRUE(stop_ms < 1000.0);

  close(fd);
  free(rx);
  nbase_close(db);
}

static void test_http_server_batch_delete_and_telemetry(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"env\":\"prod\"}},"
      "{\"id\":2,\"vector\":[0.9,0.1,0],\"metadata\":{\"env\":\"tmp\"}},"
      "{\"id\":3,\"vector\":[0,1,0],\"metadata\":{\"env\":\"tmp\"}},"
      "{\"id\":4,\"vector\":[0,0,1],\"metadata\":{\"env\":\"prod\"}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search", NULL, "{\"query\":[1,0,0],\"k\":2}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/delete", NULL, "{\"ids\":[1,999]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "DELETE",
      "/api/vectors",
      NULL,
      "{\"filters\":[{\"key\":\"env\",\"op\":\"eq\",\"value\":\"tmp\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"memory_bytes\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"search_p95_us\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"active_vectors\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"host_memory_total_bytes\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"host_memory_available_bytes\":") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"host_memory_pressure\":") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/metrics", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "nbase_search_latency_p50_microseconds ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_search_latency_p95_microseconds ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_search_latency_p99_microseconds ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_memory_bytes ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_host_memory_total_bytes ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_host_memory_available_bytes ") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_host_memory_pressure ") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_weighted_rerank_and_cache(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  cfg.cache_capacity = 16U;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"boost\":0.1}},"
      "{\"id\":2,\"vector\":[0.8,0.6,0],\"metadata\":{\"boost\":5.0}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  /* Uncached query twice populates cache on miss then hits on repeat */
  ASSERT_TRUE(http_req(port, "POST", "/api/search", NULL, "{\"query\":[1,0,0],\"k\":2}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search", NULL, "{\"query\":[1,0,0],\"k\":2}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* Weighted reranking promotes id 2 via rerankWeights */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      NULL,
      "{\"query\":[1,0,0],\"k\":2,\"rerank\":true,\"rerankingMethod\":\"weighted\",\"rerankWeights\":{\"boost\":1.0},\"skipCache\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  char *p2 = strstr(r.body, "\"id\":2");
  char *p1 = strstr(r.body, "\"id\":1");
  ASSERT_TRUE(p2 != NULL && p1 != NULL && p2 < p1);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"cache_capacity\":16") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"cache_hits\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"cache_entries\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/metrics", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "nbase_cache_hits_total 1") != NULL);
  ASSERT_TRUE(strstr(r.body, "nbase_cache_entries 1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/cache", NULL, "{\"max_entries\":32,\"clear\":true}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"cache_capacity\":32") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"cache_entries\":0") != NULL);
  free(r.body);

  /* Admin cache defaults (empty / {}) and boundary errors (400) */
  const char *noop_cache_bodies[] = {"", "{}"};
  for (size_t i = 0U; i < sizeof(noop_cache_bodies) / sizeof(noop_cache_bodies[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/admin/cache", NULL, noop_cache_bodies[i], &r));
    ASSERT_EQ_I64(r.status, 200);
    ASSERT_TRUE(strstr(r.body, "\"cache_capacity\":32") != NULL);
    free(r.body);
  }

  const char *bad_cache_bodies[] = {
      "{bad",
      "[1]",
      "{\"max_entries\":-1}",
      "{\"max_entries\":1.5}",
      "{\"max_entries\":4294967296}",
      "{\"max_entries\":\"10\"}",
      "{\"clear\":\"yes\"}",
      "{\"clear\":1}",
  };
  for (size_t i = 0U; i < sizeof(bad_cache_bodies) / sizeof(bad_cache_bodies[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/admin/cache", NULL, bad_cache_bodies[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  /* Non-GET /stats and /metrics -> 404; /api/admin/save without save_dir & /checkpoint without WAL -> 400 */
  ASSERT_TRUE(http_req(port, "POST", "/stats", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/metrics", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/save", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  ASSERT_TRUE(strstr(r.body, "save_dir is not configured") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/checkpoint", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Fallback nbase_save on /api/admin/save when save_dir is configured without WAL */
  char no_wal_save_dir[256];
  ASSERT_TRUE(test_make_tmpdir(no_wal_save_dir, sizeof(no_wal_save_dir)));
  nbase_http_server_stop(srv);
  hcfg.save_dir = no_wal_save_dir;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  port = nbase_http_server_port(srv);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/save", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"success\":true") != NULL);
  free(r.body);
  test_rm_rf(no_wal_save_dir);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_upsert_and_get_batch(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;

  /* Single upsert inserts new ID */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"tag\":\"v1\"},\"text\":\"alpha doc\"}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"upserted\":1") != NULL);
  free(r.body);

  /* Bulk upsert updates ID 1 and inserts ID 2 */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[0.5,0.5,0],\"metadata\":{\"tag\":\"v2\"},\"text\":\"beta doc\"},"
      "{\"id\":2,\"vector\":[0,1,0],\"metadata\":{\"tag\":\"new\"},\"text\":\"gamma doc\"}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"upserted\":2") != NULL);
  free(r.body);

  /* Batch get returns 2 found and 1 missing */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/get",
      NULL,
      "{\"ids\":[1,999,2],\"includeVectors\":true,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"foundCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"found\":false") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tag\":\"v2\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"gamma doc\"") != NULL);
  free(r.body);

  /* Upsert and batch-get boundary validation */
  const char *bad_upsert[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"vectors\":[]}",
      "{\"id\":1,\"vector\":[1,0]}",
      "{\"id\":\"abc\",\"vector\":[1,0,0]}"};
  for (size_t i = 0U; i < sizeof(bad_upsert) / sizeof(bad_upsert[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/upsert", NULL, bad_upsert[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  const char *bad_get[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"ids\":[]}",
      "{\"ids\":\"bad\"}",
      "{\"ids\":[\"abc\"]}",
      "{\"ids\":[-1]}",
      "{\"ids\":[1],\"includeVectors\":\"yes\"}",
      "{\"ids\":[1],\"includeMetadata\":1}"};
  for (size_t i = 0U; i < sizeof(bad_get) / sizeof(bad_get[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/get", NULL, bad_get[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_list_vectors_and_radius_search(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"vectors\":["
      "{\"id\":30,\"vector\":[1.2,0,0],\"metadata\":{\"slot\":\"c\"}},"
      "{\"id\":10,\"vector\":[1,0,0],\"metadata\":{\"slot\":\"a\"}},"
      "{\"id\":40,\"vector\":[3,0,0],\"metadata\":{\"slot\":\"d\"}},"
      "{\"id\":20,\"vector\":[1.05,0,0],\"metadata\":{\"slot\":\"b\"}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "GET",
      "/api/vectors?offset=1&limit=2&includeVectors=true&includeMetadata=true",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"ids\":[20,30]") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"slot\":\"b\"") != NULL);
  free(r.body);

  /* List boundary checks: defaults, past-end offset, includeText, invalid offset/limit */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"offset\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"limit\":50") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":4") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors?offset=999&limit=10", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"ids\":[]") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors?limit=1&includeText=true", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  free(r.body);

  const char *bad_list_paths[] = {
      "/api/vectors?offset=abc",
      "/api/vectors?offset=-1",
      "/api/vectors?limit=0",
      "/api/vectors?limit=10001",
      "/api/vectors?limit=abc"};
  for (size_t i = 0U; i < sizeof(bad_list_paths) / sizeof(bad_list_paths[0]); i++) {
    ASSERT_TRUE(http_req(port, "GET", bad_list_paths[i], NULL, NULL, &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      NULL,
      "{\"query\":[1,0,0],\"k\":10,\"maxDistance\":0.25}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":40") == NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_batch_meta_text_and_filtered_graph(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"team\":\"a\"},\"text\":\"init one\"},"
      "{\"id\":2,\"vector\":[1,0.05,0],\"metadata\":{\"team\":\"a\"},\"text\":\"init two\"},"
      "{\"id\":3,\"vector\":[1,0.1,0],\"metadata\":{\"team\":\"b\"},\"text\":\"init three\"}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* POST /api/vectors/metadata (replace mode) */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/metadata",
      NULL,
      "{\"items\":["
      "{\"id\":1,\"metadata\":{\"team\":\"blue\",\"tier\":1}},"
      "{\"id\":2,\"metadata\":{\"team\":\"blue\",\"tier\":2}},"
      "{\"id\":3,\"metadata\":{\"team\":\"red\",\"tier\":3}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"updated\":3") != NULL);
  free(r.body);

  /* PATCH /api/vectors/metadata (partial update preserving tier) */
  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/metadata",
      NULL,
      "{\"items\":["
      "{\"id\":1,\"metadata\":{\"active\":true}},"
      "{\"id\":2,\"metadata\":{\"active\":true}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"updated\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1?includeVector=false&includeMetadata=true", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"team\":\"blue\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tier\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"active\":true") != NULL);
  free(r.body);

  /* Error cases: invalid mode -> 400, missing ID -> 404. */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/metadata",
      NULL,
      "{\"mode\":\"invalid\",\"items\":[{\"id\":1,\"metadata\":{\"x\":1}}]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/metadata",
      NULL,
      "{\"items\":[{\"id\":999,\"metadata\":{\"x\":1}}]}",
      &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  /* POST /api/vectors/text */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/text",
      NULL,
      "{\"items\":["
      "{\"id\":1,\"text\":\"fast c11 simd engine\"},"
      "{\"id\":2,\"text\":\"fast c11 partitioned store\"},"
      "{\"id\":3,\"text\":\"unrelated payload\"}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"updated\":3") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/text", NULL, "{\"query\":\"simd engine\",\"k\":3}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  free(r.body);

  /* Filtered relationship & community extraction. */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/relationships",
      NULL,
      "{\"kNeighbors\":2,\"maxDistance\":0.5,\"filters\":{\"team\":\"blue\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"src\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"dst\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "3") == NULL || strstr(r.body, "\"dst\":3") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/communities",
      NULL,
      "{\"kNeighbors\":2,\"maxDistance\":0.5,\"filters\":{\"team\":\"blue\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"community_count\":1") != NULL);
  free(r.body);

  /* Zero-match filter on communities returns clean empty list. */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/communities",
      NULL,
      "{\"kNeighbors\":2,\"maxDistance\":0.5,\"filters\":{\"team\":\"none\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"community_count\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/relationships",
      NULL,
      "{\"kNeighbors\":2,\"maxDistance\":0.5,\"filters\":{\"team\":\"none\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL && strstr(r.body, "\"edges\":[]") != NULL);
  free(r.body);

  /* Default empty bodies + 405 method checks + 400 validation on relationships & communities */
  ASSERT_TRUE(http_req(port, "POST", "/api/search/relationships", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/search/communities", NULL, "", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/search/relationships", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/search/communities", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  const char *bad_graph_bodies[] = {
      "{bad",
      "[1]",
      "{\"kNeighbors\":0}",
      "{\"kNeighbors\":1001}",
      "{\"kNeighbors\":1.5}",
      "{\"maxDistance\":\"bad\"}",
      "{\"filters\":[{\"bad\":1}]}",
  };
  for (size_t i = 0; i < sizeof(bad_graph_bodies) / sizeof(bad_graph_bodies[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/relationships", NULL, bad_graph_bodies[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
    ASSERT_TRUE(http_req(port, "POST", "/api/search/communities", NULL, bad_graph_bodies[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_count_and_resource_crud(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"env\":\"prod\",\"tier\":1},\"text\":\"one\"},"
      "{\"id\":2,\"vector\":[0,1,0],\"metadata\":{\"env\":\"stage\",\"tier\":2},\"text\":\"two\"},"
      "{\"id\":3,\"vector\":[0,0,1],\"metadata\":{\"env\":\"prod\",\"tier\":3}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* GET /api/vectors/count & POST /api/vectors/count */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/count", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/count",
      NULL,
      "{\"filters\":{\"env\":\"prod\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/count", NULL, "{\"filters\":123}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/count", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  /* Count boundary checks: empty/default body, zero-match filter, malformed JSON */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/count", NULL, "", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/count", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/count", NULL, "{\"filters\":{\"env\":\"none\"}}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/count", NULL, "{bad", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/count", NULL, "[1]", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* POST /api/vectors/exists boundary checks */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/exists", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/exists", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  const char *bad_exists[] = {"{bad", "[1]", "{}", "{\"ids\":\"bad\"}", "{\"ids\":[\"abc\"]}"};
  for (size_t i = 0U; i < sizeof(bad_exists) / sizeof(bad_exists[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/exists", NULL, bad_exists[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  /* Batch metadata & text write boundary checks */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  const char *bad_meta_batch[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"items\":[]}",
      "{\"mode\":\"bad\",\"items\":[{\"id\":1,\"metadata\":{\"a\":1}}]}",
      "{\"mode\":123,\"items\":[{\"id\":1,\"metadata\":{\"a\":1}}]}",
      "{\"items\":[\"bad\"]}",
      "{\"items\":[{\"id\":\"abc\",\"metadata\":{\"a\":1}}]}",
      "{\"items\":[{\"id\":1,\"metadata\":123}]}",
      "{\"items\":[{\"id\":1,\"metadata\":{\"nested\":{\"a\":1}}}]}"};
  for (size_t i = 0U; i < sizeof(bad_meta_batch) / sizeof(bad_meta_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/metadata", NULL, bad_meta_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  const char *bad_text_batch[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"items\":[]}",
      "{\"items\":[\"bad\"]}",
      "{\"items\":[{\"id\":1,\"text\":123}]}",
      "{\"items\":[{\"id\":\"abc\",\"text\":\"x\"}]}"};
  for (size_t i = 0U; i < sizeof(bad_text_batch) / sizeof(bad_text_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/text", NULL, bad_text_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  /* GET/PUT/PATCH/DELETE /api/vectors/:id/metadata */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"env\":\"prod\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tier\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/1/metadata", NULL, "{\"env\":\"canary\"}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"env\":\"canary\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tier\"") == NULL); /* PUT replaced prior fields cleanly. */
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/1/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{}") != NULL);
  free(r.body);

  /* GET /api/vectors/:id/text & 404 checks */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/2/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"two\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/999/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_post_similar_and_distance(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/upsert",
      NULL,
      "{\"vectors\":["
      "{\"id\":1,\"vector\":[1,0,0],\"metadata\":{\"team\":\"alpha\"}},"
      "{\"id\":2,\"vector\":[1,0.1,0],\"metadata\":{\"team\":\"beta\"}},"
      "{\"id\":3,\"vector\":[1,0.2,0],\"metadata\":{\"team\":\"alpha\"}},"
      "{\"id\":4,\"vector\":[0,1,0],\"metadata\":{\"team\":\"alpha\"}}"
      "]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* POST /api/vectors/:id/similar with metadata filter + includeMetadata */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/1/similar",
      NULL,
      "{\"k\":2,\"filters\":{\"team\":\"alpha\"},\"includeMetadata\":true,\"metric\":\"euclidean\"}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"team\":\"alpha\"") != NULL);
  free(r.body);

  /* POST /api/vectors/:id/similar with empty body uses defaults */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/1/similar", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  free(r.body);

  /* Missing ID -> 404, wrong method -> 405 */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/999/similar", NULL, "{\"k\":2}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/1/similar", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  /* POST /api/distance across metrics + edge/error paths */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/distance",
      NULL,
      "{\"metric\":\"cosine\",\"query\":[1,0,0],\"vectors\":[[1,0,0],[0,1,0],[-1,0,0]]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metric\":\"cosine\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"distances\":[0,1,2]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/distance",
      NULL,
      "{\"query\":[3,0,0],\"vectors\":[[0,4,0]]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metric\":\"euclidean\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"distances\":[5]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/distance",
      NULL,
      "{\"metric\":\"inner_product\",\"query\":[2,1,0],\"vectors\":[]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"distances\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/distance",
      NULL,
      "{\"query\":[1,0,0],\"vectors\":[[1,0]]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/distance",
      NULL,
      "{\"metric\":\"bad\",\"query\":[1,0,0],\"vectors\":[[1,0,0]]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_distance_reqs[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"query\":[1,0,0]}",
      "{\"query\":\"bad\",\"vectors\":[]}",
      "{\"query\":[1,0,0],\"vectors\":[123]}",
      "{\"query\":[1,0,0],\"metric\":123,\"vectors\":[[1,0,0]]}",
  };
  for (size_t i = 0; i < sizeof(bad_distance_reqs) / sizeof(bad_distance_reqs[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/distance", NULL, bad_distance_reqs[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port, "POST", "/api/distance", NULL, "{\"query\":[1,0,0],\"vectors\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL && strstr(r.body, "\"distances\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/distance", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_ndjson_import_export(void) {
  nbase_config_t cfg1 = nbase_config_default(3U);
  cfg1.enable_hnsw = false;
  nbase_db_t *db1 = NULL;
  ASSERT_STATUS(nbase_create(&cfg1, &db1), NBASE_OK);

  nbase_http_config_t hcfg1 = nbase_http_config_default();
  hcfg1.port = 0U;
  hcfg1.num_workers = 2U;
  nbase_http_server_t *srv1 = NULL;
  ASSERT_STATUS(nbase_http_server_start(db1, &hcfg1, &srv1), NBASE_OK);
  uint16_t port1 = nbase_http_server_port(srv1);

  http_resp_t r;
  ASSERT_TRUE(http_req(port1, "POST", "/api/vectors/import", NULL, "", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"imported\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port1,
      "POST",
      "/api/vectors/import",
      NULL,
      "{\"id\":10,\"vector\":[1,0,0],\"metadata\":{\"tag\":\"a\"},\"text\":\"doc ten\"}\n"
      "\r\n"
      "{\"id\":20,\"vector\":[0,1,0],\"metadata\":{\"tag\":\"b\"},\"text\":\"doc twenty\"}\n",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"imported\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port1,
      "POST",
      "/api/vectors/import?upsert=true",
      NULL,
      "{\"id\":20,\"vector\":[0,2,0],\"metadata\":{\"tag\":\"updated\"}}\n"
      "{\"id\":30,\"vector\":[0,0,1]}\n",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"imported\":2") != NULL);
  free(r.body);

  /* Error cases: malformed JSON line -> 400, wrong method -> 405 */
  ASSERT_TRUE(http_req(port1, "POST", "/api/vectors/import", NULL, "{bad json}\n", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port1, "GET", "/api/vectors/import", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port1, "DELETE", "/api/vectors/export", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  /* Export NDJSON from srv1 and import directly into empty srv2 */
  ASSERT_TRUE(http_req(port1, "GET", "/api/vectors/export", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tag\":\"updated\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  char *exported = r.body;

  nbase_config_t cfg2 = nbase_config_default(3U);
  cfg2.enable_hnsw = false;
  nbase_db_t *db2 = NULL;
  ASSERT_STATUS(nbase_create(&cfg2, &db2), NBASE_OK);
  nbase_http_config_t hcfg2 = nbase_http_config_default();
  hcfg2.port = 0U;
  hcfg2.num_workers = 2U;
  nbase_http_server_t *srv2 = NULL;
  ASSERT_STATUS(nbase_http_server_start(db2, &hcfg2, &srv2), NBASE_OK);
  uint16_t port2 = nbase_http_server_port(srv2);

  ASSERT_TRUE(http_req(port2, "POST", "/api/vectors/import", NULL, exported, &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"imported\":3") != NULL);
  free(r.body);
  free(exported);

  ASSERT_TRUE(http_req(
      port2,
      "GET",
      "/api/vectors/10?includeVector=true&includeMetadata=true&includeText=true",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"tag\":\"a\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc ten\"") != NULL);
  free(r.body);

  nbase_http_server_stop(srv2);
  nbase_close(db2);
  nbase_http_server_stop(srv1);
  nbase_close(db1);
}

static void test_http_server_rerank_endpoint(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  uint64_t ids[3] = {1ULL, 2ULL, 3ULL};
  float vecs[9] = {
      1.0f, 0.0f, 0.0f,
      1.0f, 0.01f, 0.0f,
      0.0f, 1.0f, 0.0f
  };
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 3U, 3U, 1U), NBASE_OK);

  nbase_meta_field_t m1 = {"score", {.type = NBASE_META_DOUBLE, .as = {.f64 = 0.1}}};
  nbase_meta_field_t m2 = {"score", {.type = NBASE_META_DOUBLE, .as = {.f64 = 0.2}}};
  nbase_meta_field_t m3 = {"score", {.type = NBASE_META_DOUBLE, .as = {.f64 = 5.0}}};
  ASSERT_STATUS(nbase_set_meta(db, 1ULL, &m1, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &m2, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 3ULL, &m3, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 3ULL, "diverse pick"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. MMR diversity rerank pushes orthogonal id=3 ahead of near-duplicate id=2 */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"diversity\",\"k\":2,\"lambda\":0.3,"
      "\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true,"
      "\"candidates\":[{\"id\":1,\"distance\":0.0},{\"id\":2,\"distance\":0.01},{\"id\":3,\"distance\":0.5}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"method\":\"diversity\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"diverse pick\"") != NULL);
  const char *p1 = strstr(r.body, "\"id\":1");
  const char *p3 = strstr(r.body, "\"id\":3");
  ASSERT_TRUE(p1 != NULL && p3 != NULL && p1 < p3);
  free(r.body);

  /* 2. Weighted rerank (method omitted -> defaults to weighted when weights provided) */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"k\":2,\"weights\":{\"score\":0.5},"
      "\"candidates\":[{\"id\":1,\"distance\":0.05},{\"id\":2,\"distance\":0.06},{\"id\":3,\"distance\":0.5}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"method\":\"weighted\"") != NULL);
  const char *wp3 = strstr(r.body, "\"id\":3");
  const char *wp2 = strstr(r.body, "\"id\":2");
  const char *wp1 = strstr(r.body, "\"id\":1");
  ASSERT_TRUE(wp3 != NULL && wp2 != NULL && wp3 < wp2 && wp1 == NULL);
  free(r.body);

  /* 3. Standard ascending sort by distance */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,"
      "\"candidates\":[{\"id\":3,\"distance\":0.8},{\"id\":2,\"distance\":0.1},{\"id\":1,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"method\":\"standard\"") != NULL);
  const char *sp2 = strstr(r.body, "\"id\":2");
  const char *sp1 = strstr(r.body, "\"id\":1");
  ASSERT_TRUE(sp2 != NULL && sp1 != NULL && sp2 < sp1);
  free(r.body);

  /* 4. Empty candidates array succeeds */
  ASSERT_TRUE(http_req(port, "POST", "/api/rerank", NULL, "{\"candidates\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  free(r.body);

  /* 5. Error & method checks */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"candidates\":[{\"id\":999,\"distance\":0.1}]}",
      &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"lambda\":1.5,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_rerank_reqs[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"method\":\"invalid\",\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"method\":123,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"k\":0,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"k\":10001,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"k\":1.5,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"lambda\":-0.1,\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"lambda\":\"bad\",\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"weights\":\"bad\",\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      "{\"candidates\":[{\"distance\":0.1}]}",
      "{\"candidates\":[{\"id\":1,\"distance\":\"bad\"}]}",
  };
  for (size_t i = 0; i < sizeof(bad_rerank_reqs) / sizeof(bad_rerank_reqs[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/rerank", NULL, bad_rerank_reqs[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"lambda\":0.0,\"candidates\":[{\"id\":1,\"distance\":0.1},{\"id\":2,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"lambda\":1.0,\"candidates\":[{\"id\":1,\"distance\":0.1},{\"id\":2,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/rerank", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_exists_batch_and_radius_endpoint(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  uint64_t ids[4] = {10ULL, 20ULL, 30ULL, 40ULL};
  float vecs[12] = {
      1.0f, 0.0f, 0.0f,
      1.2f, 0.0f, 0.0f,
      1.4f, 0.0f, 0.0f,
      0.0f, 5.0f, 0.0f
  };
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 4U, 3U, 1U), NBASE_OK);
  nbase_meta_field_t m10 = {"group", {.type = NBASE_META_STRING, .as = {.str = "keep"}}};
  nbase_meta_field_t m20 = {"group", {.type = NBASE_META_STRING, .as = {.str = "drop"}}};
  nbase_meta_field_t m30 = {"group", {.type = NBASE_META_STRING, .as = {.str = "keep"}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, &m10, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, &m20, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 30ULL, &m30, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 30ULL, "radius match"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. POST /api/vectors/exists batch check */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/exists",
      NULL,
      "{\"ids\":[10,999,30,888]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"existingCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "{\"id\":10,\"exists\":true}") != NULL);
  ASSERT_TRUE(strstr(r.body, "{\"id\":999,\"exists\":false}") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/exists", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/exists", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  /* 2. POST /api/search/radius unfiltered & filtered */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius",
      NULL,
      "{\"query\":[1,0,0],\"maxDistance\":0.45,\"maxResults\":10}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":40") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius",
      NULL,
      "{\"query\":[1,0,0],\"maxDistance\":0.45,\"filters\":{\"group\":\"keep\"},"
      "\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"radius match\"") != NULL);
  free(r.body);

  /* Error cases & boundary validation */
  const char *bad_radius_reqs[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"query\":[1,0,0]}",
      "{\"query\":\"bad\",\"maxDistance\":0.5}",
      "{\"query\":[1,0],\"maxDistance\":0.5}",
      "{\"query\":[1,0,0],\"maxDistance\":null}",
      "{\"query\":[1,0,0],\"maxDistance\":1e40}",
      "{\"query\":[1,0,0],\"maxDistance\":0.5,\"maxResults\":0}",
      "{\"query\":[1,0,0],\"maxDistance\":0.5,\"maxResults\":10001}",
      "{\"query\":[1,0,0],\"maxDistance\":0.5,\"maxResults\":1.5}",
      "{\"query\":[1,0,0],\"maxDistance\":0.5,\"filters\":[{\"bad\":1}]}",
  };
  for (size_t i = 0; i < sizeof(bad_radius_reqs) / sizeof(bad_radius_reqs[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/radius", NULL, bad_radius_reqs[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius",
      NULL,
      "{\"query\":[1,0,0],\"maxDistance\":-0.5,\"maxResults\":5}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius",
      NULL,
      "{\"query\":[1,0,0],\"maxDistance\":0.45,\"limit\":1}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/search/radius", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_head_and_filtered_export(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  uint64_t ids[3] = {10ULL, 20ULL, 30ULL};
  float vecs[9] = {
      1.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.0f, 1.0f
  };
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 3U, 3U, 1U), NBASE_OK);
  nbase_meta_field_t m10 = {"env", {.type = NBASE_META_STRING, .as = {.str = "prod"}}};
  nbase_meta_field_t m20 = {"env", {.type = NBASE_META_STRING, .as = {.str = "dev"}}};
  nbase_meta_field_t m30 = {"env", {.type = NBASE_META_STRING, .as = {.str = "prod"}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, &m10, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, &m20, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 30ULL, &m30, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "prod ten"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.api_key = "secret123";
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. HEAD /health succeeds without auth and returns empty body */
  ASSERT_TRUE(http_req(port, "HEAD", "/health", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  /* 2. HEAD /api/vectors/:id enforces auth and returns 200 / 404 */
  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/10", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 401);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/10", "secret123", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/999", "secret123", NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  /* 3. POST /api/vectors/export with metadata filter and includeVectors=false */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/export",
      "secret123",
      "{\"filters\":{\"env\":\"prod\"},\"includeVectors\":false,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"prod ten\"") != NULL);
  free(r.body);

  /* 4. Unfiltered POST export + error checks */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", "secret123", "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/export",
      "secret123",
      "{\"filters\":[{\"bad\":1}]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/export", "secret123", NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_patch_vector_head_subresources_and_export_ids(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  const uint64_t ids[3] = {10ULL, 20ULL, 30ULL};
  const float vecs[9] = {
      1.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.0f, 1.0f,
  };
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 3U, 3U, 1U), NBASE_OK);
  nbase_meta_field_t m10[2] = {
      {"env", {.type = NBASE_META_STRING, .as = {.str = "prod"}}},
      {"tier", {.type = NBASE_META_INT64, .as = {.i64 = 1}}},
  };
  nbase_meta_field_t m20[1] = {
      {"env", {.type = NBASE_META_STRING, .as = {.str = "staging"}}},
  };
  nbase_meta_field_t m30[1] = {
      {"env", {.type = NBASE_META_STRING, .as = {.str = "prod"}}},
  };
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, m10, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, m20, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 30ULL, m30, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "initial text ten"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. HEAD /api/vectors/:id/metadata and /text */
  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/10/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/999/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/10/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/20/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  /* 2. PATCH /api/vectors/:id partial metadata + text update & preserve untouched keys */
  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/10",
      NULL,
      "{\"metadata\":{\"tier\":2},\"text\":\"patched text ten\"}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/10?includeText=true", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"env\":\"prod\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tier\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"patched text ten\"") != NULL);
  free(r.body);

  /* 3. PATCH vector + clear text via null */
  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/10",
      NULL,
      "{\"vector\":[0.5,0.5,0],\"text\":null}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "HEAD", "/api/vectors/10/text", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  /* PATCH errors: missing id -> 404, empty/bad body -> 400 */
  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/999", NULL, "{\"metadata\":{\"a\":1}}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/10", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/10", NULL, "{\"text\":123}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/abc", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/-1", NULL, "{\"vector\":[1,0,0]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/abc", NULL, "{\"text\":\"x\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/abc", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/10", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/10", NULL, "{bad", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/10", NULL, "{\"vector\":[1,0]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/10", NULL, "{\"vector\":[1,0]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(
      http_req(port, "PATCH", "/api/vectors/10", NULL, "{\"metadata\":{\"nested\":{\"a\":1}}}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 4. Selective POST /api/vectors/export with ids and ids + filters */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/export",
      NULL,
      "{\"ids\":[30,10,999],\"includeMetadata\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":999") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/export",
      NULL,
      "{\"ids\":[20,10],\"filters\":{\"env\":\"prod\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", NULL, "{\"ids\":[\"bad\"]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_text_and_hybrid_batch_search(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  const uint64_t ids[3] = {10ULL, 20ULL, 30ULL};
  const float vecs[9] = {
      1.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.0f, 1.0f,
  };
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 3U, 3U, 1U), NBASE_OK);
  nbase_meta_field_t m10[1] = {{"group", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}}};
  nbase_meta_field_t m20[1] = {{"group", {.type = NBASE_META_STRING, .as = {.str = "beta"}}}};
  nbase_meta_field_t m30[1] = {{"group", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, m10, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, m20, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 30ULL, m30, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "simd vector hnsw kernel"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 20ULL, "bm25 hybrid ranking score"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 30ULL, "wal durability snapshot compact"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. POST /api/search/text/batch (with threads parameter) */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/text/batch",
      NULL,
      "{\"queries\":[\"simd hnsw\",\"wal compact\",\"hybrid bm25\"],"
      "\"k\":2,\"threads\":4,\"filters\":{\"group\":\"alpha\"},\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"simd vector hnsw kernel\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/text/batch",
      NULL,
      "{\"queries\":[\"simd hnsw\"],\"threads\":999}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/search/text/batch", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/text/batch", NULL, "{\"queries\":[123]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_text_batch[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"queries\":[]}",
      "{\"queries\":[\"simd\"],\"k\":0}",
      "{\"queries\":[\"simd\"],\"k\":10001}",
      "{\"queries\":[\"simd\"],\"k\":1.5}",
      "{\"queries\":[\"simd\"],\"threads\":-1}",
      "{\"queries\":[\"simd\"],\"threads\":65}",
      "{\"queries\":[\"simd\"],\"threads\":1.5}",
      "{\"queries\":[\"simd\"],\"filters\":[{\"bad\":1}]}",
  };
  for (size_t i = 0; i < sizeof(bad_text_batch) / sizeof(bad_text_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/text/batch", NULL, bad_text_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/text/batch", NULL, "{\"queries\":[\"\",\"missingterm\"],\"k\":2,\"threads\":0}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL && strstr(r.body, "\"results\":[[],[]]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/text/batch", NULL, "{\"queries\":[\"simd hnsw\"],\"k\":2,\"threads\":64}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  free(r.body);

  /* 2. POST /api/search/hybrid/batch (mixed + uniform parallel fast path) */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":["
      "{\"query\":[1,0,0],\"text\":\"simd\"},"
      "{\"query\":[0,1,0]},"
      "{\"text\":\"durability\"}"
      "],\"k\":2,\"alpha\":0.5,\"rrfK\":60,\"includeVectors\":true,\"includeMetadata\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":["
      "{\"query\":[1,0,0],\"text\":\"simd\"},"
      "{\"query\":[0,0,1],\"text\":\"hybrid\"}"
      "],\"k\":2,\"threads\":2,\"alpha\":0.5,\"rrfK\":60}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/search/hybrid/batch", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/hybrid/batch", NULL, "{\"queries\":[{}]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_hybrid_batch[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"queries\":[]}",
      "{\"queries\":[\"\"]}",
      "{\"queries\":[{\"text\":\"simd\"}],\"k\":0}",
      "{\"queries\":[{\"text\":\"simd\"}],\"k\":10001}",
      "{\"queries\":[{\"text\":\"simd\"}],\"k\":1.5}",
      "{\"queries\":[{\"text\":\"simd\"}],\"alpha\":-0.1}",
      "{\"queries\":[{\"text\":\"simd\"}],\"alpha\":1.1}",
      "{\"queries\":[{\"text\":\"simd\"}],\"alpha\":\"bad\"}",
      "{\"queries\":[{\"text\":\"simd\"}],\"rrfK\":0}",
      "{\"queries\":[{\"text\":\"simd\"}],\"rrfK\":-5}",
      "{\"queries\":[{\"text\":\"simd\"}],\"rrfK\":\"bad\"}",
      "{\"queries\":[{\"text\":\"simd\"}],\"threads\":-1}",
      "{\"queries\":[{\"text\":\"simd\"}],\"threads\":65}",
      "{\"queries\":[{\"text\":\"simd\"}],\"threads\":1.5}",
      "{\"queries\":[{\"text\":\"simd\"}],\"filters\":[{\"bad\":1}]}",
      "{\"queries\":[{\"query\":[1,0,0],\"text\":123}]}",
      "{\"queries\":[{\"query\":[1,0],\"text\":\"simd\"}]}",
  };
  for (size_t i = 0; i < sizeof(bad_hybrid_batch) / sizeof(bad_hybrid_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/hybrid/batch", NULL, bad_hybrid_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":[{\"query\":[1,0,0],\"text\":\"simd\"},{\"query\":[0,0,1],\"text\":\"hybrid\"}],"
      "\"k\":2,\"alpha\":0.0,\"threads\":0}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL && strstr(r.body, "\"id\":10") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":[{\"query\":[1,0,0],\"text\":\"simd\"},{\"query\":[0,0,1],\"text\":\"hybrid\"}],"
      "\"k\":2,\"alpha\":1.0,\"threads\":64}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL && strstr(r.body, "\"id\":30") != NULL);
  free(r.body);

  /* 2b. POST /api/search/batch with includeMetadata/includeVectors/includeText flags */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0],[0,0,1]],\"k\":1,"
      "\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"success\":true,\"results\":[[") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"simd vector hnsw kernel\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0]],\"k\":1,\"includeVectors\":\"yes\"}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 3. DELETE /api/vectors/text & POST /api/vectors/text/delete */
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/text", NULL, "{\"ids\":[10]}", &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/text", NULL, "{\"ids\":[20,999]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/text/delete", NULL, "{\"ids\":[30]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/text/batch",
      NULL,
      "{\"queries\":[\"hybrid bm25\"],\"k\":2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") == NULL);
  free(r.body);

  /* 4. DELETE /api/vectors/metadata & POST /api/vectors/metadata/delete */
  ASSERT_TRUE(http_req(port, "PUT", "/api/vectors/metadata", NULL, "{\"ids\":[10]}", &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/metadata", NULL, "{\"ids\":[10,999]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/metadata/delete", NULL, "{\"ids\":[30]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/count",
      NULL,
      "{\"filters\":{\"group\":\"alpha\"}}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_attr_batch_get_and_include_defaults(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[3] = {1.0f, 0.0f, 0.0f};
  float v2[3] = {0.0f, 1.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 10ULL, v1, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 20ULL, v2, 3U), NBASE_OK);

  nbase_meta_field_t m1 = {"grp", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, &m1, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "batch attr text"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* POST /api/vectors/metadata/get */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/metadata/get", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/metadata/get", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/metadata/get", NULL, "{\"ids\":\"bad\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/metadata/get", NULL, "{\"ids\":[10,999,20]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10,\"found\":true,\"metadata\":{\"grp\":\"alpha\"}") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":999,\"found\":false,\"metadata\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20,\"found\":true,\"metadata\":{}") != NULL);
  free(r.body);

  /* POST /api/vectors/text/get */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/text/get", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/text/get", NULL, "{\"ids\":\"bad\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/text/get", NULL, "{\"ids\":[10,20,999]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10,\"found\":true,\"text\":\"batch attr text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20,\"found\":false,\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":999,\"found\":false,\"text\":null") != NULL);
  free(r.body);

  /* Verify refactored parse_include_flags preserves defaults on /api/vectors/get */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/get", NULL, "{\"ids\":[10]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/get", NULL, "{\"ids\":[10],\"includeText\":\"bad\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Additional boundary checks for metadata/text batch get & delete endpoints */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/text/get", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/metadata/delete", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/text/delete", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/metadata/delete", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/metadata", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/text/delete", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/vectors/text", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"deleted\":0") != NULL);
  free(r.body);

  const char *bad_attr_ids[] = {"{bad", "[1]", "{}", "{\"ids\":[\"abc\"]}"};
  const char *attr_endpoints[] = {
      "/api/vectors/metadata/get",
      "/api/vectors/text/get",
      "/api/vectors/metadata/delete",
      "/api/vectors/text/delete"};
  for (size_t e = 0U; e < sizeof(attr_endpoints) / sizeof(attr_endpoints[0]); e++) {
    for (size_t i = 0U; i < sizeof(bad_attr_ids) / sizeof(bad_attr_ids[0]); i++) {
      ASSERT_TRUE(http_req(port, "POST", attr_endpoints[e], NULL, bad_attr_ids[i], &r));
      ASSERT_EQ_I64(r.status, 400);
      free(r.body);
    }
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_patch_batch_and_text_get_edges(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.seed = 4117ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[3] = {1.0f, 0.0f, 0.0f};
  float v2[3] = {0.0f, 1.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 10ULL, v1, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 20ULL, v2, 3U), NBASE_OK);

  nbase_meta_field_t m1[2] = {
      {"grp", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}},
      {"ver", {.type = NBASE_META_INT64, .as = {.i64 = 1}}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, m1, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "initial text ten"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/patch", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/patch", NULL, "{\"items\":[]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/patch", NULL, "{\"items\":[{\"id\":10}]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/patch",
      NULL,
      "{\"items\":[{\"id\":10,\"vector\":[1.0,2.0]}]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_patch_batch[] = {
      "{bad",
      "[1]",
      "{}",
      "{\"items\":[{\"id\":10,\"text\":123}]}",
      "{\"items\":[{\"id\":10,\"metadata\":{\"nested\":{\"a\":1}}}]}",
  };
  for (size_t i = 0; i < sizeof(bad_patch_batch) / sizeof(bad_patch_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "PATCH", "/api/vectors/patch", NULL, bad_patch_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  /* Atomic validation: 2nd item missing ID -> 404 and 1st item remains untouched. */
  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/patch",
      NULL,
      "{\"items\":[{\"id\":10,\"text\":\"should not apply\"},{\"id\":999,\"text\":\"missing\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  char check_buf[64];
  size_t check_len = 0U;
  ASSERT_STATUS(nbase_get_text(db, 10ULL, check_buf, sizeof(check_buf), &check_len), NBASE_OK);
  ASSERT_TRUE(strcmp(check_buf, "initial text ten") == 0);

  /* Valid PATCH /api/vectors/patch + POST /api/vectors/patch */
  ASSERT_TRUE(http_req(
      port,
      "PATCH",
      "/api/vectors/patch",
      NULL,
      "{\"items\":[{\"id\":10,\"metadata\":{\"ver\":2},\"text\":null},"
      "{\"id\":20,\"vector\":[0.5,0.5,0.0],\"metadata\":{\"tag\":\"patched\"},\"text\":\"twenty updated\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"patched\":2") != NULL);
  free(r.body);

  ASSERT_STATUS(nbase_get_text(db, 10ULL, NULL, 0U, &check_len), NBASE_ERR_NOT_FOUND);
  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(db, 10ULL, "grp", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(sbuf, "alpha") == 0);
  ASSERT_STATUS(nbase_get_meta(db, 10ULL, "ver", &mv, NULL, 0U), NBASE_OK);
  ASSERT_EQ_I64(mv.as.i64, 2);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/patch",
      NULL,
      "{\"items\":[{\"id\":10,\"text\":\"restored ten\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"patched\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/text/get",
      NULL,
      "{\"ids\":[20,999,10,20]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":20,\"found\":true,\"text\":\"twenty updated\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":999,\"found\":false,\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10,\"found\":true,\"text\":\"restored ten\"") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_search_similar_batch_and_enrich(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.seed = 4518ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[3] = {1.0f, 0.0f, 0.0f};
  float v2[3] = {0.9f, 0.1f, 0.0f};
  float v3[3] = {0.0f, 1.0f, 0.0f};
  float v4[3] = {0.1f, 0.9f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 10ULL, v1, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 20ULL, v2, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 30ULL, v3, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 40ULL, v4, 3U), NBASE_OK);

  nbase_meta_field_t ma = {"grp", {.type = NBASE_META_STRING, .as = {.str = "x"}}};
  nbase_meta_field_t mb = {"grp", {.type = NBASE_META_STRING, .as = {.str = "y"}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, &ma, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, &ma, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 30ULL, &mb, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 20ULL, "doc twenty text"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 40ULL, "doc forty text"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "GET", "/api/search/similar", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/similar", NULL, "{\"ids\":[]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/similar", NULL, "{\"ids\":[\"bad\"]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/similar", NULL, "{\"ids\":[10,999]}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[10,30],\"k\":2,\"includeVectors\":true,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"doc twenty text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"doc forty text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"grp\":\"x\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[10],\"k\":3,\"filters\":[{\"key\":\"grp\",\"op\":\"eq\",\"value\":\"x\"}],\"includeMetadata\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") == NULL);
  free(r.body);

  /* Batch-enriched GET /api/vectors & POST /api/search/metadata */
  ASSERT_TRUE(http_req(
      port,
      "GET",
      "/api/vectors?offset=0&limit=5&includeVectors=true&includeMetadata=true&includeText=true",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"doc twenty text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"doc forty text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      NULL,
      "{\"filters\":[{\"key\":\"grp\",\"op\":\"eq\",\"value\":\"x\"}],\"limit\":10,\"includeVectors\":true,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"doc twenty text\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_batch_text_get_export_and_rerank_enrich(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[3] = {1.0f, 0.0f, 0.0f};
  float v2[3] = {0.0f, 1.0f, 0.0f};
  float v3[3] = {0.0f, 0.0f, 1.0f};
  ASSERT_STATUS(nbase_add(db, 10ULL, v1, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 20ULL, v2, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 30ULL, v3, 3U), NBASE_OK);

  nbase_meta_field_t m10 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}};
  nbase_meta_field_t m20 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "beta"}}};
  ASSERT_STATUS(nbase_set_meta(db, 10ULL, &m10, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 20ULL, &m20, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 10ULL, "batch text ten"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 30ULL, "batch text thirty"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. POST /api/vectors/get with includeText:true across present text, missing text, and missing id */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/get",
      NULL,
      "{\"ids\":[10,20,999,30],\"includeVectors\":true,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"foundCount\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10,\"found\":true") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"batch text ten\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"batch text thirty\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "{\"id\":999,\"found\":false}") != NULL);
  free(r.body);

  /* 2. GET /api/vectors/export?includeText=true omits text field on id 20 (no text), includes on 10 & 30 */
  ASSERT_TRUE(http_req(
      port,
      "GET",
      "/api/vectors/export?includeVectors=false&includeMetadata=false&includeText=true",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":10,\"text\":\"batch text ten\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "{\"id\":20}\n") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30,\"text\":\"batch text thirty\"") != NULL);
  free(r.body);

  /* 3. POST /api/rerank with batch enrichment (present & absent text/meta) + 404 on unknown id */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":4,\"includeVectors\":true,\"includeMetadata\":true,\"includeText\":true,"
      "\"candidates\":[{\"id\":10,\"distance\":0.1},{\"id\":20,\"distance\":0.2},{\"id\":30,\"distance\":0.3}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"batch text ten\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"batch text thirty\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,\"includeVectors\":true,\"candidates\":[{\"id\":10,\"distance\":0.1},{\"id\":999,\"distance\":0.3}]}",
      &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_similar_batch_threads_and_2d_enrich(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.9f, 0.1f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v4[4] = {0.0f, 0.9f, 0.1f, 0.0f};
  float v5[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  float v6[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 4ULL, v4, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 5ULL, v5, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 6ULL, v6, 4U), NBASE_OK);

  for (uint64_t id = 1ULL; id <= 6ULL; id++) {
    nbase_meta_field_t m = {"grp", {.type = NBASE_META_STRING, .as = {.str = (id <= 3ULL) ? "a" : "b"}}};
    ASSERT_STATUS(nbase_set_meta(db, id, &m, 1U), NBASE_OK);
  }
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "doc one"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 3ULL, "doc three"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 5ULL, "doc five"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. POST /api/search/similar with threads + 2D enrichment across mixed text/null */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[1,4,6],\"k\":2,\"threads\":4,\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[0.899999976,0.100000001,0,0]") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{\"grp\":\"b\"}") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc three\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  free(r.body);

  /* Invalid threads validation on /api/search/similar */
  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1],\"k\":2,\"threads\":-1}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1],\"k\":2,\"threads\":65}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 2. Ragged 2D enrichment across /api/search/batch */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"k\":2,\"maxDistance\":0.5,\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[0,0,0,1]") != NULL);
  free(r.body);

  /* 3. Ragged 2D enrichment across /api/search/text/batch (row 0 hit, row 1 empty) */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/text/batch",
      NULL,
      "{\"queries\":[\"doc one\",\"missing_token_xyz\"],\"k\":2,\"threads\":2,\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[1,0,0,0]") != NULL);
  ASSERT_TRUE(strstr(r.body, ",[]]}") != NULL);
  free(r.body);

  /* 4. 2D enrichment across /api/search/hybrid/batch */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":[{\"query\":[1,0,0,0],\"text\":\"one\"},{\"query\":[0,0,0,1],\"text\":\"five\"}],\"k\":2,\"threads\":2,\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc five\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_radius_batch_and_search_batch_max_distance(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.9f, 0.1f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v4[4] = {0.0f, 0.0f, 0.9f, 0.1f};
  float v5[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 4ULL, v4, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 5ULL, v5, 4U), NBASE_OK);

  for (uint64_t id = 1ULL; id <= 5ULL; id++) {
    nbase_meta_field_t m = {"grp", {.type = NBASE_META_STRING, .as = {.str = (id <= 2ULL) ? "near" : "far"}}};
    ASSERT_STATUS(nbase_set_meta(db, id, &m, 1U), NBASE_OK);
  }
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "doc one"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 5ULL, "doc five"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. POST /api/search/radius/batch with maxDistance + threads + 2D enrichment */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"maxDistance\":0.25,\"maxResults\":4,\"threads\":2,\"includeMetadata\":true,\"includeVectors\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":5") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":null") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[0.899999976,0.100000001,0,0]") != NULL);
  free(r.body);

  /* Method 405 and invalid maxDistance 400 checks */
  ASSERT_TRUE(http_req(port, "GET", "/api/search/radius/batch", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/search/radius/batch", NULL, "{\"queries\":[[1,0,0,0]]}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":\"bad\"}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_radius_batch_reqs[] = {
      "{bad",
      "[1]",
      "{\"queries\":[],\"maxDistance\":0.25}",
      "{\"queries\":[[1,0]],\"maxDistance\":0.25}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":1e40}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"maxResults\":0}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"maxResults\":10001}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"maxResults\":1.5}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"threads\":-1}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"threads\":65}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"threads\":1.5}",
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.25,\"filters\":[{\"bad\":1}]}",
  };
  for (size_t i = 0; i < sizeof(bad_radius_batch_reqs) / sizeof(bad_radius_batch_reqs[0]); i++) {
    ASSERT_TRUE(
        http_req(port, "POST", "/api/search/radius/batch", NULL, bad_radius_batch_reqs[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"maxDistance\":0.25,\"limit\":2,\"threads\":0}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL && strstr(r.body, "\"id\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"maxDistance\":0.25,\"limit\":2,\"threads\":64}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"queryCount\":2") != NULL && strstr(r.body, "\"id\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"maxDistance\":-0.5,\"maxResults\":4}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[[],[]]") != NULL);
  free(r.body);

  /* 2. POST /api/search/batch with optional maxDistance */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0,0],[0,0,0,1]],\"k\":4,\"maxDistance\":0.25,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":5") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"doc five\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0,0]],\"k\":2,\"maxDistance\":\"oops\"}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_similar_max_distance(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.2f, 0.0f, 0.0f, 0.0f};
  float v3[4] = {0.6f, 0.0f, 0.0f, 0.0f};
  float v4[4] = {2.0f, 0.0f, 0.0f, 0.0f};
  float v5[4] = {2.1f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 4ULL, v4, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 5ULL, v5, 4U), NBASE_OK);

  nbase_meta_field_t m2 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "close-two"}}};
  nbase_meta_field_t m4 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "close-four"}}};
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &m2, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 4ULL, &m4, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "second doc"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 4ULL, "fourth doc"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. GET /api/vectors/:id/similar?maxDistance=... */
  ASSERT_TRUE(http_req(
      port,
      "GET",
      "/api/vectors/1/similar?k=4&maxDistance=0.3&includeMetadata=true&includeText=true",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":4") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"tag\":\"close-two\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"second doc\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/similar?maxDistance=oops", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/similar?maxDistance=NaN", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 2. POST /api/vectors/:id/similar with maxDistance */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/1/similar",
      NULL,
      "{\"k\":4,\"maxDistance\":0.3,\"includeVectors\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":[0.200000003,0,0,0]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/1/similar", NULL, "{\"maxDistance\":\"bad\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 3. POST /api/search/similar with maxDistance */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[1,5],\"k\":4,\"maxDistance\":0.3,\"includeMetadata\":true,\"includeText\":true}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":5") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"fourth doc\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1],\"maxDistance\":null}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Parallel threads + maxDistance + single-lock 404 check */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[1,5],\"k\":4,\"maxDistance\":0.3,\"threads\":2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1,999],\"k\":4,\"maxDistance\":0.3}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  /* 4. Additional GET/POST /api/vectors/:id/similar & POST /api/search/similar boundaries */
  const char *bad_get_similar[] = {
      "/api/vectors/1/similar?k=0",
      "/api/vectors/1/similar?k=10001",
      "/api/vectors/1/similar?k=abc",
      "/api/vectors/1/similar?maxDistance=",
      "/api/vectors/1/similar?maxDistance=Infinity",
      "/api/vectors/1/similar?maxDistance=-Infinity",
      "/api/vectors/1/similar?maxDistance=1e40",
  };
  for (size_t i = 0; i < sizeof(bad_get_similar) / sizeof(bad_get_similar[0]); i++) {
    ASSERT_TRUE(http_req(port, "GET", bad_get_similar[i], NULL, NULL, &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/999/similar?k=4&maxDistance=0.3", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/similar?k=4&maxDistance=-0.5", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/1/similar?k=4&maxDistance=0", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  const char *bad_post_similar_single[] = {
      "{bad",
      "[1]",
      "{\"k\":0}",
      "{\"k\":10001}",
      "{\"k\":1.5}",
      "{\"filters\":[{\"bad\":1}]}",
      "{\"maxDistance\":null}",
  };
  for (size_t i = 0; i < sizeof(bad_post_similar_single) / sizeof(bad_post_similar_single[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/1/similar", NULL, bad_post_similar_single[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/999/similar", NULL, "{\"k\":4,\"maxDistance\":0.3}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/1/similar", NULL, "{\"k\":4,\"maxDistance\":-0.5}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  const char *bad_post_similar_batch[] = {
      "{bad",
      "[1]",
      "{\"ids\":[1],\"k\":0}",
      "{\"ids\":[1],\"k\":10001}",
      "{\"ids\":[1],\"k\":1.5}",
      "{\"ids\":[1],\"threads\":1.5}",
      "{\"ids\":[1],\"filters\":[{\"bad\":1}]}",
  };
  for (size_t i = 0; i < sizeof(bad_post_similar_batch) / sizeof(bad_post_similar_batch[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/similar", NULL, bad_post_similar_batch[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1,5],\"k\":4,\"maxDistance\":0.3,\"threads\":0}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL && strstr(r.body, "\"id\":4") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1,5],\"k\":4,\"maxDistance\":0.3,\"threads\":64}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL && strstr(r.body, "\"id\":4") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/search/similar", NULL, "{\"ids\":[1,5],\"k\":4,\"maxDistance\":-0.5}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"results\":[[],[]]") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/search/similar", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_search_metadata_pagination(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  const uint64_t ids[5] = {40ULL, 10ULL, 50ULL, 20ULL, 30ULL};
  float v[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  for (uint32_t i = 0U; i < 5U; i++) {
    v[0] = (float)(i + 1U);
    ASSERT_STATUS(nbase_add(db, ids[i], v, 4U), NBASE_OK);
    nbase_meta_field_t f;
    f.key = "env";
    f.value.type = NBASE_META_STRING;
    f.value.as.str = (ids[i] == 50ULL) ? "dev" : "prod";
    ASSERT_STATUS(nbase_set_meta(db, ids[i], &f, 1U), NBASE_OK);
  }

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      NULL,
      "{\"filters\":{\"env\":\"prod\"},\"offset\":1,\"limit\":2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"offset\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"limit\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":20") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":30") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":10") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":40") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      NULL,
      "{\"filters\":{\"env\":\"prod\"},\"offset\":4,\"limit\":2}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"offset\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":0") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"results\":[]") != NULL);
  free(r.body);

  ASSERT_TRUE(
      http_req(port, "POST", "/api/search/metadata", NULL, "{\"offset\":-1}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(
      http_req(port, "POST", "/api/search/metadata", NULL, "{\"offset\":\"bad\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  const char *bad_meta_search[] = {
      "{bad",
      "[1]",
      "{\"limit\":0}",
      "{\"limit\":10001}",
      "{\"limit\":1.5}",
      "{\"filters\":[{\"bad\":1}]}",
      "{\"includeMetadata\":\"bad\"}",
  };
  for (size_t i = 0; i < sizeof(bad_meta_search) / sizeof(bad_meta_search[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/search/metadata", NULL, bad_meta_search[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(port, "POST", "/api/search/metadata", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":5") != NULL && strstr(r.body, "\"limit\":100") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/search/metadata", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_meta_prefix_suffix_filters(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  const float v[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  const char *keys[3] = {"user:alice:admin", "user:bob:member", "team:core:admin"};
  for (uint64_t i = 1ULL; i <= 3ULL; i++) {
    ASSERT_STATUS(nbase_add(db, i, v, 4U), NBASE_OK);
    nbase_meta_field_t f = {"role", {.type = NBASE_META_STRING, .as = {.str = keys[i - 1ULL]}}};
    ASSERT_STATUS(nbase_set_meta(db, i, &f, 1U), NBASE_OK);
  }

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  http_resp_t r;
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      NULL,
      "{\"filters\":[{\"key\":\"role\",\"op\":\"prefix\",\"value\":\"user:\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/metadata",
      NULL,
      "{\"filters\":[{\"key\":\"role\",\"op\":\"endsWith\",\"value\":\":admin\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":3") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search",
      NULL,
      "{\"query\":[1,0,0,0],\"k\":5,\"filters\":[{\"key\":\"role\",\"op\":\"startsWith\",\"value\":\"user:b\"}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_include_flags_toggles_and_validation(void) {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.9f, 0.1f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, 4U), NBASE_OK);

  for (uint64_t id = 1ULL; id <= 3ULL; id++) {
    nbase_meta_field_t m = {"grp", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}};
    ASSERT_STATUS(nbase_set_meta(db, id, &m, 1U), NBASE_OK);
  }
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "alpha doc one"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "alpha doc two"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 3ULL, "beta doc three"), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;

  /* 1. POST /api/rerank independent metadata/text/vector toggles + 400 validation */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,\"includeMetadata\":false,\"includeText\":true,\"includeVectors\":false,"
      "\"candidates\":[{\"id\":1,\"distance\":0.1},{\"id\":2,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"alpha doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,\"includeMetadata\":true,\"includeText\":false,\"includeVectors\":false,"
      "\"candidates\":[{\"id\":1,\"distance\":0.1},{\"id\":2,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{\"grp\":\"alpha\"}") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,\"includeMetadata\":false,\"includeText\":false,\"includeVectors\":false,"
      "\"candidates\":[{\"id\":1,\"distance\":0.1},{\"id\":2,\"distance\":0.2}]}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/rerank",
      NULL,
      "{\"method\":\"standard\",\"k\":2,\"includeMetadata\":\"no\",\"candidates\":[{\"id\":1,\"distance\":0.1}]}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 2. Batch endpoints: all-false and independent toggles + 400 non-boolean checks */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/batch",
      NULL,
      "{\"queries\":[[1,0,0,0]],\"k\":2,\"includeMetadata\":true,\"includeText\":false,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{\"grp\":\"alpha\"}") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/radius/batch",
      NULL,
      "{\"queries\":[[1,0,0,0]],\"maxDistance\":0.5,\"maxResults\":2,\"includeMetadata\":false,\"includeText\":false,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/text/batch",
      NULL,
      "{\"queries\":[\"alpha doc\"],\"k\":2,\"includeMetadata\":false,\"includeText\":false,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":[{\"query\":[1,0,0,0],\"text\":\"alpha\"}],\"k\":2,\"includeMetadata\":false,\"includeText\":true,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"text\":\"alpha doc one\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/hybrid/batch",
      NULL,
      "{\"queries\":[{\"query\":[1,0,0,0],\"text\":\"alpha\"}],\"k\":2,\"includeText\":123}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* 3. Similar endpoints: independent toggles + 400 non-boolean checks */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[1],\"k\":2,\"includeMetadata\":true,\"includeText\":false,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":{\"grp\":\"alpha\"}") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/1/similar",
      NULL,
      "{\"k\":2,\"includeMetadata\":false,\"includeText\":false,\"includeVectors\":false}",
      &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"metadata\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"text\":") == NULL);
  ASSERT_TRUE(strstr(r.body, "\"vector\":") == NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/search/similar",
      NULL,
      "{\"ids\":[1],\"k\":2,\"includeMetadata\":\"bad\"}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_import_export_edge_cases(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  cfg.enable_hnsw = false;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  /* 1. Export on empty DB (GET and POST unfiltered / filtered) returns 200 with empty NDJSON body. */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/export", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port, "POST", "/api/vectors/export", NULL, "{\"filters\":{\"env\":\"prod\"}}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_EQ_U64(r.body_len, 0ULL);
  free(r.body);

  /* 2. Whitespace-only NDJSON import succeeds with imported=0 and keeps DB empty. */
  ASSERT_TRUE(http_req(port, "POST", "/api/vectors/import", NULL, "  \r\n\t \n", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"imported\":0") != NULL);
  free(r.body);

  /* 3. Import validation / preflight rejections must not partially write records. */
  const struct {
    const char *path;
    const char *body;
    int expected_status;
  } bad_imports[] = {
      {"/api/vectors/import?threads=65", "{\"id\":1,\"vector\":[1,0,0]}\n", 400},
      {"/api/vectors/import?threads=abc", "{\"id\":1,\"vector\":[1,0,0]}\n", 400},
      {"/api/vectors/import", "[1,2,3]\n", 400},
      {"/api/vectors/import", "{\"vector\":[1,0,0]}\n", 400},
      {"/api/vectors/import", "{\"id\":-1,\"vector\":[1,0,0]}\n", 400},
      {"/api/vectors/import", "{\"id\":1,\"vector\":[1,0,0],\"text\":123}\n", 400},
      {"/api/vectors/import", "{\"id\":1,\"vector\":[1,0]}\n", 400},
      {"/api/vectors/import",
       "{\"id\":1,\"vector\":[1,0,0]}\n"
       "{\"id\":2,\"vector\":[0,1,0],\"metadata\":{\"nested\":{\"a\":1}}}\n",
       400},
      {"/api/vectors/import",
       "{\"id\":1,\"vector\":[1,0,0]}\n"
       "{\"id\":1,\"vector\":[0,1,0]}\n",
       409},
  };
  for (size_t i = 0; i < sizeof(bad_imports) / sizeof(bad_imports[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", bad_imports[i].path, NULL, bad_imports[i].body, &r));
    ASSERT_EQ_I64(r.status, bad_imports[i].expected_status);
    free(r.body);
  }
  uint64_t cnt = 99ULL;
  ASSERT_STATUS(nbase_count(db, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 0ULL);

  /* 4. Valid threaded import + non-upsert conflict against existing ID leaves DB intact. */
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/import?threads=2",
      NULL,
      "{\"id\":10,\"vector\":[1,0,0],\"metadata\":{\"env\":\"prod\"}}\n"
      "{\"id\":20,\"vector\":[0,1,0],\"metadata\":{\"env\":\"dev\"}}\n",
      &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"imported\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/vectors/import",
      NULL,
      "{\"id\":99,\"vector\":[0,0,1]}\n"
      "{\"id\":10,\"vector\":[1,0,0]}\n",
      &r));
  ASSERT_EQ_I64(r.status, 409);
  free(r.body);
  ASSERT_TRUE(!nbase_contains(db, 99ULL));
  ASSERT_STATUS(nbase_count(db, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 2ULL);

  /* 5. Populated export 0-match filter/ids & validation errors (400). */
  const char *zero_exports[] = {
      "{\"filters\":{\"env\":\"staging\"}}",
      "{\"ids\":[999,1000]}",
      "{\"ids\":[20],\"filters\":{\"env\":\"prod\"}}",
  };
  for (size_t i = 0; i < sizeof(zero_exports) / sizeof(zero_exports[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", NULL, zero_exports[i], &r));
    ASSERT_EQ_I64(r.status, 200);
    ASSERT_EQ_U64(r.body_len, 0ULL);
    free(r.body);
  }

  const char *bad_exports[] = {
      "{bad",
      "[1,2]",
      "{\"includeVectors\":\"yes\"}",
      "{\"includeMetadata\":123}",
      "{\"includeText\":\"bad\"}",
  };
  for (size_t i = 0; i < sizeof(bad_exports) / sizeof(bad_exports[0]); i++) {
    ASSERT_TRUE(http_req(port, "POST", "/api/vectors/export", NULL, bad_exports[i], &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_collections_lru_and_lazy_reload(void) {
  char tmpdir[256];
  ASSERT_TRUE(test_make_tmpdir(tmpdir, sizeof(tmpdir)));

  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, tmpdir), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = tmpdir;
  hcfg.max_active_collections = 1U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;

  /* Create c1 (dim=4) and insert 1 vector */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL, "{\"name\":\"c1\",\"dim\":4,\"metric\":\"cosine\"}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/c1/vectors", NULL,
                       "{\"id\":10,\"vector\":[1,0,0,0],\"text\":\"hello c1\"}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  /* Create c2 (dim=2) -> evicts c1 because max_active_collections == 1 */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL, "{\"name\":\"c2\",\"dim\":2,\"metric\":\"euclidean\"}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/c2/vectors", NULL,
                       "{\"id\":20,\"vector\":[0.5,0.5],\"text\":\"hello c2\"}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  /* c1 is unloaded while keeping its cached dim/count metadata */
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c1", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"loaded\":false") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"dim\":4") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"loaded\":true") != NULL);
  free(r.body);

  /* Reading c1 lazily reloads it and evicts c2 */
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c1/vectors/10?includeText=true", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "hello c1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c1", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"loaded\":true") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"loaded\":false") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"dim\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  free(r.body);

  /* Delete unloaded collection c2 cleanly */
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/c2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/c2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  /* default cannot be deleted */
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/default", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
  test_rm_rf(tmpdir);
}

static void test_http_server_embedded_studio(void) {
  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.api_key = "emb-secret";
  const char *env_studio = getenv("NBASE_STUDIO_DIR");
  hcfg.studio_dir = (env_studio && env_studio[0] != '\0') ? env_studio : "studio";
  char idx_path[512];
  snprintf(idx_path, sizeof(idx_path), "%s/index.html", hcfg.studio_dir);
  FILE *fp_chk = fopen(idx_path, "rb");
  if (!fp_chk) {
    nbase_close(db);
    return; /* External studio/ assets not present in current working directory */
  }
  fclose(fp_chk);
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "GET", "/", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "nbase Studio") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/app.js", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/style.css", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/favicon.png", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/logo.svg", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "<svg") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/fonts/Prompt-Regular.ttf", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/fonts/Prompt-Bold.ttf", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 401);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections", "emb-secret", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"default\"") != NULL);
  free(r.body);

  /* API endpoints remain protected by Bearer auth */
  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/count", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 401);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/vectors/count", "emb-secret", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"count\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/metrics", "emb-secret", NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "nbase_") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/search/text", "emb-secret", "{\"query\":\"\"}", &r));
  ASSERT_TRUE(r.status == 200 || r.status == 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/does-not-exist", "emb-secret", NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  ASSERT_TRUE(http_req(port, "OPTIONS", "/api/vectors", NULL, NULL, &r));
  ASSERT_TRUE(r.status == 204 || r.status == 200);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
}

static void test_http_server_secondary_collection_fast_wal_bg_rebuild(void) {
  char tmpdir[256];
  ASSERT_TRUE(test_make_tmpdir(tmpdir, sizeof(tmpdir)));

  /* Seed default DB and a secondary collection under collections/sec with >= 4 MiB dirty WAL */
  nbase_config_t def_cfg = nbase_config_default(4U);
  nbase_db_t *def_db = NULL;
  ASSERT_STATUS(nbase_create(&def_cfg, &def_db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(def_db, tmpdir), NBASE_OK);
  nbase_close(def_db);
  def_db = NULL;

  char cols_dir[300];
  char sec_dir[320];
  snprintf(cols_dir, sizeof(cols_dir), "%s/collections", tmpdir);
  snprintf(sec_dir, sizeof(sec_dir), "%s/sec", cols_dir);
  ASSERT_TRUE(mkdir(cols_dir, 0755) == 0);
  ASSERT_TRUE(mkdir(sec_dir, 0755) == 0);

  const uint32_t dim = 1024U;
  const uint32_t n_unique = 16U;
  const uint32_t reps = 66U; /* 66 * 16 * 4KiB > 4 MiB WAL */
  nbase_config_t sec_cfg = nbase_config_default(dim);
  nbase_db_t *sec_db = NULL;
  ASSERT_STATUS(nbase_create(&sec_cfg, &sec_db), NBASE_OK);
  float *vecs = calloc((size_t)n_unique * dim, sizeof(float));
  uint64_t *ids = calloc(n_unique, sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  for (uint32_t i = 0U; i < n_unique; i++) {
    ids[i] = (uint64_t)i + 1ULL;
    vecs[(size_t)i * dim + (size_t)i] = 1.0f;
  }
  ASSERT_STATUS(nbase_wal_enable(sec_db, sec_dir), NBASE_OK);
  ASSERT_STATUS(nbase_upsert_batch(sec_db, ids, vecs, 4U, dim, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_wal_checkpoint(sec_db), NBASE_OK);
  for (uint32_t r_idx = 0U; r_idx < reps; r_idx++) {
    ASSERT_STATUS(nbase_upsert_batch(sec_db, ids, vecs, n_unique, dim, 2U), NBASE_OK);
  }
  nbase_close(sec_db);
  sec_db = NULL;

  /* Start HTTP server: coll_load_existing opens 'sec' fast & schedules bg_rebuild_loop */
  nbase_db_t *open_def = NULL;
  bool dummy_rb = false;
  ASSERT_STATUS(nbase_open_wal_fast(tmpdir, &open_def, &dummy_rb), NBASE_OK);
  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = tmpdir;
  hcfg.max_active_collections = 4U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(open_def, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port != 0U);

  http_resp_t r;
  bool rebuilt = false;
  struct timespec nap = {0, 10000000L}; /* 10ms */
  for (int attempt = 0; attempt < 200; attempt++) {
    ASSERT_TRUE(http_req(port, "GET", "/api/collections/sec/stats", NULL, NULL, &r));
    ASSERT_EQ_I64(r.status, 200);
    ASSERT_TRUE(strstr(r.body, "\"active_vectors\":16") != NULL);
    if (strstr(r.body, "\"hnsw_active_nodes\":16") != NULL) {
      free(r.body);
      rebuilt = true;
      break;
    }
    free(r.body);
    nanosleep(&nap, NULL);
  }
  ASSERT_TRUE(rebuilt);

  /* Search on secondary collection using HNSW returns ID 16 cleanly */
  size_t qcap = 8192U;
  char *qjson = malloc(qcap);
  ASSERT_TRUE(qjson != NULL);
  size_t off = (size_t)snprintf(qjson, qcap, "{\"query\":[");
  for (uint32_t d = 0U; d < dim; d++) {
    off += (size_t)snprintf(qjson + off, qcap - off, "%s%s", d > 0U ? "," : "", d == n_unique - 1U ? "1" : "0");
  }
  snprintf(qjson + off, qcap - off, "],\"k\":1,\"mode\":\"hnsw\"}");
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/sec/search", NULL, qjson, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":16") != NULL);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(open_def);
  free(qjson);
  free(vecs);
  free(ids);
  test_rm_rf(tmpdir);
}

static void test_http_server_ef_construction_and_rebuild(void) {
  char tmpdir[256];
  ASSERT_TRUE(test_make_tmpdir(tmpdir, sizeof(tmpdir)));

  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_COSINE;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, tmpdir), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = tmpdir;

  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "GET", "/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":200") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"fast\",\"dim\":4,\"metric\":\"cosine\",\"efConstruction\":80}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/fast/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":80") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"bad_ef\",\"dim\":4,\"efConstruction\":0}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/fast/vectors", NULL,
                       "{\"vectors\":[{\"id\":1,\"vector\":[1,0,0,0]},{\"id\":2,\"vector\":[0,1,0,0]}]}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/fast/admin/rebuild", NULL,
                       "{\"efConstruction\":160,\"threads\":2}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":160") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/fast/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":160") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/fast/search", NULL,
                       "{\"query\":[1,0,0,0],\"k\":1,\"mode\":\"hnsw\"}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"id\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", NULL, "{\"efConstruction\":0}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", NULL, "{\"efConstruction\":100001}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", NULL, "{\"threads\":65}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", NULL, "{\"ef_construction\":120,\"num_threads\":2}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":120") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/fast/admin/rebuild", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hnsw_ef_construction\":160") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"snake_ef\",\"dim\":4,\"ef_construction\":100001}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/rebuild", NULL, "not-json", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Offline /api/admin/update input & method validation */
  ASSERT_TRUE(http_req(port, "GET", "/api/admin/update?tag=../evil", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  ASSERT_TRUE(strstr(r.body, "invalid release tag") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/admin/update?tag=.", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  ASSERT_TRUE(strstr(r.body, "invalid release tag") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(
      port,
      "GET",
      "/api/admin/update?tag=v12345678901234567890123456789012345678901234567890123456789012345",
      NULL,
      NULL,
      &r));
  ASSERT_EQ_I64(r.status, 400);
  ASSERT_TRUE(strstr(r.body, "invalid release tag") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/admin/update?repo=../evil", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 502);
  ASSERT_TRUE(strstr(r.body, "invalid repository format") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/admin/update?repo=./evil", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 502);
  ASSERT_TRUE(strstr(r.body, "invalid repository format") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/admin/update?repo=org/.", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 502);
  ASSERT_TRUE(strstr(r.body, "invalid repository format") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/update", NULL, "not-json", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/update", NULL, "{\"tag\":123}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/update", NULL, "{\"tag\":\"../evil\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/admin/update", NULL, "{\"tag\":\".\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(
      port,
      "POST",
      "/api/admin/update",
      NULL,
      "{\"tag\":\"v12345678901234567890123456789012345678901234567890123456789012345\"}",
      &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/admin/update", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
  test_rm_rf(tmpdir);
}

static void test_http_server_table_collections(void) {
  char tmpdir[256];
  ASSERT_TRUE(test_make_tmpdir(tmpdir, sizeof(tmpdir)));

  nbase_config_t cfg = nbase_config_default(4U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, tmpdir), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = tmpdir;

  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"kv_state\",\"dim\":0}", &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"kind\":\"table\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"dim\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"sessions\",\"kind\":\"table\"}", &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"kind\":\"table\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"bad1\",\"kind\":\"table\",\"dim\":4}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"bad2\",\"kind\":\"vector\",\"dim\":0}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Cross-mode boundary checks */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/search", NULL,
                       "{\"query\":[1,0,0,0],\"k\":1}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/default/rows", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  /* Insert with if_absent */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:alice\",\"if_absent\":true,\"ttl_sec\":60,"
                       "\"fields\":{\"version\":1,\"hits\":5,\"plan\":\"pro\"}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  ASSERT_TRUE(strstr(r.body, "\"created\":true") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:alice\",\"if_absent\":true,\"fields\":{\"version\":9}}", &r));
  ASSERT_EQ_I64(r.status, 409);
  free(r.body);

  /* CAS mismatch then match + atomic_inc */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:alice\",\"if_match\":{\"key\":\"version\",\"value\":99},"
                       "\"fields\":{\"plan\":\"enterprise\"}}", &r));
  ASSERT_EQ_I64(r.status, 409);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:alice\",\"if_match\":{\"key\":\"version\",\"value\":1},"
                       "\"atomic_inc\":{\"version\":1,\"hits\":3},"
                       "\"fields\":{\"note\":\"upgraded\"}}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"version\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"hits\":8") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:bob\",\"fields\":{\"version\":1,\"hits\":2,\"plan\":\"free\"}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  /* Direct GET via percent-encoded PK */
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hits\":8") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"plan\":\"pro\"") != NULL);
  free(r.body);

  /* Query & list */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/query", NULL,
                       "{\"filter\":[{\"key\":\"hits\",\"op\":\"gte\",\"value\":5}],\"sort_by\":\"hits\",\"sort_desc\":true}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"user:alice\"") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows?limit=1&sort_by=hits&sort_desc=true", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"total\":2") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"count\":1") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"kind\":\"table\"") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"active_rows\":2") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/sweep", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/checkpoint", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  /* Restart server and verify disk recovery */
  nbase_http_server_stop(srv);
  nbase_close(db);
  srv = NULL;
  db = NULL;

  ASSERT_STATUS(nbase_open_wal(tmpdir, &db), NBASE_OK);
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"hits\":8") != NULL);
  free(r.body);

  /* Inject WAL append failure across worker threads: upsert & delete MUST return 500 and keep RAM intact. */
  nbase_rel_table_test_set_wal_append_fail(true);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"user:fail\",\"fields\":{\"hits\":99}}", &r));
  ASSERT_EQ_I64(r.status, 500);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/user%3Afail", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 500);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  nbase_rel_table_test_set_wal_append_fail(false);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/user%3Aalice", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  /* Test POST /rows/delete (for PKs with slashes or JSON clients) and POST /admin/save parity on dim=0 tables. */
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"ns/item/1\",\"fields\":{\"hits\":9}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/save", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows/delete", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/delete", NULL, "{\"pk\":\"\"}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/upsert", NULL,
                       "{\"pk\":\"ovf_ttl\",\"ttl_sec\":9223372036854775807,\"fields\":{\"hits\":1}}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/rows?sort_by=%ZZ", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  {
    char long_url[400];
    char long_key[270];
    memset(long_key, 'k', 260U);
    long_key[260] = '\0';
    snprintf(long_url, sizeof(long_url), "/api/collections/kv_state/rows?sort_by=%s", long_key);
    ASSERT_TRUE(http_req(port, "GET", long_url, NULL, NULL, &r));
    ASSERT_EQ_I64(r.status, 400);
    free(r.body);
  }

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/delete", NULL, "{\"pk\":\"ns/item/1\"}", &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(r.body && strstr(r.body, "\"deleted\":true") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/rows/delete", NULL, "{\"pk\":\"ns/item/1\"}", &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  /* Obstruct table.nbt.tmp across threads to verify admin/checkpoint & admin/compact return 500 cleanly. */
  char kv_tmp[328];
  snprintf(kv_tmp, sizeof(kv_tmp), "%s/collections/kv_state/table.nbt.tmp", tmpdir);
  ASSERT_EQ_I64(mkdir(kv_tmp, 0755), 0);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/checkpoint", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 500);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/compact", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 500);
  free(r.body);
  ASSERT_EQ_I64(rmdir(kv_tmp), 0);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/admin/compact", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state/health", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(r.body && strstr(r.body, "\"kind\":\"table\"") != NULL);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/health", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 405);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/kv_state/search", NULL, "{}", &r));
  ASSERT_EQ_I64(r.status, 400);
  free(r.body);

  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/kv_state", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/kv_state", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
  test_rm_rf(tmpdir);
}

static void test_http_server_maintenance_collections_and_tables(void) {
  char tmpdir[256];
  ASSERT_TRUE(test_make_tmpdir(tmpdir, sizeof(tmpdir)));

  nbase_config_t cfg = nbase_config_default(4U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, tmpdir), NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = tmpdir;

  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &hcfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  http_resp_t r;
  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"tbl_maint\",\"dim\":0}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections", NULL,
                       "{\"name\":\"vec_maint\",\"dim\":4}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/tbl_maint/rows/upsert", NULL,
                       "{\"pk\":\"k1\",\"fields\":{\"v\":1}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/tbl_maint/rows/upsert", NULL,
                       "{\"pk\":\"k2\",\"fields\":{\"v\":2}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);
  ASSERT_TRUE(http_req(port, "POST", "/api/collections/tbl_maint/rows/upsert", NULL,
                       "{\"pk\":\"k3\",\"fields\":{\"v\":3}}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/tbl_maint/rows/k1", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/tbl_maint/rows/k2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_TRUE(http_req(port, "POST", "/api/collections/vec_maint/vectors", NULL,
                       "{\"vectors\":[{\"id\":1,\"vector\":[1,0,0,0]},{\"id\":2,\"vector\":[0,1,0,0]},{\"id\":3,\"vector\":[0,0,1,0]}]}", &r));
  ASSERT_EQ_I64(r.status, 201);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/vec_maint/vectors/1", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "DELETE", "/api/collections/vec_maint/vectors/2", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  char tbl_wal[320], tbl_snap[320], vec_wal[320];
  snprintf(tbl_wal, sizeof(tbl_wal), "%s/collections/tbl_maint/table.nbwt", tmpdir);
  snprintf(tbl_snap, sizeof(tbl_snap), "%s/collections/tbl_maint/table.nbt", tmpdir);
  snprintf(vec_wal, sizeof(vec_wal), "%s/collections/vec_maint/wal.nbw", tmpdir);
  struct stat st_tbl_before, st_vec_before;
  ASSERT_EQ_I64(stat(tbl_wal, &st_tbl_before), 0);
  ASSERT_EQ_I64(stat(vec_wal, &st_vec_before), 0);

  /* Under low disk, maintenance must not truncate WALs or leave .tmp files. */
  nbase_test_set_disk_free_override(true, 1024ULL);
  nbase_http_server_maintain(srv, 64ULL, 2U);
  nbase_test_set_disk_free_override(false, 0ULL);

  char tbl_tmp[328], vec_tmp[328];
  snprintf(tbl_tmp, sizeof(tbl_tmp), "%s/collections/tbl_maint/table.nbt.tmp", tmpdir);
  snprintf(vec_tmp, sizeof(vec_tmp), "%s/collections/vec_maint/vectors.nbv.tmp", tmpdir);
  struct stat st_tbl_low, st_vec_low, st_tmp_chk;
  ASSERT_EQ_I64(stat(tbl_wal, &st_tbl_low), 0);
  ASSERT_EQ_I64(stat(vec_wal, &st_vec_low), 0);
  ASSERT_EQ_I64((int64_t)st_tbl_low.st_size, (int64_t)st_tbl_before.st_size);
  /* Vector nbase_compact() appends a 16-byte COMPACT WAL record before checkpoint fails fast. */
  ASSERT_TRUE(st_vec_low.st_size >= st_vec_before.st_size);
  ASSERT_TRUE(stat(tbl_tmp, &st_tmp_chk) != 0);
  ASSERT_TRUE(stat(vec_tmp, &st_tmp_chk) != 0);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/tbl_maint/rows/k3", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/vec_maint/vectors/3", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  nbase_http_server_maintain(srv, 64ULL, 2U);

  struct stat st_tbl_after, st_tbl_snap, st_vec_after;
  ASSERT_EQ_I64(stat(tbl_wal, &st_tbl_after), 0);
  ASSERT_EQ_I64(stat(tbl_snap, &st_tbl_snap), 0);
  ASSERT_EQ_I64(stat(vec_wal, &st_vec_after), 0);
  ASSERT_TRUE(st_tbl_after.st_size < st_tbl_before.st_size);
  ASSERT_TRUE(st_vec_after.st_size < st_vec_before.st_size);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/tbl_maint/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"active_rows\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tombstones\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/vec_maint/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  ASSERT_TRUE(strstr(r.body, "\"active_vectors\":1") != NULL);
  ASSERT_TRUE(strstr(r.body, "\"tombstones\":0") != NULL);
  free(r.body);

  ASSERT_TRUE(http_req(port, "GET", "/api/collections/tbl_maint/rows/k3", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/vec_maint/vectors/3", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 200);
  free(r.body);

  ASSERT_EQ_I64(nbase_http_server_delete_collection(srv, "default"), -1);
  ASSERT_EQ_I64(nbase_http_server_delete_collection(srv, "../bad"), -1);
  ASSERT_EQ_I64(nbase_http_server_delete_collection(srv, "not_loaded"), 0);
  ASSERT_EQ_I64(nbase_http_server_delete_collection(srv, "tbl_maint"), 1);
  ASSERT_EQ_I64(nbase_http_server_delete_collection(srv, "vec_maint"), 1);
  ASSERT_TRUE(stat(tbl_wal, &st_tbl_after) != 0);
  ASSERT_TRUE(stat(vec_wal, &st_vec_after) != 0);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/tbl_maint/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);
  ASSERT_TRUE(http_req(port, "GET", "/api/collections/vec_maint/stats", NULL, NULL, &r));
  ASSERT_EQ_I64(r.status, 404);
  free(r.body);

  nbase_http_server_stop(srv);
  nbase_close(db);
  test_rm_rf(tmpdir);
}

static void test_http_server_rejects_transfer_encoding_chunked_variants(void) {
  nbase_config_t db_cfg = nbase_config_default(4U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&db_cfg, &db), NBASE_OK);

  nbase_http_config_t cfg = nbase_http_config_default();
  cfg.bind_host = "127.0.0.1";
  cfg.port = 0U;
  cfg.num_workers = 1U;
  nbase_http_server_t *srv = NULL;
  ASSERT_STATUS(nbase_http_server_start(db, &cfg, &srv), NBASE_OK);
  uint16_t port = nbase_http_server_port(srv);
  ASSERT_TRUE(port > 0U);

  static const char *const k_reqs[] = {
      "POST /api/vectors HTTP/1.1\r\n"
      "Host: 127.0.0.1\r\n"
      "Transfer-Encoding: chunked\r\n"
      "Connection: close\r\n\r\n",
      "POST /api/vectors HTTP/1.1\r\n"
      "Host: 127.0.0.1\r\n"
      "Transfer-Encoding: chunked \r\n"
      "Connection: close\r\n\r\n",
      "POST /api/vectors HTTP/1.1\r\n"
      "Host: 127.0.0.1\r\n"
      "Transfer-Encoding: gzip, chunked\r\n"
      "Connection: close\r\n\r\n",
  };

  for (size_t i = 0U; i < sizeof(k_reqs) / sizeof(k_reqs[0]); i++) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(fd >= 0);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ_I64(connect(fd, (const struct sockaddr *)&addr, sizeof(addr)), 0);

    size_t req_len = strlen(k_reqs[i]);
    size_t sent = 0U;
    while (sent < req_len) {
      ssize_t wr = send(fd, k_reqs[i] + sent, req_len - sent, 0);
      ASSERT_TRUE(wr > 0);
      sent += (size_t)wr;
    }

    char resp[1024];
    size_t got = 0U;
    while (got + 1U < sizeof(resp)) {
      ssize_t rd = recv(fd, resp + got, sizeof(resp) - 1U - got, 0);
      if (rd <= 0) break;
      got += (size_t)rd;
    }
    resp[got] = '\0';
    close(fd);

    ASSERT_TRUE(strstr(resp, "HTTP/1.1 400") != NULL);
    ASSERT_TRUE(strstr(resp, "chunked transfer encoding not supported") != NULL);
  }

  nbase_http_server_stop(srv);
  nbase_close(db);
}

void test_server_run(void) {
  RUN_TEST(test_http_server_crud_search_auth_and_admin);
  RUN_TEST(test_http_server_embedded_studio);
  RUN_TEST(test_http_server_collections_lru_and_lazy_reload);
  RUN_TEST(test_http_server_concurrent_clients_tsan);
  RUN_TEST(test_http_server_cors_and_ratelimit);
  RUN_TEST(test_http_server_keepalive_and_hybrid);
  RUN_TEST(test_http_server_batch_delete_and_telemetry);
  RUN_TEST(test_http_server_weighted_rerank_and_cache);
  RUN_TEST(test_http_server_upsert_and_get_batch);
  RUN_TEST(test_http_server_list_vectors_and_radius_search);
  RUN_TEST(test_http_server_batch_meta_text_and_filtered_graph);
  RUN_TEST(test_http_server_count_and_resource_crud);
  RUN_TEST(test_http_server_post_similar_and_distance);
  RUN_TEST(test_http_server_ndjson_import_export);
  RUN_TEST(test_http_server_rerank_endpoint);
  RUN_TEST(test_http_server_exists_batch_and_radius_endpoint);
  RUN_TEST(test_http_server_head_and_filtered_export);
  RUN_TEST(test_http_server_patch_vector_head_subresources_and_export_ids);
  RUN_TEST(test_http_server_text_and_hybrid_batch_search);
  RUN_TEST(test_http_server_attr_batch_get_and_include_defaults);
  RUN_TEST(test_http_server_patch_batch_and_text_get_edges);
  RUN_TEST(test_http_server_search_similar_batch_and_enrich);
  RUN_TEST(test_http_server_batch_text_get_export_and_rerank_enrich);
  RUN_TEST(test_http_server_similar_batch_threads_and_2d_enrich);
  RUN_TEST(test_http_server_radius_batch_and_search_batch_max_distance);
  RUN_TEST(test_http_server_similar_max_distance);
  RUN_TEST(test_http_server_search_metadata_pagination);
  RUN_TEST(test_http_server_meta_prefix_suffix_filters);
  RUN_TEST(test_http_server_include_flags_toggles_and_validation);
  RUN_TEST(test_http_server_import_export_edge_cases);
  RUN_TEST(test_http_server_secondary_collection_fast_wal_bg_rebuild);
  RUN_TEST(test_http_server_ef_construction_and_rebuild);
  RUN_TEST(test_http_server_table_collections);
  RUN_TEST(test_http_server_maintenance_collections_and_tables);
  RUN_TEST(test_http_server_rejects_transfer_encoding_chunked_variants);
}
