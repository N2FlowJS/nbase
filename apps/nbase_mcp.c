#include "nbase.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define nb_close(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#define nb_close(s) close(s)
#endif

static char g_host[256] = "127.0.0.1";
static uint16_t g_port = 1307;
static char g_api_key[256] = "";

static bool parse_strict_port(const char *s, uint16_t *out) {
  if (!s || *s == '\0') return false;
  unsigned long val = 0UL;
  for (const char *p = s; *p != '\0'; p++) {
    if (*p < '0' || *p > '9') return false;
    val = val * 10UL + (unsigned long)(*p - '0');
    if (val > 65535UL) return false;
  }
  if (val == 0UL) return false;
  *out = (uint16_t)val;
  return true;
}

static bool parse_url(const char *url) {
  if (!url) return false;
  const char *p = url;
  uint16_t def_port = 1307;
  if (strncmp(p, "http://", 7) == 0) {
    p += 7;
  } else if (strncmp(p, "https://", 8) == 0) {
    p += 8;
    def_port = 443;
  }
  const char *slash = strchr(p, '/');
  size_t len = slash ? (size_t)(slash - p) : strlen(p);
  if (len == 0 || len >= 180) return false;
  char hp[180];
  memcpy(hp, p, len);
  hp[len] = '\0';

  const char *host_src = hp;
  if (hp[0] == '[') {
    char *rb = strchr(hp + 1, ']');
    if (!rb || rb == hp + 1) return false;
    *rb = '\0';
    host_src = hp + 1;
    if (rb[1] == ':') {
      if (!parse_strict_port(rb + 2, &g_port)) return false;
    } else if (rb[1] == '\0') {
      g_port = def_port;
    } else {
      return false;
    }
  } else {
    char *colon = strrchr(hp, ':');
    if (colon) {
      *colon = '\0';
      if (!parse_strict_port(colon + 1, &g_port)) return false;
    } else {
      g_port = def_port;
    }
  }
  if (host_src[0] == '\0') return false;
  snprintf(g_host, sizeof(g_host), "%s", host_src);
  return true;
}

static size_t json_esc(const char *src, char *dst, size_t cap) {
  size_t j = 0;
  for (size_t i = 0; src && src[i] != '\0' && j + 6 < cap; i++) {
    unsigned char c = (unsigned char)src[i];
    if (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = (char)c; }
    else if (c == '\b') { dst[j++] = '\\'; dst[j++] = 'b'; }
    else if (c == '\f') { dst[j++] = '\\'; dst[j++] = 'f'; }
    else if (c == '\n') { dst[j++] = '\\'; dst[j++] = 'n'; }
    else if (c == '\r') { dst[j++] = '\\'; dst[j++] = 'r'; }
    else if (c == '\t') { dst[j++] = '\\'; dst[j++] = 't'; }
    else if (c < 0x20U) { j += (size_t)snprintf(dst + j, cap - j, "\\u%04x", (unsigned int)c); }
    else { dst[j++] = (char)c; }
  }
  dst[j] = '\0';
  return j;
}

static bool json_esc_exact(const char *src, char *dst, size_t cap) {
  if (!src || !dst || cap <= 7U) return false;
  size_t need = 0U;
  for (const unsigned char *p = (const unsigned char *)src; *p != '\0'; p++) {
    unsigned char c = *p;
    if (c == '"' || c == '\\' || c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') {
      need += 2U;
    } else if (c < 0x20U) {
      need += 6U;
    } else {
      need += 1U;
    }
    if (need + 6U >= cap) return false;
  }
  (void)json_esc(src, dst, cap);
  return true;
}

static bool json_str(const char *json, const char *key, char *out, size_t cap) {
  char pat[96];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char *p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == ':') p++;
  if (*p != '"') return false;
  p++;
  size_t j = 0;
  while (*p != '\0' && *p != '"' && j + 1 < cap) {
    if (*p == '\\' && p[1] != '\0') {
      p++;
      if (*p == 'n') out[j++] = '\n';
      else if (*p == 'r') out[j++] = '\r';
      else if (*p == 't') out[j++] = '\t';
      else if (*p == 'b') out[j++] = '\b';
      else if (*p == 'f') out[j++] = '\f';
      else out[j++] = *p;
      p++;
    } else {
      out[j++] = *p++;
    }
  }
  out[j] = '\0';
  return true;
}

static bool json_u64(const char *json, const char *key, uint64_t *out) {
  char pat[96];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char *p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == ':') p++;
  if (!isdigit((unsigned char)*p)) return false;
  *out = strtoull(p, NULL, 10);
  return true;
}

static bool extract_id_raw(const char *line, char *out, size_t cap) {
  const char *p = strstr(line, "\"id\"");
  if (!p) return false;
  p = strchr(p + 4, ':');
  if (!p) return false;
  p++;
  while (*p == ' ' || *p == '\t') p++;
  size_t j = 0;
  if (*p == '"') {
    out[j++] = *p++;
    while (*p != '\0' && *p != '"' && j + 2 < cap) out[j++] = *p++;
    if (*p == '"') out[j++] = *p++;
  } else {
    while (*p != '\0' && *p != ',' && *p != '}' && *p != ' ' && *p != '\r' && *p != '\n' && j + 1 < cap) {
      out[j++] = *p++;
    }
  }
  out[j] = '\0';
  return j > 0;
}

static char *http_call(const char *method, const char *path, const char *body, int *out_status) {
  *out_status = 0;
  char port_s[16];
  snprintf(port_s, sizeof(port_s), "%u", (unsigned int)g_port);
  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(g_host, port_s, &hints, &res) != 0) return NULL;

  int fd = -1;
  for (struct addrinfo *it = res; it; it = it->ai_next) {
    fd = (int)socket(it->ai_family, it->ai_socktype, it->ai_protocol);
    if (fd < 0) continue;
#ifndef _WIN32
    struct timeval tv = {10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    if (connect(fd, it->ai_addr, it->ai_addrlen) == 0) break;
    nb_close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd < 0) return NULL;

  size_t blen = body ? strlen(body) : 0;
  char hdr[1024];
  int hlen = snprintf(
      hdr,
      sizeof(hdr),
      "%s %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n%s%s%s\r\n",
      method,
      path,
      g_host,
      (unsigned int)g_port,
      blen,
      g_api_key[0] ? "Authorization: Bearer " : "",
      g_api_key[0] ? g_api_key : "",
      g_api_key[0] ? "\r\n" : "");
  (void)send(fd, hdr, (size_t)hlen, 0);
  if (blen > 0) (void)send(fd, body, blen, 0);

  size_t cap = 8192, len = 0;
  char *raw = (char *)malloc(cap);
  if (!raw) { nb_close(fd); return NULL; }
  while (1) {
    if (len + 4096 + 1 > cap) {
      size_t nc = cap * 2;
      if (nc > 4U * 1024U * 1024U) break;
      char *tmp = (char *)realloc(raw, nc);
      if (!tmp) break;
      raw = tmp;
      cap = nc;
    }
    int n = (int)recv(fd, raw + len, cap - len - 1, 0);
    if (n <= 0) break;
    len += (size_t)n;
  }
  raw[len] = '\0';
  nb_close(fd);

  char *sep = strstr(raw, "\r\n\r\n");
  if (!sep) { free(raw); return NULL; }
  const char *sp = strchr(raw, ' ');
  *out_status = sp ? atoi(sp + 1) : 0;
  size_t bl = len - (size_t)(sep + 4 - raw);
  char *out = (char *)malloc(bl + 1);
  if (out) { memcpy(out, sep + 4, bl); out[bl] = '\0'; }
  free(raw);
  return out;
}

static void write_result(const char *id_raw, const char *text, bool is_err) {
  size_t tlen = text ? strlen(text) : 0;
  char *esc = (char *)malloc(tlen * 2 + 16);
  if (!esc) return;
  json_esc(text ? text : "", esc, tlen * 2 + 16);
  printf(
      "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"%s\"}],\"isError\":%s}}\n",
      id_raw,
      esc,
      is_err ? "true" : "false");
  fflush(stdout);
  free(esc);
}

static void dispatch_http(const char *id_raw, const char *method, const char *path, const char *body) {
  int status = 0;
  char *resp = http_call(method, path, body, &status);
  if (!resp) {
    write_result(id_raw, "Failed to reach nbased HTTP API", true);
    return;
  }
  write_result(id_raw, resp, status >= 400);
  free(resp);
}

static bool extract_json_array_raw(const char *json, const char *key, char *out, size_t cap) {
  char pat[96];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char *p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == ':') p++;
  if (*p != '[') return false;
  size_t j = 0;
  int depth = 0;
  while (*p != '\0' && j + 1 < cap) {
    if (*p == '[') depth++;
    else if (*p == ']') {
      depth--;
      out[j++] = *p++;
      if (depth == 0) break;
      continue;
    }
    out[j++] = *p++;
  }
  out[j] = '\0';
  return depth == 0 && j >= 2;
}

static void build_memory_filter(const char *ecat, const char *eaid, char *out, size_t cap) {
  if (ecat[0] != '\0' && eaid[0] != '\0') {
    snprintf(out, cap, "{\"kind\":\"agent_memory\",\"category\":\"%s\",\"agent_id\":\"%s\"}", ecat, eaid);
  } else if (ecat[0] != '\0') {
    snprintf(out, cap, "{\"kind\":\"agent_memory\",\"category\":\"%s\"}", ecat);
  } else if (eaid[0] != '\0') {
    snprintf(out, cap, "{\"kind\":\"agent_memory\",\"agent_id\":\"%s\"}", eaid);
  } else {
    snprintf(out, cap, "{\"kind\":\"agent_memory\"}");
  }
}

static void handle_tools_list(const char *id_raw) {
  printf(
      "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"tools\":[",
      id_raw);
  fputs(
      "{\"name\":\"nbase_health\",\"description\":\"Check nbased server health\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_stats\",\"description\":\"Get vector DB stats (count, dim, memory, cache hit rate)\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_count\",\"description\":\"Fast total active vector count\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_list_collections\",\"description\":\"List all collections and their dimensions/metrics\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_list_vectors\",\"description\":\"List stored vector IDs with pagination (limit, offset)\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"limit\":{\"type\":\"integer\"},\"offset\":{\"type\":\"integer\"}}}},"
      "{\"name\":\"nbase_remember\",\"description\":\"Store or update an agent memory (pass vector to create/upsert a new memory ID; omitting vector updates text on an existing ID). Supports ttl_sec and importance.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"},\"vector\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"category\":{\"type\":\"string\"},\"agent_id\":{\"type\":\"string\"},\"importance\":{\"type\":\"integer\"},\"ttl_sec\":{\"type\":\"integer\"}},\"required\":[\"id\",\"text\"]}},"
      "{\"name\":\"nbase_patch_memory\",\"description\":\"Update text on an existing agent memory record by ID\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"}},\"required\":[\"id\",\"text\"]}},"
      "{\"name\":\"nbase_recall\",\"description\":\"Smart agent memory recall: uses Hybrid RRF when vector is provided, or BM25 text search when omitted, with optional category/agent_id filters, alpha and rrf_k tuning\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\"},\"vector\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"k\":{\"type\":\"integer\"},\"alpha\":{\"type\":\"number\"},\"rrf_k\":{\"type\":\"integer\"},\"category\":{\"type\":\"string\"},\"agent_id\":{\"type\":\"string\"}},\"required\":[\"query\"]}},"
      "{\"name\":\"nbase_list_memories\",\"description\":\"List stored agent memories (filtered to kind=agent_memory) with pagination and optional category/agent_id filters\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"limit\":{\"type\":\"integer\"},\"offset\":{\"type\":\"integer\"},\"category\":{\"type\":\"string\"},\"agent_id\":{\"type\":\"string\"}}}},"
      "{\"name\":\"nbase_forget\",\"description\":\"Forget (delete) an agent memory record by ID\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"}},\"required\":[\"id\"]}},",
      stdout);
  fputs(
      "{\"name\":\"nbase_search_text\",\"description\":\"BM25 full-text search across indexed documents\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\"},\"k\":{\"type\":\"integer\"}},\"required\":[\"query\"]}},"
      "{\"name\":\"nbase_search_vector\",\"description\":\"Dense HNSW vector similarity search\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"vector\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"k\":{\"type\":\"integer\"}},\"required\":[\"vector\"]}},"
      "{\"name\":\"nbase_search_hybrid\",\"description\":\"Hybrid vector + BM25 RRF search for high-recall agent memory retrieval\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"vector\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},\"query\":{\"type\":\"string\"},\"k\":{\"type\":\"integer\"}},\"required\":[\"vector\",\"query\"]}},"
      "{\"name\":\"nbase_get_related\",\"description\":\"Find semantically related memories/neighbors for a given ID\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"},\"k\":{\"type\":\"integer\"}},\"required\":[\"id\"]}},"
      "{\"name\":\"nbase_get_vector\",\"description\":\"Fetch a vector record and metadata by ID\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"}},\"required\":[\"id\"]}},"
      "{\"name\":\"nbase_delete_vector\",\"description\":\"Delete a vector record by ID\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"integer\"}},\"required\":[\"id\"]}},"
      "{\"name\":\"nbase_save\",\"description\":\"Persist database snapshot to disk\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_compact\",\"description\":\"Compact tombstones and reclaim memory/storage\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_checkpoint\",\"description\":\"Checkpoint WAL log into durable snapshot\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      "{\"name\":\"nbase_rebuild_hnsw\",\"description\":\"Rebuild the HNSW vector index to restore optimal recall/latency\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}"
      "]}}\n",
      stdout);
  fflush(stdout);
}

static void handle_tools_call(const char *id_raw, const char *line) {
  char name[64] = {0};
  const char *params = strstr(line, "\"params\"");
  if (!params || !json_str(params, "name", name, sizeof(name))) {
    write_result(id_raw, "Missing tool name", true);
    return;
  }
  const char *args = strstr(params, "\"arguments\"");
  if (!args) args = "{}";

  if (strcmp(name, "nbase_health") == 0) {
    dispatch_http(id_raw, "GET", "/health", NULL);
  } else if (strcmp(name, "nbase_stats") == 0) {
    dispatch_http(id_raw, "GET", "/stats", NULL);
  } else if (strcmp(name, "nbase_count") == 0) {
    dispatch_http(id_raw, "GET", "/api/vectors/count", NULL);
  } else if (strcmp(name, "nbase_list_collections") == 0) {
    dispatch_http(id_raw, "GET", "/api/collections", NULL);
  } else if (strcmp(name, "nbase_list_vectors") == 0) {
    uint64_t limit = 20, offset = 0;
    (void)json_u64(args, "limit", &limit);
    (void)json_u64(args, "offset", &offset);
    if (limit == 0 || limit > 200) limit = 20;
    char path[128];
    snprintf(path, sizeof(path), "/api/vectors?limit=%llu&offset=%llu", (unsigned long long)limit, (unsigned long long)offset);
    dispatch_http(id_raw, "GET", path, NULL);
  } else if (strcmp(name, "nbase_remember") == 0) {
    uint64_t id = 0, importance = 3, ttl_sec = 0;
    char text[4096] = {0}, etext[8192], cat[128] = {0}, ecat[256], aid[128] = {0}, eaid[256];
    (void)json_u64(args, "id", &id);
    (void)json_str(args, "text", text, sizeof(text));
    (void)json_str(args, "category", cat, sizeof(cat));
    (void)json_str(args, "agent_id", aid, sizeof(aid));
    (void)json_u64(args, "importance", &importance);
    (void)json_u64(args, "ttl_sec", &ttl_sec);
    if (importance == 0 || importance > 5) importance = 3;
    if (text[0] == '\0' || !json_esc_exact(text, etext, sizeof(etext)) ||
        !json_esc_exact(cat, ecat, sizeof(ecat)) ||
        !json_esc_exact(aid, eaid, sizeof(eaid))) {
      write_result(id_raw, "Invalid or too-large text/metadata", true);
      return;
    }
    char *vec_raw = (char *)malloc(32768);
    char *body = (char *)malloc(49152);
    if (!vec_raw || !body) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Out of memory", true);
      return;
    }
    bool has_vec = extract_json_array_raw(args, "vector", vec_raw, 32768);
    if (has_vec) {
      snprintf(
          body,
          49152,
          "{\"id\":%llu,\"vector\":%s,\"text\":\"%s\",\"metadata\":{\"category\":\"%s\",\"agent_id\":\"%s\",\"kind\":\"agent_memory\",\"importance\":%llu,\"ttl_sec\":%llu}}",
          (unsigned long long)id,
          vec_raw,
          etext,
          ecat,
          eaid,
          (unsigned long long)importance,
          (unsigned long long)ttl_sec);
      dispatch_http(id_raw, "POST", "/api/vectors/upsert", body);
    } else {
      snprintf(body, 49152, "{\"items\":[{\"id\":%llu,\"text\":\"%s\"}]}", (unsigned long long)id, etext);
      dispatch_http(id_raw, "POST", "/api/vectors/text", body);
    }
    free(vec_raw);
    free(body);
  } else if (strcmp(name, "nbase_patch_memory") == 0) {
    uint64_t id = 0;
    char text[4096] = {0}, etext[8192];
    (void)json_u64(args, "id", &id);
    (void)json_str(args, "text", text, sizeof(text));
    if (text[0] == '\0' || !json_esc_exact(text, etext, sizeof(etext))) {
      write_result(id_raw, "Invalid or too-large text", true);
      return;
    }
    char body[10240];
    snprintf(body, sizeof(body), "{\"items\":[{\"id\":%llu,\"text\":\"%s\"}]}", (unsigned long long)id, etext);
    dispatch_http(id_raw, "POST", "/api/vectors/text", body);
  } else if (strcmp(name, "nbase_recall") == 0) {
    char q[512] = {0}, eq[1024], cat[128] = {0}, ecat[256], aid[128] = {0}, eaid[256];
    uint64_t k = 5, rrf_k = 60;
    (void)json_str(args, "query", q, sizeof(q));
    (void)json_str(args, "category", cat, sizeof(cat));
    (void)json_str(args, "agent_id", aid, sizeof(aid));
    (void)json_u64(args, "k", &k);
    (void)json_u64(args, "rrf_k", &rrf_k);
    if (k == 0 || k > 100) k = 5;
    if (rrf_k == 0 || rrf_k > 1000) rrf_k = 60;
    if (!json_esc_exact(q, eq, sizeof(eq)) ||
        !json_esc_exact(cat, ecat, sizeof(ecat)) ||
        !json_esc_exact(aid, eaid, sizeof(eaid))) {
      write_result(id_raw, "Query or metadata filter too large", true);
      return;
    }
    char filter[640];
    build_memory_filter(ecat, eaid, filter, sizeof(filter));
    char *vec_raw = (char *)malloc(32768);
    char *body = (char *)malloc(49152);
    if (!vec_raw || !body) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Out of memory", true);
      return;
    }
    if (extract_json_array_raw(args, "vector", vec_raw, 32768)) {
      snprintf(
          body,
          49152,
          "{\"query\":%s,\"text\":\"%s\",\"k\":%llu,\"alpha\":0.5,\"rrf_k\":%llu,\"filters\":%s,\"include_meta\":true,\"include_text\":true}",
          vec_raw,
          eq,
          (unsigned long long)k,
          (unsigned long long)rrf_k,
          filter);
      dispatch_http(id_raw, "POST", "/api/search/hybrid", body);
    } else {
      snprintf(
          body,
          49152,
          "{\"query\":\"%s\",\"k\":%llu,\"filters\":%s,\"include_meta\":true,\"include_text\":true}",
          eq,
          (unsigned long long)k,
          filter);
      dispatch_http(id_raw, "POST", "/api/search/text", body);
    }
    free(vec_raw);
    free(body);
  } else if (strcmp(name, "nbase_list_memories") == 0) {
    uint64_t limit = 20, offset = 0;
    char cat[128] = {0}, ecat[256], aid[128] = {0}, eaid[256], filter[640], body[1024];
    (void)json_u64(args, "limit", &limit);
    (void)json_u64(args, "offset", &offset);
    (void)json_str(args, "category", cat, sizeof(cat));
    (void)json_str(args, "agent_id", aid, sizeof(aid));
    if (limit == 0 || limit > 200) limit = 20;
    if (!json_esc_exact(cat, ecat, sizeof(ecat)) ||
        !json_esc_exact(aid, eaid, sizeof(eaid))) {
      write_result(id_raw, "Metadata filter too large", true);
      return;
    }
    build_memory_filter(ecat, eaid, filter, sizeof(filter));
    snprintf(
        body,
        sizeof(body),
        "{\"filters\":%s,\"limit\":%llu,\"offset\":%llu,\"include_meta\":true,\"include_text\":true}",
        filter,
        (unsigned long long)limit,
        (unsigned long long)offset);
    dispatch_http(id_raw, "POST", "/api/search/metadata", body);
  } else if (strcmp(name, "nbase_search_text") == 0) {
    char q[512] = {0}, eq[1024], body[1280];
    uint64_t k = 10;
    (void)json_str(args, "query", q, sizeof(q));
    (void)json_u64(args, "k", &k);
    if (q[0] == '\0' || !json_esc_exact(q, eq, sizeof(eq))) {
      write_result(id_raw, "Invalid or too-large search query", true);
      return;
    }
    snprintf(body, sizeof(body), "{\"query\":\"%s\",\"k\":%llu,\"include_meta\":true,\"include_text\":true}", eq, (unsigned long long)(k > 0 ? k : 10));
    dispatch_http(id_raw, "POST", "/api/search/text", body);
  } else if (strcmp(name, "nbase_search_vector") == 0) {
    uint64_t k = 10;
    (void)json_u64(args, "k", &k);
    char *vec_raw = (char *)malloc(32768);
    char *body = (char *)malloc(40960);
    if (!vec_raw || !body) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Out of memory", true);
      return;
    }
    if (!extract_json_array_raw(args, "vector", vec_raw, 32768)) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Missing vector array", true);
      return;
    }
    snprintf(body, 40960, "{\"query\":%s,\"k\":%llu,\"include_meta\":true,\"include_text\":true}", vec_raw, (unsigned long long)(k > 0 ? k : 10));
    dispatch_http(id_raw, "POST", "/api/search", body);
    free(vec_raw);
    free(body);
  } else if (strcmp(name, "nbase_search_hybrid") == 0) {
    char q[512] = {0}, eq[1024];
    uint64_t k = 10;
    (void)json_str(args, "query", q, sizeof(q));
    (void)json_u64(args, "k", &k);
    if (q[0] == '\0' || !json_esc_exact(q, eq, sizeof(eq))) {
      write_result(id_raw, "Invalid or too-large hybrid query", true);
      return;
    }
    char *vec_raw = (char *)malloc(32768);
    char *body = (char *)malloc(40960);
    if (!vec_raw || !body) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Out of memory", true);
      return;
    }
    if (!extract_json_array_raw(args, "vector", vec_raw, 32768)) {
      free(vec_raw);
      free(body);
      write_result(id_raw, "Missing vector array", true);
      return;
    }
    snprintf(body, 40960, "{\"query\":%s,\"text\":\"%s\",\"k\":%llu,\"alpha\":0.5,\"rrf_k\":60,\"include_meta\":true,\"include_text\":true}", vec_raw, eq, (unsigned long long)(k > 0 ? k : 10));
    dispatch_http(id_raw, "POST", "/api/search/hybrid", body);
    free(vec_raw);
    free(body);
  } else if (strcmp(name, "nbase_get_related") == 0) {
    uint64_t id = 0, k = 5;
    (void)json_u64(args, "id", &id);
    (void)json_u64(args, "k", &k);
    char path[128], body[128];
    snprintf(path, sizeof(path), "/api/vectors/%llu/similar", (unsigned long long)id);
    snprintf(body, sizeof(body), "{\"k\":%llu,\"include_meta\":true,\"include_text\":true}", (unsigned long long)(k > 0 ? k : 5));
    dispatch_http(id_raw, "POST", path, body);
  } else if (strcmp(name, "nbase_get_vector") == 0) {
    uint64_t id = 0;
    (void)json_u64(args, "id", &id);
    char body[128];
    snprintf(body, sizeof(body), "{\"ids\":[%llu],\"include_meta\":true,\"include_text\":true}", (unsigned long long)id);
    dispatch_http(id_raw, "POST", "/api/vectors/get", body);
  } else if (strcmp(name, "nbase_delete_vector") == 0 || strcmp(name, "nbase_forget") == 0) {
    uint64_t id = 0;
    (void)json_u64(args, "id", &id);
    char body[128];
    snprintf(body, sizeof(body), "{\"ids\":[%llu]}", (unsigned long long)id);
    dispatch_http(id_raw, "POST", "/api/vectors/delete", body);
  } else if (strcmp(name, "nbase_save") == 0) {
    dispatch_http(id_raw, "POST", "/api/admin/save", "{}");
  } else if (strcmp(name, "nbase_compact") == 0) {
    dispatch_http(id_raw, "POST", "/api/admin/compact", "{}");
  } else if (strcmp(name, "nbase_checkpoint") == 0) {
    dispatch_http(id_raw, "POST", "/api/admin/checkpoint", "{}");
  } else if (strcmp(name, "nbase_rebuild_hnsw") == 0) {
    dispatch_http(id_raw, "POST", "/api/admin/rebuild", "{}");
  } else {
    write_result(id_raw, "Unknown tool", true);
  }
}

int main(int argc, char **argv) {
#ifdef _WIN32
  WSADATA wsa;
  (void)WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  const char *eu = getenv("NBASE_URL");
  if (eu && eu[0]) {
    if (!parse_url(eu)) {
      fprintf(stderr, "Invalid NBASE_URL: %s\n", eu);
      return 1;
    }
  }
  const char *ek = getenv("NBASE_API_KEY");
  if (ek && ek[0]) snprintf(g_api_key, sizeof(g_api_key), "%s", ek);
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--url") == 0) {
      if (i + 1 >= argc || !parse_url(argv[i + 1])) {
        fprintf(stderr, "Invalid --url: %s\n", (i + 1 < argc) ? argv[i + 1] : "");
        return 1;
      }
      i++;
    } else if (strcmp(argv[i], "--api-key") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "Missing value for --api-key\n");
        return 1;
      }
      snprintf(g_api_key, sizeof(g_api_key), "%s", argv[++i]);
    } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
      printf("nbase-mcp %d.%d.%d\n", NBASE_VERSION_MAJOR, NBASE_VERSION_MINOR, NBASE_VERSION_PATCH);
      return 0;
    } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      fprintf(stderr, "nbase-mcp — MCP stdio server for nbase\nUsage: %s [--url http://127.0.0.1:1307] [--api-key <key>]\n", argv[0]);
      return 0;
    }
  }

  char line[65536];
  while (fgets(line, sizeof(line), stdin) != NULL) {
    char method[128] = {0};
    if (!json_str(line, "method", method, sizeof(method))) continue;
    char id_raw[64];
    if (!extract_id_raw(line, id_raw, sizeof(id_raw))) continue;
    if (strcmp(method, "initialize") == 0) {
      printf(
          "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"protocolVersion\":\"2024-11-05\","
          "\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"nbase-mcp\",\"version\":\"%d.%d.%d\"}}}\n",
          id_raw,
          NBASE_VERSION_MAJOR,
          NBASE_VERSION_MINOR,
          NBASE_VERSION_PATCH);
      fflush(stdout);
    } else if (strcmp(method, "ping") == 0) {
      printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{}}\n", id_raw);
      fflush(stdout);
    } else if (strcmp(method, "tools/list") == 0) {
      handle_tools_list(id_raw);
    } else if (strcmp(method, "tools/call") == 0) {
      handle_tools_call(id_raw, line);
    } else {
      printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}\n", id_raw);
      fflush(stdout);
    }
  }
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}
