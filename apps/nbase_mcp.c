#include "nbase.h"

#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET nb_sock_t;
typedef int nb_socklen_t;
typedef int nb_iolen_t;
#define NB_INVALID_SOCK INVALID_SOCKET
#define nb_close(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int nb_sock_t;
typedef socklen_t nb_socklen_t;
typedef size_t nb_iolen_t;
#define NB_INVALID_SOCK (-1)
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

static bool decode_json_str_literal(const char *p, char *out, size_t cap) {
  if (!p || *p != '"' || !out || cap == 0U) return false;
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
  return *p == '"';
}

static bool json_str(const char *json, const char *key, char *out, size_t cap) {
  char pat[96];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char *p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  while (*p == ' ' || *p == '\t' || *p == ':') p++;
  return decode_json_str_literal(p, out, cap);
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

static const char *skip_ws(const char *p) {
  while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
  return p;
}

static const char *skip_json_string(const char *p) {
  if (!p || *p != '"') return NULL;
  p++;
  while (*p != '\0') {
    if (*p == '\\') {
      p++;
      if (*p == '\0') return NULL;
      p++;
      continue;
    }
    if (*p == '"') return p + 1;
    p++;
  }
  return NULL;
}

static const char *skip_json_compound(const char *p, char open_ch, char close_ch) {
  if (!p || *p != open_ch) return NULL;
  int depth = 0;
  while (*p != '\0') {
    if (*p == '"') {
      p = skip_json_string(p);
      if (!p) return NULL;
      continue;
    }
    if (*p == open_ch) depth++;
    else if (*p == close_ch) {
      depth--;
      p++;
      if (depth == 0) return p;
      continue;
    }
    p++;
  }
  return NULL;
}

static const char *skip_json_value(const char *p) {
  p = skip_ws(p);
  if (!p || *p == '\0') return NULL;
  if (*p == '"') return skip_json_string(p);
  if (*p == '{') return skip_json_compound(p, '{', '}');
  if (*p == '[') return skip_json_compound(p, '[', ']');
  while (*p != '\0' && *p != ',' && *p != '}' && *p != ']' &&
         *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
    p++;
  }
  return p;
}

static const char *find_json_top_value(const char *obj, const char *key) {
  if (!obj || !key) return NULL;
  const char *p = skip_ws(obj);
  if (*p != '{') return NULL;
  p++;
  size_t klen = strlen(key);
  while (*p != '\0') {
    p = skip_ws(p);
    if (*p == '}') return NULL;
    if (*p == ',') { p++; p = skip_ws(p); }
    if (*p == '}') return NULL;
    if (*p != '"') return NULL;
    const char *ks = p + 1;
    const char *ke = skip_json_string(p);
    if (!ke) return NULL;
    size_t raw_len = (size_t)((ke - 1) - ks);
    bool match = (raw_len == klen && memcmp(ks, key, klen) == 0);
    p = skip_ws(ke);
    if (*p != ':') return NULL;
    p = skip_ws(p + 1);
    if (*p == '\0') return NULL;
    if (match) return p;
    p = skip_json_value(p);
    if (!p) return NULL;
  }
  return NULL;
}

static bool extract_id_raw(const char *line, char *out, size_t cap) {
  if (!out || cap == 0U) return false;
  const char *p = find_json_top_value(line, "id");
  if (!p) return false;
  const char *end = skip_json_value(p);
  if (!end || end == p) return false;
  size_t len = (size_t)(end - p);
  if (len == 0U || len >= cap) return false;
  memcpy(out, p, len);
  out[len] = '\0';
  return true;
}

static bool send_all(nb_sock_t fd, const char *buf, size_t len) {
  size_t sent = 0U;
  while (sent < len) {
    size_t chunk = len - sent;
    if (chunk > 65536U) chunk = 65536U;
    long n = (long)send(fd, buf + sent, (nb_iolen_t)chunk, 0);
    if (n < 0) {
#ifndef _WIN32
      if (errno == EINTR) continue;
#endif
      return false;
    }
    if (n == 0) return false;
    sent += (size_t)n;
  }
  return true;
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

  nb_sock_t fd = NB_INVALID_SOCK;
  for (struct addrinfo *it = res; it; it = it->ai_next) {
    fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
    if (fd == NB_INVALID_SOCK) continue;
#ifdef _WIN32
    DWORD timeout_ms = 10000U;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
#else
    struct timeval tv = {10, 0};
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    if (connect(fd, it->ai_addr, (nb_socklen_t)it->ai_addrlen) == 0) break;
    nb_close(fd);
    fd = NB_INVALID_SOCK;
  }
  freeaddrinfo(res);
  if (fd == NB_INVALID_SOCK) return NULL;

  size_t blen = body ? strlen(body) : 0;
  char hdr[1024];
  int hlen = snprintf(
      hdr,
      sizeof(hdr),
      "%s %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: %llu\r\n%s%s%s\r\n",
      method,
      path,
      g_host,
      (unsigned int)g_port,
      (unsigned long long)blen,
      g_api_key[0] ? "Authorization: Bearer " : "",
      g_api_key[0] ? g_api_key : "",
      g_api_key[0] ? "\r\n" : "");
  if (hlen <= 0 || (size_t)hlen >= sizeof(hdr) ||
      !send_all(fd, hdr, (size_t)hlen) ||
      (blen > 0 && !send_all(fd, body, blen))) {
    nb_close(fd);
    return NULL;
  }

  size_t cap = 8192, len = 0;
  char *raw = (char *)malloc(cap);
  if (!raw) { nb_close(fd); return NULL; }
  bool read_ok = true;
  while (1) {
    if (len + 4096 + 1 > cap) {
      size_t nc = cap * 2;
      if (nc > 4U * 1024U * 1024U) {
        read_ok = false;
        break;
      }
      char *tmp = (char *)realloc(raw, nc);
      if (!tmp) {
        read_ok = false;
        break;
      }
      raw = tmp;
      cap = nc;
    }
    size_t avail = (cap - len - 1U > 65536U) ? 65536U : (cap - len - 1U);
    long n = (long)recv(fd, raw + len, (nb_iolen_t)avail, 0);
    if (n < 0) {
#ifndef _WIN32
      if (errno == EINTR) continue;
#endif
      read_ok = false;
      break;
    }
    if (n == 0) break;
    len += (size_t)n;
  }
  nb_close(fd);
  if (!read_ok) {
    free(raw);
    return NULL;
  }
  raw[len] = '\0';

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

static bool json_top_str(const char *obj, const char *key, char *out, size_t cap) {
  const char *val = find_json_top_value(obj, key);
  if (!val || *val != '"') return false;
  return decode_json_str_literal(val, out, cap);
}

static bool extract_json_compound_raw(
    const char *json,
    const char *key,
    char open_ch,
    char close_ch,
    char *out,
    size_t cap) {
  const char *val = find_json_top_value(json, key);
  if (!val || *val != open_ch) return false;
  const char *end = skip_json_compound(val, open_ch, close_ch);
  if (!end) return false;
  size_t len = (size_t)(end - val);
  if (len == 0 || len >= cap) return false;
  memcpy(out, val, len);
  out[len] = '\0';
  return true;
}

static bool extract_json_array_raw(const char *json, const char *key, char *out, size_t cap) {
  return extract_json_compound_raw(json, key, '[', ']', out, cap);
}

static bool is_valid_collection_name(const char *s) {
  if (!s || s[0] == '\0') return false;
  size_t n = strlen(s);
  if (n > 64U) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

static bool url_encode_component(const char *src, char *dst, size_t cap) {
  static const char hex[] = "0123456789ABCDEF";
  if (!src || !dst || cap == 0U) return false;
  size_t j = 0U;
  for (size_t i = 0U; src[i] != '\0'; i++) {
    unsigned char c = (unsigned char)src[i];
    bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                      c == '.' || c == '~';
    if (unreserved) {
      if (j + 1U >= cap) return false;
      dst[j++] = (char)c;
    } else {
      if (j + 3U >= cap) return false;
      dst[j++] = '%';
      dst[j++] = hex[(c >> 4) & 0x0FU];
      dst[j++] = hex[c & 0x0FU];
    }
  }
  dst[j] = '\0';
  return true;
}

static bool parse_top_bool_opt(const char *args, const char *key, bool *out, bool *found) {
  *found = false;
  const char *v = find_json_top_value(args, key);
  if (!v) return true;
  if (strncmp(v, "null", 4) == 0 && (v[4] == ',' || v[4] == '}' || v[4] == ' ' || v[4] == '\t' || v[4] == '\r' || v[4] == '\n')) {
    return true;
  }
  *found = true;
  if (strncmp(v, "true", 4) == 0 && (v[4] == ',' || v[4] == '}' || v[4] == ' ' || v[4] == '\t' || v[4] == '\r' || v[4] == '\n')) {
    *out = true;
    return true;
  }
  if (strncmp(v, "false", 5) == 0 && (v[5] == ',' || v[5] == '}' || v[5] == ' ' || v[5] == '\t' || v[5] == '\r' || v[5] == '\n')) {
    *out = false;
    return true;
  }
  return false;
}

static bool parse_top_i64_opt(const char *args, const char *key, int64_t *out, bool *found) {
  *found = false;
  const char *v = find_json_top_value(args, key);
  if (!v) return true;
  if (strncmp(v, "null", 4) == 0 && (v[4] == ',' || v[4] == '}' || v[4] == ' ' || v[4] == '\t' || v[4] == '\r' || v[4] == '\n')) {
    return true;
  }
  *found = true;
  if (*v != '-' && !isdigit((unsigned char)*v)) return false;
  char *end = NULL;
  long long parsed = strtoll(v, &end, 10);
  if (!end || end == v) return false;
  if (*end != '\0' && *end != ',' && *end != '}' && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n') {
    return false;
  }
  *out = (int64_t)parsed;
  return true;
}

static bool parse_top_u64_opt(const char *args, const char *key, uint64_t *out, bool *found) {
  *found = false;
  const char *v = find_json_top_value(args, key);
  if (!v) return true;
  if (strncmp(v, "null", 4) == 0 && (v[4] == ',' || v[4] == '}' || v[4] == ' ' || v[4] == '\t' || v[4] == '\r' || v[4] == '\n')) {
    return true;
  }
  *found = true;
  if (!isdigit((unsigned char)*v)) return false;
  char *end = NULL;
  unsigned long long parsed = strtoull(v, &end, 10);
  if (!end || end == v) return false;
  if (*end != '\0' && *end != ',' && *end != '}' && *end != ' ' && *end != '\t' && *end != '\r' && *end != '\n') {
    return false;
  }
  *out = (uint64_t)parsed;
  return true;
}

static bool append_raw_json_obj_field(
    const char *args,
    const char *key,
    char *body,
    size_t cap,
    size_t *off,
    bool *has_err) {
  const char *v = find_json_top_value(args, key);
  if (!v) return false;
  if (strncmp(v, "null", 4) == 0 && (v[4] == ',' || v[4] == '}' || v[4] == ' ' || v[4] == '\t' || v[4] == '\r' || v[4] == '\n')) {
    return false;
  }
  char raw[32768];
  if (!extract_json_compound_raw(args, key, '{', '}', raw, sizeof(raw))) {
    *has_err = true;
    return false;
  }
  int w = snprintf(body + *off, cap - *off, ",\"%s\":%s", key, raw);
  if (w < 0 || (size_t)w >= cap - *off) {
    *has_err = true;
    return false;
  }
  *off += (size_t)w;
  return true;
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
      "{\"name\":\"nbase_rebuild_hnsw\",\"description\":\"Rebuild the HNSW vector index to restore optimal recall/latency\",\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"
      ,
      stdout);
  fputs(
      "{\"name\":\"nbase_create_table\",\"description\":\"Create a dim=0 relational/key-value table collection with O(1) primary-key lookup and WAL+snapshot durability\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}},"
      "{\"name\":\"nbase_upsert_row\",\"description\":\"Upsert a row in a dim=0 table collection by primary key pk (supports fields, ttl_sec, if_absent, if_match, atomic_inc, replace_all)\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"},\"pk\":{\"type\":\"string\"},\"fields\":{\"type\":\"object\"},\"ttl_sec\":{\"type\":\"integer\"},\"if_absent\":{\"type\":\"boolean\"},\"if_match\":{\"type\":\"object\"},\"atomic_inc\":{\"type\":\"object\"},\"replace_all\":{\"type\":\"boolean\"}},\"required\":[\"table\",\"pk\"]}},"
      "{\"name\":\"nbase_get_row\",\"description\":\"Fetch a single row from a dim=0 table collection by primary key pk\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"},\"pk\":{\"type\":\"string\"}},\"required\":[\"table\",\"pk\"]}},"
      "{\"name\":\"nbase_delete_row\",\"description\":\"Delete a row from a dim=0 table collection by primary key pk\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"},\"pk\":{\"type\":\"string\"}},\"required\":[\"table\",\"pk\"]}},"
      "{\"name\":\"nbase_query_rows\",\"description\":\"Query or list rows in a dim=0 table collection with optional structured filter, sort_by, sort_desc, limit (1..1000), and offset\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"},\"filter\":{\"type\":\"object\"},\"sort_by\":{\"type\":\"string\"},\"sort_desc\":{\"type\":\"boolean\"},\"limit\":{\"type\":\"integer\"},\"offset\":{\"type\":\"integer\"}},\"required\":[\"table\"]}},"
      "{\"name\":\"nbase_table_stats\",\"description\":\"Get active_rows, total_slots, tombstones, and memory_bytes for a dim=0 table collection\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"}},\"required\":[\"table\"]}},"
      "{\"name\":\"nbase_sweep_rows\",\"description\":\"Sweep expired TTL rows in a dim=0 table collection and persist tombstones to table.nbwt\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"}},\"required\":[\"table\"]}},"
      "{\"name\":\"nbase_table_checkpoint\",\"description\":\"Checkpoint a dim=0 table collection WAL (table.nbwt) into a compact snapshot (table.nbt)\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"}},\"required\":[\"table\"]}},"
      "{\"name\":\"nbase_table_compact\",\"description\":\"Compact tombstones and reclaim row slots in a dim=0 table collection\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"table\":{\"type\":\"string\"}},\"required\":[\"table\"]}},"
      ,
      stdout);
  fputs(
      "{\"name\":\"nbase_create_collection\",\"description\":\"Create a vector (dim 1..65536) or dim=0 table collection with optional metric and ef_construction\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"},\"dim\":{\"type\":\"integer\"},\"metric\":{\"type\":\"string\"},\"ef_construction\":{\"type\":\"integer\"}},\"required\":[\"name\",\"dim\"]}},"
      "{\"name\":\"nbase_collection_stats\",\"description\":\"Get stats for any named vector collection or dim=0 table (including default)\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}},"
      "{\"name\":\"nbase_delete_collection\",\"description\":\"Delete a non-default named collection and its persisted directory\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}}"
      "]}}\n",
      stdout);
  fflush(stdout);
}

static void dispatch_table_action(const char *id_raw, const char *args, const char *method,
                                  const char *suffix, const char *body) {
  char tbl[128] = {0};
  (void)json_top_str(args, "table", tbl, sizeof(tbl));
  if (!is_valid_collection_name(tbl)) {
    write_result(id_raw, "Invalid table name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
    return;
  }
  char path[160];
  snprintf(path, sizeof(path), "/api/collections/%s%s", tbl, suffix);
  dispatch_http(id_raw, method, path, body);
}

static void handle_tools_call(const char *id_raw, const char *line) {
  char name[64] = {0};
  const char *params = find_json_top_value(line, "params");
  if (!params || *params != '{' || !json_top_str(params, "name", name, sizeof(name))) {
    write_result(id_raw, "Missing tool name", true);
    return;
  }
  const char *args = find_json_top_value(params, "arguments");
  if (!args || *args != '{') args = "{}";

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
  } else if (strcmp(name, "nbase_create_table") == 0) {
    char tname[128] = {0};
    (void)json_top_str(args, "name", tname, sizeof(tname));
    if (!is_valid_collection_name(tname)) {
      write_result(id_raw, "Invalid table name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
      return;
    }
    char body[256];
    snprintf(body, sizeof(body), "{\"name\":\"%s\",\"dim\":0,\"kind\":\"table\"}", tname);
    dispatch_http(id_raw, "POST", "/api/collections", body);
  } else if (strcmp(name, "nbase_upsert_row") == 0) {
    char tbl[128] = {0}, pk[260] = {0}, epk[520];
    (void)json_top_str(args, "table", tbl, sizeof(tbl));
    (void)json_top_str(args, "pk", pk, sizeof(pk));
    if (!is_valid_collection_name(tbl)) {
      write_result(id_raw, "Invalid table name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
      return;
    }
    if (pk[0] == '\0' || strlen(pk) >= 256U || !json_esc_exact(pk, epk, sizeof(epk))) {
      write_result(id_raw, "Invalid or too-large row pk (1-255 bytes)", true);
      return;
    }
    bool has_ttl = false, has_if_absent = false, has_replace = false;
    bool if_absent = false, replace_all = false;
    int64_t ttl_sec = -1LL;
    if (!parse_top_i64_opt(args, "ttl_sec", &ttl_sec, &has_ttl) || (has_ttl && ttl_sec < -1LL)) {
      write_result(id_raw, "Invalid ttl_sec", true);
      return;
    }
    if (!parse_top_bool_opt(args, "if_absent", &if_absent, &has_if_absent)) {
      write_result(id_raw, "Invalid if_absent boolean", true);
      return;
    }
    if (!parse_top_bool_opt(args, "replace_all", &replace_all, &has_replace)) {
      write_result(id_raw, "Invalid replace_all boolean", true);
      return;
    }
    size_t body_cap = 65536U;
    char *body = (char *)malloc(body_cap);
    if (!body) {
      write_result(id_raw, "Out of memory", true);
      return;
    }
    size_t off = (size_t)snprintf(body, body_cap, "{\"pk\":\"%s\"", epk);
    bool obj_err = false;
    (void)append_raw_json_obj_field(args, "fields", body, body_cap, &off, &obj_err);
    (void)append_raw_json_obj_field(args, "if_match", body, body_cap, &off, &obj_err);
    (void)append_raw_json_obj_field(args, "atomic_inc", body, body_cap, &off, &obj_err);
    if (!obj_err && has_ttl) {
      int w = snprintf(body + off, body_cap - off, ",\"ttl_sec\":%lld", (long long)ttl_sec);
      if (w < 0 || (size_t)w >= body_cap - off) obj_err = true;
      else off += (size_t)w;
    }
    if (!obj_err && has_if_absent) {
      int w = snprintf(body + off, body_cap - off, ",\"if_absent\":%s", if_absent ? "true" : "false");
      if (w < 0 || (size_t)w >= body_cap - off) obj_err = true;
      else off += (size_t)w;
    }
    if (!obj_err && has_replace) {
      int w = snprintf(body + off, body_cap - off, ",\"replace_all\":%s", replace_all ? "true" : "false");
      if (w < 0 || (size_t)w >= body_cap - off) obj_err = true;
      else off += (size_t)w;
    }
    if (obj_err || off + 2U >= body_cap) {
      free(body);
      write_result(id_raw, "Invalid or too-large table upsert payload", true);
      return;
    }
    body[off++] = '}';
    body[off] = '\0';
    char path[160];
    snprintf(path, sizeof(path), "/api/collections/%s/rows/upsert", tbl);
    dispatch_http(id_raw, "POST", path, body);
    free(body);
  } else if (strcmp(name, "nbase_get_row") == 0 || strcmp(name, "nbase_delete_row") == 0) {
    char tbl[128] = {0}, pk[260] = {0}, enc_pk[800];
    (void)json_top_str(args, "table", tbl, sizeof(tbl));
    (void)json_top_str(args, "pk", pk, sizeof(pk));
    if (!is_valid_collection_name(tbl)) {
      write_result(id_raw, "Invalid table name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
      return;
    }
    if (pk[0] == '\0' || strlen(pk) >= 256U || !url_encode_component(pk, enc_pk, sizeof(enc_pk))) {
      write_result(id_raw, "Invalid or too-large row pk (1-255 bytes)", true);
      return;
    }
    char path[960];
    snprintf(path, sizeof(path), "/api/collections/%s/rows/%s", tbl, enc_pk);
    dispatch_http(id_raw, (strcmp(name, "nbase_get_row") == 0) ? "GET" : "DELETE", path, NULL);
  } else if (strcmp(name, "nbase_query_rows") == 0) {
    char tbl[128] = {0}, sort_by[128] = {0}, esort[256];
    (void)json_top_str(args, "table", tbl, sizeof(tbl));
    if (!is_valid_collection_name(tbl)) {
      write_result(id_raw, "Invalid table name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
      return;
    }
    bool has_sort = json_top_str(args, "sort_by", sort_by, sizeof(sort_by)) && sort_by[0] != '\0';
    if (has_sort && !json_esc_exact(sort_by, esort, sizeof(esort))) {
      write_result(id_raw, "Invalid sort_by field", true);
      return;
    }
    bool has_desc = false, sort_desc = false, has_lim = false, has_off = false;
    uint64_t limit = 50ULL, offset = 0ULL;
    if (!parse_top_bool_opt(args, "sort_desc", &sort_desc, &has_desc)) {
      write_result(id_raw, "Invalid sort_desc boolean", true);
      return;
    }
    if (!parse_top_u64_opt(args, "limit", &limit, &has_lim) || (has_lim && (limit == 0ULL || limit > 1000ULL))) {
      write_result(id_raw, "Invalid limit (expected 1..1000)", true);
      return;
    }
    if (!parse_top_u64_opt(args, "offset", &offset, &has_off)) {
      write_result(id_raw, "Invalid offset", true);
      return;
    }
    size_t body_cap = 40960U;
    char *body = (char *)malloc(body_cap);
    if (!body) {
      write_result(id_raw, "Out of memory", true);
      return;
    }
    size_t off = (size_t)snprintf(body, body_cap, "{\"limit\":%llu,\"offset\":%llu", (unsigned long long)limit, (unsigned long long)offset);
    bool obj_err = false;
    (void)append_raw_json_obj_field(args, "filter", body, body_cap, &off, &obj_err);
    if (!obj_err && has_sort) {
      int w = snprintf(body + off, body_cap - off, ",\"sort_by\":\"%s\"", esort);
      if (w < 0 || (size_t)w >= body_cap - off) obj_err = true;
      else off += (size_t)w;
    }
    if (!obj_err && has_desc) {
      int w = snprintf(body + off, body_cap - off, ",\"sort_desc\":%s", sort_desc ? "true" : "false");
      if (w < 0 || (size_t)w >= body_cap - off) obj_err = true;
      else off += (size_t)w;
    }
    if (obj_err || off + 2U >= body_cap) {
      free(body);
      write_result(id_raw, "Invalid or too-large query_rows payload", true);
      return;
    }
    body[off++] = '}';
    body[off] = '\0';
    char path[160];
    snprintf(path, sizeof(path), "/api/collections/%s/rows/query", tbl);
    dispatch_http(id_raw, "POST", path, body);
    free(body);
  } else if (strcmp(name, "nbase_table_stats") == 0) {
    dispatch_table_action(id_raw, args, "GET", "/stats", NULL);
  } else if (strcmp(name, "nbase_sweep_rows") == 0) {
    dispatch_table_action(id_raw, args, "POST", "/admin/sweep", "{}");
  } else if (strcmp(name, "nbase_table_checkpoint") == 0) {
    dispatch_table_action(id_raw, args, "POST", "/admin/checkpoint", "{}");
  } else if (strcmp(name, "nbase_table_compact") == 0) {
    dispatch_table_action(id_raw, args, "POST", "/admin/compact", "{}");
  } else if (strcmp(name, "nbase_create_collection") == 0) {
    char cname[128] = {0}, metric[64] = {0}, emetric[128] = {0};
    (void)json_top_str(args, "name", cname, sizeof(cname));
    if (!is_valid_collection_name(cname) || strcmp(cname, "default") == 0) {
      write_result(id_raw, "Invalid collection name (use 1-64 chars: A-Z, a-z, 0-9, _, -; not 'default')", true);
      return;
    }
    bool has_dim = false;
    uint64_t dim = 0ULL;
    if (!parse_top_u64_opt(args, "dim", &dim, &has_dim) || !has_dim || dim > 65536ULL) {
      write_result(id_raw, "Invalid dim (expected integer 0..65536)", true);
      return;
    }
    bool has_ef = false;
    uint64_t ef = 0ULL;
    if (!parse_top_u64_opt(args, "ef_construction", &ef, &has_ef) || (has_ef && (ef == 0ULL || ef > 100000ULL))) {
      write_result(id_raw, "Invalid ef_construction (expected 1..100000)", true);
      return;
    }
    bool has_metric = json_top_str(args, "metric", metric, sizeof(metric)) && metric[0] != '\0';
    if (has_metric) {
      if (strcmp(metric, "cosine") != 0 && strcmp(metric, "euclidean") != 0 &&
          strcmp(metric, "inner_product") != 0 && strcmp(metric, "squared_euclidean") != 0 &&
          strcmp(metric, "manhattan") != 0 && strcmp(metric, "chebyshev") != 0 &&
          strcmp(metric, "hamming") != 0) {
        write_result(id_raw, "Invalid metric (expected cosine, euclidean, inner_product, squared_euclidean, manhattan, chebyshev, or hamming)", true);
        return;
      }
      if (!json_esc_exact(metric, emetric, sizeof(emetric))) {
        write_result(id_raw, "Invalid metric", true);
        return;
      }
    }
    char body[512];
    int n = 0;
    if (has_metric && has_ef) {
      n = snprintf(body, sizeof(body),
                   "{\"name\":\"%s\",\"dim\":%llu,\"kind\":\"%s\",\"metric\":\"%s\",\"ef_construction\":%llu}",
                   cname, (unsigned long long)dim, (dim == 0ULL) ? "table" : "vector",
                   emetric, (unsigned long long)ef);
    } else if (has_metric) {
      n = snprintf(body, sizeof(body),
                   "{\"name\":\"%s\",\"dim\":%llu,\"kind\":\"%s\",\"metric\":\"%s\"}",
                   cname, (unsigned long long)dim, (dim == 0ULL) ? "table" : "vector", emetric);
    } else if (has_ef) {
      n = snprintf(body, sizeof(body),
                   "{\"name\":\"%s\",\"dim\":%llu,\"kind\":\"%s\",\"ef_construction\":%llu}",
                   cname, (unsigned long long)dim, (dim == 0ULL) ? "table" : "vector", (unsigned long long)ef);
    } else {
      n = snprintf(body, sizeof(body),
                   "{\"name\":\"%s\",\"dim\":%llu,\"kind\":\"%s\"}",
                   cname, (unsigned long long)dim, (dim == 0ULL) ? "table" : "vector");
    }
    if (n <= 0 || (size_t)n >= sizeof(body)) {
      write_result(id_raw, "Collection payload too large", true);
      return;
    }
    dispatch_http(id_raw, "POST", "/api/collections", body);
  } else if (strcmp(name, "nbase_collection_stats") == 0) {
    char cname[128] = {0};
    (void)json_top_str(args, "name", cname, sizeof(cname));
    if (!is_valid_collection_name(cname)) {
      write_result(id_raw, "Invalid collection name (use 1-64 chars: A-Z, a-z, 0-9, _, -)", true);
      return;
    }
    char path[160];
    snprintf(path, sizeof(path), "/api/collections/%s/stats", cname);
    dispatch_http(id_raw, "GET", path, NULL);
  } else if (strcmp(name, "nbase_delete_collection") == 0) {
    char cname[128] = {0};
    (void)json_top_str(args, "name", cname, sizeof(cname));
    if (!is_valid_collection_name(cname) || strcmp(cname, "default") == 0) {
      write_result(id_raw, "Invalid collection name (cannot delete 'default' or malformed name)", true);
      return;
    }
    char path[160];
    snprintf(path, sizeof(path), "/api/collections/%s", cname);
    dispatch_http(id_raw, "DELETE", path, NULL);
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
    if (!json_top_str(line, "method", method, sizeof(method))) continue;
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
