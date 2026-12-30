#define _POSIX_C_SOURCE 200809L

#include "nbase.h"
#include "nbase_internal.h"
#include "nbase_json.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <direct.h>
#include <sys/stat.h>
#ifdef _MSC_VER
#include <stddef.h>
#ifndef NBASE_SSIZE_T_DEFINED
#define NBASE_SSIZE_T_DEFINED
typedef ptrdiff_t ssize_t;
#endif
#endif
typedef SOCKET nb_sock_t;
#define NB_INVALID_SOCK INVALID_SOCKET
#define nb_close_sock closesocket
#define nb_mkdir(d) _mkdir(d)
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
typedef int nb_sock_t;
#define NB_INVALID_SOCK (-1)
#define nb_close_sock close
#define nb_mkdir(d) mkdir((d), 0755)
#endif

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Exit codes matching legacy docker/{backup,verify,restore}.py contract */
#define EXIT_OK 0
#define EXIT_USAGE 2
#define EXIT_INVALID_DATA 3
#define EXIT_SERVER_ERR 4
#define EXIT_IO_ERR 5
#define EXIT_CONFLICT 6
#define EXIT_PARTIAL 7

/* ---------------- Minimal pure-C11 SHA-256 ---------------- */

typedef struct nb_sha256 {
  uint8_t buf[64];
  uint32_t datalen;
  uint64_t bitlen;
  uint32_t state[8];
} nb_sha256_t;

static const uint32_t g_k256[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

static uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32U - n)); }

static void sha256_transform(nb_sha256_t *ctx, const uint8_t data[64]) {
  uint32_t m[64];
  for (uint32_t i = 0U; i < 16U; i++) {
    m[i] = ((uint32_t)data[i * 4U] << 24) | ((uint32_t)data[i * 4U + 1U] << 16) |
           ((uint32_t)data[i * 4U + 2U] << 8) | ((uint32_t)data[i * 4U + 3U]);
  }
  for (uint32_t i = 16U; i < 64U; i++) {
    uint32_t s0 = rotr32(m[i - 15U], 7U) ^ rotr32(m[i - 15U], 18U) ^ (m[i - 15U] >> 3U);
    uint32_t s1 = rotr32(m[i - 2U], 17U) ^ rotr32(m[i - 2U], 19U) ^ (m[i - 2U] >> 10U);
    m[i] = m[i - 16U] + s0 + m[i - 7U] + s1;
  }
  uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
  uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
  for (uint32_t i = 0U; i < 64U; i++) {
    uint32_t S1 = rotr32(e, 6U) ^ rotr32(e, 11U) ^ rotr32(e, 25U);
    uint32_t ch = (e & f) ^ ((~e) & g);
    uint32_t t1 = h + S1 + ch + g_k256[i] + m[i];
    uint32_t S0 = rotr32(a, 2U) ^ rotr32(a, 13U) ^ rotr32(a, 22U);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g; g = f; f = e; e = d + t1;
    d = c; c = b; b = a; a = t1 + t2;
  }
  ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
  ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(nb_sha256_t *ctx) {
  ctx->datalen = 0U;
  ctx->bitlen = 0ULL;
  ctx->state[0] = 0x6a09e667U; ctx->state[1] = 0xbb67ae85U;
  ctx->state[2] = 0x3c6ef372U; ctx->state[3] = 0xa54ff53aU;
  ctx->state[4] = 0x510e527fU; ctx->state[5] = 0x9b05688cU;
  ctx->state[6] = 0x1f83d9abU; ctx->state[7] = 0x5be0cd19U;
}

static void sha256_update(nb_sha256_t *ctx, const uint8_t *data, size_t len) {
  for (size_t i = 0U; i < len; i++) {
    ctx->buf[ctx->datalen++] = data[i];
    if (ctx->datalen == 64U) {
      sha256_transform(ctx, ctx->buf);
      ctx->bitlen += 512ULL;
      ctx->datalen = 0U;
    }
  }
}

static void sha256_final_hex(nb_sha256_t *ctx, char out_hex[65]) {
  uint32_t i = ctx->datalen;
  ctx->buf[i++] = 0x80U;
  if (i > 56U) {
    while (i < 64U) ctx->buf[i++] = 0U;
    sha256_transform(ctx, ctx->buf);
    i = 0U;
  }
  while (i < 56U) ctx->buf[i++] = 0U;
  ctx->bitlen += (uint64_t)ctx->datalen * 8ULL;
  for (int b = 7; b >= 0; b--) {
    ctx->buf[56 + (7 - b)] = (uint8_t)((ctx->bitlen >> (b * 8)) & 0xffU);
  }
  sha256_transform(ctx, ctx->buf);
  uint8_t hash[32];
  for (uint32_t j = 0U; j < 4U; j++) {
    for (uint32_t k = 0U; k < 8U; k++) {
      hash[k * 4U + j] = (uint8_t)((ctx->state[k] >> (24U - j * 8U)) & 0xffU);
    }
  }
  static const char hex[] = "0123456789abcdef";
  for (uint32_t j = 0U; j < 32U; j++) {
    out_hex[j * 2U] = hex[(hash[j] >> 4) & 0x0fU];
    out_hex[j * 2U + 1U] = hex[hash[j] & 0x0fU];
  }
  out_hex[64] = '\0';
}

static bool file_sha256_hex(const char *path, char out_hex[65]) {
  FILE *fp = fopen(path, "rb");
  if (!fp) return false;
  nb_sha256_t ctx;
  sha256_init(&ctx);
  uint8_t buf[8192];
  size_t nread;
  while ((nread = fread(buf, 1U, sizeof(buf), fp)) > 0U) {
    sha256_update(&ctx, buf, nread);
  }
  bool ok = (ferror(fp) == 0);
  fclose(fp);
  if (!ok) return false;
  sha256_final_hex(&ctx, out_hex);
  return true;
}

/* ---------------- Minimal HTTP/1.1 client ---------------- */

typedef struct nb_http_resp {
  int status;
  char *body;
  size_t body_len;
} nb_http_resp_t;

static bool valid_header_value(const char *s) {
  if (!s) return false;
  for (size_t i = 0U; s[i] != '\0'; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20U || c == 0x7fU) return false;
  }
  return true;
}

static bool valid_collection_name(const char *s) {
  if (!s || s[0] == '\0') return false;
  size_t len = strlen(s);
  if (len == 0U || len > 64U) return false;
  for (size_t i = 0U; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!(isalnum(c) || c == '_' || c == '-')) return false;
  }
  return true;
}

static bool build_collection_path(char *out, size_t cap, const char *collection, const char *subpath) {
  if (!out || cap == 0U || !subpath) return false;
  int n = 0;
  if (!collection || collection[0] == '\0' || strcmp(collection, "default") == 0) {
    n = snprintf(out, cap, "%s", subpath);
  } else {
    const char *rel = (strncmp(subpath, "/api/", 5U) == 0) ? (subpath + 4U) : subpath;
    n = snprintf(out, cap, "/api/collections/%s%s", collection, rel);
  }
  return n >= 0 && (size_t)n < cap;
}

static bool valid_port_str(const char *s, size_t len) {
  if (len == 0U || len > 5U) return false;
  unsigned long v = 0UL;
  for (size_t i = 0U; i < len; i++) {
    if (!isdigit((unsigned char)s[i])) return false;
    v = v * 10UL + (unsigned long)(s[i] - '0');
  }
  return v >= 1UL && v <= 65535UL;
}

static bool parse_base_url(const char *url, char host[128], char port[16], bool *out_is_ipv6) {
  if (!url || !host || !port) return false;
  if (out_is_ipv6) *out_is_ipv6 = false;
  const char *p = url;
  if (strncmp(p, "http://", 7U) == 0) {
    p += 7;
  } else {
    fprintf(stderr, "Only http:// URLs are supported by nbase-backup: %s\n", url);
    return false;
  }
  const char *slash = strchr(p, '/');
  if (slash && slash[1] != '\0') {
    fprintf(stderr, "Base URL must not include a path suffix: %s\n", url);
    return false;
  }
  size_t hplen = slash ? (size_t)(slash - p) : strlen(p);
  if (hplen == 0U || hplen >= 140U) return false;

  const char *host_start = p;
  size_t host_len = 0U;
  const char *port_start = "80";
  size_t port_len = 2U;

  if (p[0] == '[') {
    const char *rb = (const char *)memchr(p + 1, ']', hplen - 1U);
    if (!rb || rb == p + 1) return false;
    host_start = p + 1;
    host_len = (size_t)(rb - host_start);
    if (out_is_ipv6) *out_is_ipv6 = true;
    size_t consumed = (size_t)(rb - p) + 1U;
    if (consumed < hplen) {
      if (p[consumed] != ':') return false;
      port_start = p + consumed + 1U;
      port_len = hplen - consumed - 1U;
      if (!valid_port_str(port_start, port_len)) return false;
    }
  } else {
    const char *colon = (const char *)memchr(p, ':', hplen);
    if (colon) {
      host_len = (size_t)(colon - p);
      port_start = colon + 1;
      port_len = hplen - host_len - 1U;
      if (!valid_port_str(port_start, port_len)) return false;
    } else {
      host_len = hplen;
    }
  }

  if (host_len == 0U || host_len >= 128U || port_len >= 16U) return false;
  for (size_t i = 0U; i < host_len; i++) {
    unsigned char c = (unsigned char)host_start[i];
    if (c <= 0x20U || c == 0x7fU || c == '@') return false;
  }
  memcpy(host, host_start, host_len);
  host[host_len] = '\0';
  memcpy(port, port_start, port_len);
  port[port_len] = '\0';
  return true;
}

static bool nb_http_request(
    const char *base_url,
    const char *api_key,
    const char *method,
    const char *path,
    const char *body,
    size_t body_len,
    nb_http_resp_t *out) {
  memset(out, 0, sizeof(*out));
  if (api_key && api_key[0] != '\0' && !valid_header_value(api_key)) return false;
  char host[128], port[16];
  bool is_ipv6 = false;
  if (!parse_base_url(base_url, host, port, &is_ipv6)) return false;

  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, port, &hints, &res) != 0) return false;

  nb_sock_t fd = NB_INVALID_SOCK;
  for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
    fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd == NB_INVALID_SOCK) continue;
#ifdef _WIN32
    if (connect(fd, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
#else
    if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
#endif
    nb_close_sock(fd);
    fd = NB_INVALID_SOCK;
  }
  freeaddrinfo(res);
  if (fd == NB_INVALID_SOCK) return false;

  char host_hdr[148];
  if (is_ipv6) {
    snprintf(host_hdr, sizeof(host_hdr), "[%s]:%s", host, port);
  } else {
    snprintf(host_hdr, sizeof(host_hdr), "%s:%s", host, port);
  }

  char hdr[1024];
  int hlen;
  if (api_key && api_key[0] != '\0') {
    hlen = snprintf(
        hdr,
        sizeof(hdr),
        "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n"
        "Authorization: Bearer %s\r\nContent-Type: application/json\r\nContent-Length: %llu\r\n\r\n",
        method, path, host_hdr, api_key, (unsigned long long)body_len);
  } else {
    hlen = snprintf(
        hdr,
        sizeof(hdr),
        "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n"
        "Content-Type: application/json\r\nContent-Length: %llu\r\n\r\n",
        method, path, host_hdr, (unsigned long long)body_len);
  }
  if (hlen <= 0 || (size_t)hlen >= sizeof(hdr)) {
    nb_close_sock(fd);
    return false;
  }

  size_t off = 0U;
  while (off < (size_t)hlen) {
    size_t chunk = (size_t)hlen - off;
#ifdef _WIN32
    int n = send(fd, hdr + off, (int)(chunk > 65536U ? 65536U : chunk), 0);
#else
    int n = (int)send(fd, hdr + off, chunk, 0);
#endif
    if (n <= 0) { nb_close_sock(fd); return false; }
    off += (size_t)n;
  }
  off = 0U;
  while (off < body_len) {
    size_t chunk = body_len - off;
#ifdef _WIN32
    int n = send(fd, body + off, (int)(chunk > 65536U ? 65536U : chunk), 0);
#else
    int n = (int)send(fd, body + off, chunk, 0);
#endif
    if (n <= 0) { nb_close_sock(fd); return false; }
    off += (size_t)n;
  }

  size_t cap = 16384U;
  size_t len = 0U;
  char *buf = (char *)malloc(cap);
  if (!buf) { nb_close_sock(fd); return false; }
  while (true) {
    if (len + 4096U + 1U > cap) {
      if (cap > (128U * 1024U * 1024U)) { free(buf); nb_close_sock(fd); return false; }
      cap *= 2U;
      char *nb = (char *)realloc(buf, cap);
      if (!nb) { free(buf); nb_close_sock(fd); return false; }
      buf = nb;
    }
    int n = (int)recv(fd, buf + len, 4096U, 0);
    if (n <= 0) break;
    len += (size_t)n;
  }
  nb_close_sock(fd);
  buf[len] = '\0';

  char *sep = strstr(buf, "\r\n\r\n");
  if (!sep) { free(buf); return false; }
  int code = 0;
  if (sscanf(buf, "HTTP/%*d.%*d %d", &code) != 1) { free(buf); return false; }
  char *bstart = sep + 4;
  size_t blen = len - (size_t)(bstart - buf);
  char *bcopy = (char *)malloc(blen + 1U);
  if (!bcopy) { free(buf); return false; }
  memcpy(bcopy, bstart, blen);
  bcopy[blen] = '\0';
  free(buf);
  out->status = code;
  out->body = bcopy;
  out->body_len = blen;
  return true;
}

static bool path_exists_any(const char *path) {
  if (!path || path[0] == '\0') return false;
#ifdef _WIN32
  struct _stat sb;
  return _stat(path, &sb) == 0;
#else
  struct stat sb;
  return stat(path, &sb) == 0;
#endif
}

static bool is_regular_file_path(const char *path) {
  if (!path || path[0] == '\0') return false;
#ifdef _WIN32
  struct _stat sb;
  return (_stat(path, &sb) == 0) && ((sb.st_mode & _S_IFMT) == _S_IFREG);
#else
  struct stat sb;
  return (stat(path, &sb) == 0) && S_ISREG(sb.st_mode);
#endif
}

static void fprint_json_escaped(FILE *fp, const char *s) {
  fputc('"', fp);
  if (s) {
    for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
      switch (*p) {
        case '"': fputs("\\\"", fp); break;
        case '\\': fputs("\\\\", fp); break;
        case '\b': fputs("\\b", fp); break;
        case '\f': fputs("\\f", fp); break;
        case '\n': fputs("\\n", fp); break;
        case '\r': fputs("\\r", fp); break;
        case '\t': fputs("\\t", fp); break;
        default:
          if (*p < 0x20U) fprintf(fp, "\\u%04x", (unsigned int)*p);
          else fputc((int)*p, fp);
          break;
      }
    }
  }
  fputc('"', fp);
}

static void print_json_escaped(const char *s) {
  fprint_json_escaped(stdout, s);
}

static bool verify_ndjson_file(
    const char *ndjson_path,
    uint64_t *out_count,
    uint32_t *out_dim,
    char out_sha[65]) {
  if (!is_regular_file_path(ndjson_path)) {
    fprintf(stderr, "Not a regular backup file: %s\n", ndjson_path ? ndjson_path : "(null)");
    return false;
  }
  FILE *fp = fopen(ndjson_path, "rb");
  if (!fp) {
    fprintf(stderr, "Cannot open backup file: %s\n", ndjson_path);
    return false;
  }

  uint64_t count = 0ULL;
  uint32_t dim = 0U;
  char *line = NULL;
  size_t cap = 0U;
  ssize_t nread;
  size_t lineno = 0U;
  bool ok = true;

  while (ok) {
    if (cap == 0U) {
      cap = 4096U;
      line = (char *)malloc(cap);
      if (!line) { ok = false; break; }
    }
    size_t pos = 0U;
    int ch;
    while ((ch = fgetc(fp)) != EOF) {
      if (pos + 2U > cap) {
        if (cap > (SIZE_MAX / 2U)) { ok = false; break; }
        cap *= 2U;
        char *nl = (char *)realloc(line, cap);
        if (!nl) { ok = false; break; }
        line = nl;
      }
      line[pos++] = (char)ch;
      if (ch == '\n') break;
    }
    if (!ok || pos == 0U) break;
    nread = (ssize_t)pos;
    lineno++;
    while (nread > 0 && (line[nread - 1] == '\n' || line[nread - 1] == '\r')) {
      line[--nread] = '\0';
    }
    if (nread == 0) continue;

    nbase_json_t *obj = NULL;
    if (nbase_json_parse(line, (size_t)nread, &obj) != NBASE_OK || !obj || obj->type != NBASE_JSON_OBJECT) {
      fprintf(stderr, "Invalid JSON at line %llu\n", (unsigned long long)lineno);
      nbase_json_free(obj);
      ok = false;
      break;
    }
    const nbase_json_t *jid = nbase_json_obj_get(obj, "id");
    const nbase_json_t *jvec = nbase_json_obj_get(obj, "vector");
    if (!jid || jid->type != NBASE_JSON_NUMBER || !jid->is_uint64 ||
        !jvec || jvec->type != NBASE_JSON_ARRAY || jvec->len == 0U ||
        jvec->len > (size_t)NBASE_MAX_DIM || !jvec->items) {
      fprintf(stderr, "Invalid record fields at line %llu\n", (unsigned long long)lineno);
      nbase_json_free(obj);
      ok = false;
      break;
    }
    bool vec_valid = true;
    for (size_t vi = 0U; vi < jvec->len; vi++) {
      const nbase_json_t *el = jvec->items[vi];
      if (!el || el->type != NBASE_JSON_NUMBER || !isfinite(el->num)) {
        vec_valid = false;
        break;
      }
    }
    if (!vec_valid) {
      fprintf(stderr, "Invalid vector element at line %llu\n", (unsigned long long)lineno);
      nbase_json_free(obj);
      ok = false;
      break;
    }
    if (dim == 0U) {
      dim = (uint32_t)jvec->len;
    } else if ((uint32_t)jvec->len != dim) {
      fprintf(stderr, "Dimension mismatch at line %llu (expected %u, got %llu)\n",
              (unsigned long long)lineno, dim, (unsigned long long)jvec->len);
      nbase_json_free(obj);
      ok = false;
      break;
    }
    nbase_json_free(obj);
    count++;
  }
  if (ok && ferror(fp)) {
    fprintf(stderr, "Read error in backup file: %s\n", ndjson_path);
    ok = false;
  }
  free(line);
  fclose(fp);
  if (!ok) return false;

  if (!file_sha256_hex(ndjson_path, out_sha)) {
    fprintf(stderr, "Failed to compute SHA-256 for %s\n", ndjson_path);
    return false;
  }

  /* Verify sidecar manifest if present */
  char mpath[1024];
  int mlen = snprintf(mpath, sizeof(mpath), "%s.manifest.json", ndjson_path);
  if (mlen < 0 || (size_t)mlen >= sizeof(mpath)) {
    fprintf(stderr, "Manifest path too long: %s.manifest.json\n", ndjson_path);
    return false;
  }
  if (path_exists_any(mpath) && !is_regular_file_path(mpath)) {
    fprintf(stderr, "Manifest is not a regular file: %s\n", mpath);
    return false;
  }
  FILE *mfp = fopen(mpath, "rb");
  if (mfp) {
    bool mok = false;
    char *mbuf = NULL;
    nbase_json_t *mobj = NULL;
    if (fseek(mfp, 0, SEEK_END) != 0) {
      fprintf(stderr, "Failed to seek manifest: %s\n", mpath);
      goto manifest_done;
    }
    long msz = ftell(mfp);
    if (msz <= 0 || msz > (16L * 1024L * 1024L) || fseek(mfp, 0, SEEK_SET) != 0) {
      fprintf(stderr, "Empty or unreadable manifest: %s\n", mpath);
      goto manifest_done;
    }
    mbuf = (char *)malloc((size_t)msz + 1U);
    if (!mbuf || fread(mbuf, 1U, (size_t)msz, mfp) != (size_t)msz) {
      fprintf(stderr, "Failed to read manifest: %s\n", mpath);
      goto manifest_done;
    }
    mbuf[msz] = '\0';
    if (nbase_json_parse(mbuf, (size_t)msz, &mobj) != NBASE_OK || !mobj || mobj->type != NBASE_JSON_OBJECT) {
      fprintf(stderr, "Invalid manifest JSON: %s\n", mpath);
      goto manifest_done;
    }
    const nbase_json_t *msha = nbase_json_obj_get(mobj, "sha256");
    const nbase_json_t *mcnt = nbase_json_obj_get(mobj, "record_count");
    const nbase_json_t *mdim = nbase_json_obj_get(mobj, "dim");
    const nbase_json_t *mcol = nbase_json_obj_get(mobj, "collection");
    if (mcol && (mcol->type != NBASE_JSON_STRING || !valid_collection_name(mcol->str))) {
      fprintf(stderr, "Invalid manifest collection: %s\n", mpath);
      goto manifest_done;
    }
    if (msha) {
      if (msha->type != NBASE_JSON_STRING || !msha->str) {
        fprintf(stderr, "Invalid manifest sha256 type: %s\n", mpath);
        goto manifest_done;
      }
      if (strcmp(msha->str, out_sha) != 0) {
        fprintf(stderr, "Manifest SHA-256 mismatch (expected %s, got %s)\n", msha->str, out_sha);
        goto manifest_done;
      }
    }
    if (mcnt) {
      if (mcnt->type != NBASE_JSON_NUMBER || !isfinite(mcnt->num) || mcnt->num < 0.0 || floor(mcnt->num) != mcnt->num) {
        fprintf(stderr, "Invalid manifest record_count: %s\n", mpath);
        goto manifest_done;
      }
      if ((uint64_t)mcnt->num != count) {
        fprintf(stderr, "Manifest record_count mismatch\n");
        goto manifest_done;
      }
    }
    if (mdim) {
      if (mdim->type != NBASE_JSON_NUMBER || !isfinite(mdim->num) || mdim->num < 0.0 || mdim->num > (double)UINT32_MAX || floor(mdim->num) != mdim->num) {
        fprintf(stderr, "Invalid manifest dim: %s\n", mpath);
        goto manifest_done;
      }
      uint32_t manifest_dim = (uint32_t)mdim->num;
      if (count == 0ULL) {
        if (manifest_dim == 0U) {
          fprintf(stderr, "Manifest dim must be > 0 for vector backup: %s\n", mpath);
          goto manifest_done;
        }
        dim = manifest_dim;
      } else if (manifest_dim != dim) {
        fprintf(stderr, "Manifest dim mismatch\n");
        goto manifest_done;
      }
    }
    mok = true;
manifest_done:
    nbase_json_free(mobj);
    free(mbuf);
    fclose(mfp);
    if (!mok) return false;
  }

  *out_count = count;
  *out_dim = dim;
  return true;
}

static int cmd_backup(const char *base_url, const char *backup_dir, const char *collection,
                      const char *api_key, bool json_mode) {
  const char *eff_coll = (collection && collection[0] != '\0') ? collection : "default";
  (void)nb_mkdir(backup_dir);
  nb_http_resp_t hr;
  if (!nb_http_request(base_url, api_key, "GET", "/health", NULL, 0U, &hr) || hr.status != 200) {
    free(hr.body);
    fprintf(stderr, "Server health check failed at %s\n", base_url);
    return EXIT_SERVER_ERR;
  }
  char version[64] = "unknown";
  nbase_json_t *hobj = NULL;
  if (nbase_json_parse(hr.body, hr.body_len, &hobj) == NBASE_OK && hobj) {
    const nbase_json_t *jv = nbase_json_obj_get(hobj, "version");
    if (jv && jv->type == NBASE_JSON_STRING) snprintf(version, sizeof(version), "%s", jv->str);
  }
  nbase_json_free(hobj);
  free(hr.body);

  char stats_path[160];
  char export_path[224];
  if (!build_collection_path(stats_path, sizeof(stats_path), eff_coll, "/stats") ||
      !build_collection_path(export_path, sizeof(export_path), eff_coll,
                             "/api/vectors/export?includeVectors=true&includeMetadata=true&includeText=true")) {
    fprintf(stderr, "Collection path too long: %s\n", eff_coll);
    return EXIT_USAGE;
  }

  nb_http_resp_t sr;
  if (!nb_http_request(base_url, api_key, "GET", stats_path, NULL, 0U, &sr) || sr.status != 200) {
    free(sr.body);
    fprintf(stderr, "Failed to fetch %s from %s\n", stats_path, base_url);
    return EXIT_SERVER_ERR;
  }
  uint32_t dim = 0U;
  char metric[64] = "euclidean";
  bool is_table = false;
  nbase_json_t *sobj = NULL;
  if (nbase_json_parse(sr.body, sr.body_len, &sobj) == NBASE_OK && sobj) {
    const nbase_json_t *jd = nbase_json_obj_get(sobj, "dim");
    const nbase_json_t *jm = nbase_json_obj_get(sobj, "metric");
    const nbase_json_t *jk = nbase_json_obj_get(sobj, "kind");
    if (jd && jd->type == NBASE_JSON_NUMBER && isfinite(jd->num) && jd->num >= 0.0) {
      dim = (uint32_t)jd->num;
    }
    if (jm && jm->type == NBASE_JSON_STRING) snprintf(metric, sizeof(metric), "%s", jm->str);
    if (jk && jk->type == NBASE_JSON_STRING && strcmp(jk->str, "table") == 0) is_table = true;
  }
  nbase_json_free(sobj);
  free(sr.body);

  if (is_table || dim == 0U) {
    fprintf(stderr, "Collection '%s' does not store vector records (dim=%u)\n", eff_coll, dim);
    return EXIT_INVALID_DATA;
  }

  nb_http_resp_t er;
  if (!nb_http_request(base_url, api_key, "GET", export_path, NULL, 0U, &er) || er.status != 200) {
    free(er.body);
    fprintf(stderr, "Export request failed at %s%s\n", base_url, export_path);
    return EXIT_SERVER_ERR;
  }

  /* Fail fast before creating backup/manifest files when disk headroom is insufficient. */
  uint64_t need_bytes = (uint64_t)er.body_len + 1024ULL;
  uint64_t margin = need_bytes / 10ULL;
  if (margin < 65536ULL) margin = 65536ULL;
  uint64_t req_bytes = (need_bytes > UINT64_MAX - margin) ? UINT64_MAX : (need_bytes + margin);
  if (nbase_check_disk_space(backup_dir, req_bytes) != NBASE_OK) {
    free(er.body);
    fprintf(stderr, "Insufficient disk space in %s (need at least %llu bytes)\n",
            backup_dir, (unsigned long long)req_bytes);
    return EXIT_IO_ERR;
  }

  time_t now = time(NULL);
  char ndjson_path[1024];
  char ndjson_tmp[1056];
  char manifest_path[1056];
  char manifest_tmp[1072];
  int np_len = (strcmp(eff_coll, "default") == 0)
                   ? snprintf(ndjson_path, sizeof(ndjson_path), "%s/nbase-backup-%llu.ndjson",
                              backup_dir, (unsigned long long)now)
                   : snprintf(ndjson_path, sizeof(ndjson_path), "%s/nbase-backup-%s-%llu.ndjson",
                              backup_dir, eff_coll, (unsigned long long)now);
  int nt_len = snprintf(ndjson_tmp, sizeof(ndjson_tmp), "%s.tmp", ndjson_path);
  int mp_len = snprintf(manifest_path, sizeof(manifest_path), "%s.manifest.json", ndjson_path);
  int mt_len = snprintf(manifest_tmp, sizeof(manifest_tmp), "%s.tmp", manifest_path);
  if (np_len < 0 || (size_t)np_len >= sizeof(ndjson_path) ||
      nt_len < 0 || (size_t)nt_len >= sizeof(ndjson_tmp) ||
      mp_len < 0 || (size_t)mp_len >= sizeof(manifest_path) ||
      mt_len < 0 || (size_t)mt_len >= sizeof(manifest_tmp)) {
    free(er.body);
    fprintf(stderr, "Backup path too long under %s\n", backup_dir);
    return EXIT_IO_ERR;
  }

  FILE *fp = fopen(ndjson_tmp, "wb");
  if (!fp) {
    free(er.body);
    fprintf(stderr, "Failed to write %s\n", ndjson_tmp);
    return EXIT_IO_ERR;
  }
  if (er.body_len > 0U && fwrite(er.body, 1U, er.body_len, fp) != er.body_len) {
    fclose(fp);
    free(er.body);
    (void)remove(ndjson_tmp);
    return EXIT_IO_ERR;
  }
  if (fflush(fp) != 0 || fclose(fp) != 0) {
    free(er.body);
    (void)remove(ndjson_tmp);
    return EXIT_IO_ERR;
  }
  free(er.body);

  uint64_t count = 0ULL;
  uint32_t vdim = 0U;
  char sha[65];
  if (!verify_ndjson_file(ndjson_tmp, &count, &vdim, sha)) {
    (void)remove(ndjson_tmp);
    return EXIT_INVALID_DATA;
  }
  if (vdim != 0U) dim = vdim;

  if (nbase_rename_replace(ndjson_tmp, ndjson_path) != 0) {
    (void)remove(ndjson_tmp);
    return EXIT_IO_ERR;
  }

  FILE *mfp = fopen(manifest_tmp, "wb");
  if (!mfp) {
    (void)remove(ndjson_path);
    return EXIT_IO_ERR;
  }
  fputs("{\"server_version\":", mfp);
  fprint_json_escaped(mfp, version);
  fputs(",\"collection\":", mfp);
  fprint_json_escaped(mfp, eff_coll);
  fprintf(mfp, ",\"dim\":%u,\"metric\":", dim);
  fprint_json_escaped(mfp, metric);
  fprintf(mfp, ",\"record_count\":%llu,\"sha256\":", (unsigned long long)count);
  fprint_json_escaped(mfp, sha);
  fputs("}\n", mfp);
  if (ferror(mfp) || fflush(mfp) != 0) {
    fclose(mfp);
    (void)remove(manifest_tmp);
    (void)remove(ndjson_path);
    return EXIT_IO_ERR;
  }
  if (fclose(mfp) != 0 || nbase_rename_replace(manifest_tmp, manifest_path) != 0) {
    (void)remove(manifest_tmp);
    (void)remove(ndjson_path);
    return EXIT_IO_ERR;
  }
  if (json_mode) {
    fputs("{\"status\":\"ok\",\"file\":", stdout);
    print_json_escaped(ndjson_path);
    fputs(",\"collection\":", stdout);
    print_json_escaped(eff_coll);
    printf(",\"dim\":%u,\"records\":%llu,\"sha256\":", dim, (unsigned long long)count);
    print_json_escaped(sha);
    fputs("}\n", stdout);
  } else {
    printf("Backup created: %s (collection=%s, %llu records, dim=%u, sha256=%s)\n",
           ndjson_path, eff_coll, (unsigned long long)count, dim, sha);
  }
  return EXIT_OK;
}

static int cmd_verify(const char *ndjson_path, bool json_mode) {
  uint64_t count = 0ULL;
  uint32_t dim = 0U;
  char sha[65];
  if (!verify_ndjson_file(ndjson_path, &count, &dim, sha)) {
    return EXIT_INVALID_DATA;
  }
  if (json_mode) {
    fputs("{\"status\":\"ok\",\"file\":", stdout);
    print_json_escaped(ndjson_path);
    printf(",\"records\":%llu,\"dim\":%u,\"sha256\":", (unsigned long long)count, dim);
    print_json_escaped(sha);
    fputs("}\n", stdout);
  } else {
    printf("Verified OK: %s (%llu records, dim=%u, sha256=%s)\n",
           ndjson_path, (unsigned long long)count, dim, sha);
  }
  return EXIT_OK;
}

static int cmd_restore(const char *base_url, const char *ndjson_path, bool upsert,
                       const char *collection, const char *api_key, bool json_mode) {
  uint64_t count = 0ULL;
  uint32_t dim = 0U;
  char sha[65];
  if (!verify_ndjson_file(ndjson_path, &count, &dim, sha)) {
    return EXIT_INVALID_DATA;
  }

  FILE *fp = fopen(ndjson_path, "rb");
  if (!fp) return EXIT_IO_ERR;
  if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return EXIT_IO_ERR; }
  long sz = ftell(fp);
  if (sz < 0 || fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return EXIT_IO_ERR; }
  char *buf = (char *)malloc((size_t)sz + 1U);
  if (!buf) { fclose(fp); return EXIT_IO_ERR; }
  size_t nread = (sz > 0) ? fread(buf, 1U, (size_t)sz, fp) : 0U;
  fclose(fp);
  if (nread != (size_t)sz) { free(buf); return EXIT_IO_ERR; }
  buf[sz] = '\0';

  const char *eff_coll = (collection && collection[0] != '\0') ? collection : "default";
  if (count == 0ULL) {
    free(buf);
    if (json_mode) {
      fputs("{\"status\":\"ok\",\"url\":", stdout);
      print_json_escaped(base_url);
      fputs(",\"collection\":", stdout);
      print_json_escaped(eff_coll);
      fputs(",\"records\":0}\n", stdout);
    } else {
      printf("Restore OK: 0 records\n");
    }
    return EXIT_OK;
  }

  char path[200];
  const char *subpath = upsert ? "/api/vectors/import?upsert=true" : "/api/vectors/import";
  if (!build_collection_path(path, sizeof(path), collection, subpath)) {
    free(buf);
    return EXIT_USAGE;
  }
  nb_http_resp_t ir;
  bool ok = nb_http_request(base_url, api_key, "POST", path, buf, (size_t)sz, &ir);
  free(buf);
  if (!ok) {
    free(ir.body);
    fprintf(stderr, "Restore request failed at %s\n", base_url);
    return EXIT_SERVER_ERR;
  }
  if (ir.status == 409) {
    free(ir.body);
    fprintf(stderr, "Restore conflict: IDs already exist (use --upsert to overwrite)\n");
    return EXIT_CONFLICT;
  }
  if (ir.status < 200 || ir.status >= 300) {
    fprintf(stderr, "Restore failed (HTTP %d): %s\n", ir.status, ir.body ? ir.body : "");
    free(ir.body);
    return EXIT_PARTIAL;
  }
  free(ir.body);
  if (json_mode) {
    fputs("{\"status\":\"ok\",\"url\":", stdout);
    print_json_escaped(base_url);
    fputs(",\"collection\":", stdout);
    print_json_escaped(eff_coll);
    printf(",\"records\":%llu}\n", (unsigned long long)count);
  } else {
    bool has_col = (collection && collection[0] != '\0');
    printf("Restore OK: %llu records restored to %s%s%s%s\n",
           (unsigned long long)count, base_url,
           has_col ? " (collection=" : "",
           has_col ? collection : "",
           has_col ? ")" : "");
  }
  return EXIT_OK;
}

static void print_backup_usage(const char *prog) {
  fprintf(
      stderr,
      "Usage:\n"
      "  %s backup <base_url> <backup_dir> [--collection <name>] [--api-key <key>] [--json]\n"
      "  %s verify <file.ndjson> [--json]\n"
      "  %s restore <base_url> <file.ndjson> [--collection <name>] [--upsert] [--api-key <key>] [--json]\n"
      "  %s --version\n",
      prog, prog, prog, prog);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  WSADATA wsa;
  (void)WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  const char *api_key = getenv("NBASE_API_KEY");
  const char *collection = NULL;
  const char *pos[8];
  int npos = 0;
  bool upsert = false;
  bool json_mode = false;
  bool usage_err = false;
  bool show_help = false;
  bool show_version = false;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      show_help = true;
    } else if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
      show_version = true;
    } else if (strcmp(argv[i], "--json") == 0) {
      json_mode = true;
    } else if (strcmp(argv[i], "--api-key") == 0) {
      if (i + 1 >= argc || argv[i + 1][0] == '\0') {
        fprintf(stderr, "Missing or empty value for --api-key\n");
        usage_err = true;
        break;
      }
      api_key = argv[++i];
    } else if (strncmp(argv[i], "--api-key=", 10U) == 0) {
      if (argv[i][10] == '\0') {
        fprintf(stderr, "Empty value for --api-key=\n");
        usage_err = true;
        break;
      }
      api_key = argv[i] + 10;
    } else if (strcmp(argv[i], "--collection") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "Missing value for --collection\n");
        usage_err = true;
        break;
      }
      collection = argv[++i];
      if (!valid_collection_name(collection)) {
        fprintf(stderr, "Invalid --collection name: %s\n", collection);
        usage_err = true;
        break;
      }
    } else if (strncmp(argv[i], "--collection=", 13U) == 0) {
      collection = argv[i] + 13;
      if (!valid_collection_name(collection)) {
        fprintf(stderr, "Invalid --collection name: %s\n", collection);
        usage_err = true;
        break;
      }
    } else if (strcmp(argv[i], "--upsert") == 0) {
      upsert = true;
    } else if (argv[i][0] == '-') {
      fprintf(stderr, "Unknown option: %s\n", argv[i]);
      usage_err = true;
      break;
    } else if (npos < 8) {
      pos[npos++] = argv[i];
    } else {
      usage_err = true;
      break;
    }
  }

  int rc = EXIT_USAGE;
  if (!usage_err && show_version) {
    printf("nbase-backup %s\n", nbase_version());
    rc = EXIT_OK;
  } else if (!usage_err && show_help) {
    print_backup_usage(argv[0]);
    rc = EXIT_OK;
  } else if (!usage_err && npos == 3 && strcmp(pos[0], "backup") == 0 && !upsert) {
    rc = cmd_backup(pos[1], pos[2], collection, api_key, json_mode);
  } else if (!usage_err && npos == 2 && strcmp(pos[0], "verify") == 0 && !upsert && !collection) {
    rc = cmd_verify(pos[1], json_mode);
  } else if (!usage_err && npos == 3 && strcmp(pos[0], "restore") == 0) {
    rc = cmd_restore(pos[1], pos[2], upsert, collection, api_key, json_mode);
  } else if (!usage_err) {
    print_backup_usage(argv[0]);
  }

#ifdef _WIN32
  WSACleanup();
#endif
  return rc;
}
