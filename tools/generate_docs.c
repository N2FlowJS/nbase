#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct strbuf {
  char *data;
  size_t len;
  size_t cap;
  bool oom;
} strbuf_t;

static void sb_init(strbuf_t *sb) {
  sb->data = NULL;
  sb->len = 0U;
  sb->cap = 0U;
  sb->oom = false;
}

static void sb_free(strbuf_t *sb) {
  free(sb->data);
  sb->data = NULL;
  sb->len = 0U;
  sb->cap = 0U;
}

static bool sb_reserve(strbuf_t *sb, size_t extra) {
  if (sb->oom) return false;
  if (sb->len + extra + 1U <= sb->cap) return true;
  size_t new_cap = (sb->cap == 0U) ? 4096U : sb->cap;
  while (new_cap < sb->len + extra + 1U) {
    new_cap *= 2U;
  }
  char *nb = (char *)realloc(sb->data, new_cap);
  if (!nb) {
    sb->oom = true;
    return false;
  }
  sb->data = nb;
  sb->cap = new_cap;
  return true;
}

static void sb_append_n(strbuf_t *sb, const char *s, size_t n) {
  if (n == 0U || !sb_reserve(sb, n)) return;
  memcpy(sb->data + sb->len, s, n);
  sb->len += n;
  sb->data[sb->len] = '\0';
}

static void sb_append(strbuf_t *sb, const char *s) {
  sb_append_n(sb, s, strlen(s));
}

static void sb_append_ch(strbuf_t *sb, char ch) {
  sb_append_n(sb, &ch, 1U);
}

static char *read_file_all(const char *path, size_t *out_len) {
  FILE *fp = fopen(path, "rb");
  if (!fp) return NULL;
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return NULL;
  }
  long sz = ftell(fp);
  if (sz < 0 || fseek(fp, 0, SEEK_SET) != 0) {
    fclose(fp);
    return NULL;
  }
  char *buf = (char *)malloc((size_t)sz + 1U);
  if (!buf) {
    fclose(fp);
    return NULL;
  }
  size_t nread = (sz > 0) ? fread(buf, 1U, (size_t)sz, fp) : 0U;
  fclose(fp);
  if (nread != (size_t)sz) {
    free(buf);
    return NULL;
  }
  buf[sz] = '\0';
  if (out_len) *out_len = (size_t)sz;
  return buf;
}

static bool write_or_check(const char *path, const strbuf_t *sb, bool check_mode) {
  size_t cur_len = 0U;
  char *cur = read_file_all(path, &cur_len);
  const char *content = sb->data ? sb->data : "";
  bool same = (cur != NULL && cur_len == sb->len && memcmp(cur, content, sb->len) == 0);
  free(cur);

  if (same) {
    if (!check_mode) {
      printf("Up to date: %s\n", path);
    }
    return true;
  }
  if (check_mode) {
    fprintf(stderr, "Out-of-date generated doc: %s\n", path);
    return false;
  }
  FILE *fp = fopen(path, "wb");
  if (!fp) {
    fprintf(stderr, "Failed to write %s\n", path);
    return false;
  }
  size_t wr = (sb->len > 0U) ? fwrite(content, 1U, sb->len, fp) : 0U;
  fclose(fp);
  if (wr != sb->len) {
    fprintf(stderr, "Short write to %s\n", path);
    return false;
  }
  printf("Generated %s (%llu bytes)\n", path, (unsigned long long)sb->len);
  return true;
}

static bool parse_version_token(const char *v, char out_ver[64]) {
  size_t i = 0U;
  while (v[i] != '\0' && (isdigit((unsigned char)v[i]) || v[i] == '.') && i + 1U < 64U) {
    out_ver[i] = v[i];
    i++;
  }
  out_ver[i] = '\0';
  return i > 0U;
}

static void extract_version(char out_ver[64]) {
  char *conf = read_file_all("project.conf", NULL);
  if (conf) {
    const char *line = conf;
    while (line && *line != '\0') {
      if (strncmp(line, "VERSION=", 8) == 0 && parse_version_token(line + 8, out_ver)) {
        free(conf);
        return;
      }
      const char *nl = strchr(line, '\n');
      line = nl ? (nl + 1) : NULL;
    }
    free(conf);
  }

  char *cmake = read_file_all("CMakeLists.txt", NULL);
  if (cmake) {
    const char *p = strstr(cmake, "project(libnbase");
    if (p) {
      const char *v = strstr(p, "VERSION ");
      if (v && parse_version_token(v + 8, out_ver)) {
        free(cmake);
        return;
      }
    }
    free(cmake);
  }
  snprintf(out_ver, 64U, "unknown");
}

static bool starts_with(const char *s, const char *prefix) {
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

static bool is_c_decl_start(const char *s) {
  static const char *const prefixes[] = {
      "nbase_status_t ",
      "nbase_http_config_t ",
      "nbase_config_t ",
      "nbase_search_options_t ",
      "nbase_ivfpq_config_t ",
      "nbase_lsh_config_t ",
      "nbase_clustered_config_t ",
      "nbase_bm25_config_t ",
      "nbase_pdb_config_t ",
      "uint",
      "int ",
      "size_t ",
      "bool ",
      "float ",
      "double ",
      "const char *",
      "void ",
  };
  if (strstr(s, "typedef") != NULL || strchr(s, '(') == NULL) return false;
  if (s[0] == '#' || s[0] == '/' || s[0] == '*') return false;
  for (size_t i = 0U; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
    if (starts_with(s, prefixes[i])) return true;
  }
  return false;
}

static bool generate_c_api(const char *ver, bool check_mode) {
  char *src = read_file_all("include/nbase.h", NULL);
  if (!src) {
    fprintf(stderr, "Failed to read include/nbase.h\n");
    return false;
  }

  strbuf_t decls;
  sb_init(&decls);
  strbuf_t cur;
  sb_init(&cur);
  bool in_decl = false;
  size_t count = 0U;

  char *line = src;
  while (line && *line != '\0') {
    char *eol = strchr(line, '\n');
    if (eol) *eol = '\0';

    char *s = line;
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    size_t slen = strlen(s);
    while (slen > 0U && (s[slen - 1U] == ' ' || s[slen - 1U] == '\t' || s[slen - 1U] == '\r')) {
      s[--slen] = '\0';
    }

    if (!in_decl) {
      if (is_c_decl_start(s)) {
        cur.len = 0U;
        sb_append(&cur, s);
        if (slen > 0U && s[slen - 1U] == ';') {
          sb_append(&decls, cur.data);
          sb_append_ch(&decls, '\n');
          count++;
        } else {
          in_decl = true;
        }
      }
    } else if (slen > 0U) {
      sb_append_ch(&cur, ' ');
      sb_append(&cur, s);
      if (s[slen - 1U] == ';') {
        sb_append(&decls, cur.data);
        sb_append_ch(&decls, '\n');
        count++;
        in_decl = false;
      }
    }

    line = eol ? (eol + 1) : NULL;
  }

  strbuf_t out;
  sb_init(&out);
  char hdr[512];
  snprintf(
      hdr,
      sizeof(hdr),
      "# C11 Public API Reference (`v%s`)\n\n"
      "> **Auto-generated** from [`include/nbase.h`](../include/nbase.h) by `tools/generate_docs.c` (pure C11). Do not edit manually.\n\n"
      "Total public C11 declarations: **%llu**\n\n"
      "```c\n",
      ver,
      (unsigned long long)count);
  sb_append(&out, hdr);
  if (decls.data) sb_append(&out, decls.data);
  sb_append(&out, "```\n");

  bool ok = !out.oom && write_or_check("docs/generated-c-api.md", &out, check_mode);
  sb_free(&out);
  sb_free(&cur);
  sb_free(&decls);
  free(src);
  return ok;
}

static int cmp_cstr_ptr(const void *a, const void *b) {
  const char *sa = *(const char *const *)a;
  const char *sb = *(const char *const *)b;
  return strcmp(sa, sb);
}

static bool generate_http_api(const char *ver, bool check_mode) {
  char *src = read_file_all("src/http_server.c", NULL);
  if (!src) {
    fprintf(stderr, "Failed to read src/http_server.c\n");
    return false;
  }

  const char *start = strstr(src, "static void dispatch_request(");
  const char *end = start ? strstr(start, "static bool hdr_has_token_ci(") : NULL;
  if (!start || !end || end <= start) {
    fprintf(stderr, "Failed to locate dispatch_request in src/http_server.c\n");
    free(src);
    return false;
  }

  char *paths[256];
  size_t path_cnt = 0U;
  const char *p = start;
  while ((p = strstr(p, "strcmp(path, \"")) != NULL && p < end) {
    p += 14;
    const char *q = strchr(p, '"');
    if (!q || q >= end) break;
    size_t plen = (size_t)(q - p);
    if (plen > 0U && p[0] == '/' && path_cnt < 256U) {
      bool dup = false;
      for (size_t i = 0U; i < path_cnt; i++) {
        if (strlen(paths[i]) == plen && strncmp(paths[i], p, plen) == 0) {
          dup = true;
          break;
        }
      }
      if (!dup) {
        char *copy = (char *)malloc(plen + 1U);
        if (copy) {
          memcpy(copy, p, plen);
          copy[plen] = '\0';
          paths[path_cnt++] = copy;
        }
      }
    }
    p = q + 1;
  }

  qsort(paths, path_cnt, sizeof(paths[0]), cmp_cstr_ptr);

  strbuf_t out;
  sb_init(&out);
  char hdr[512];
  snprintf(
      hdr,
      sizeof(hdr),
      "# HTTP/1.1 REST API Reference (`v%s`)\n\n"
      "> **Auto-generated** from [`src/http_server.c`](../src/http_server.c) by `tools/generate_docs.c` (pure C11). Do not edit manually.\n\n"
      "## Exact Routes (%llu)\n\n"
      "| Path |\n"
      "|---|\n",
      ver,
      (unsigned long long)path_cnt);
  sb_append(&out, hdr);
  for (size_t i = 0U; i < path_cnt; i++) {
    sb_append(&out, "| `");
    sb_append(&out, paths[i]);
    sb_append(&out, "` |\n");
    free(paths[i]);
  }

  sb_append(
      &out,
      "\n## Parameterized & Collection Routes\n\n"
      "| Pattern | Methods | Description |\n"
      "|---|---|---|\n"
      "| `/api/collections/:name/*` | `ANY` | Scoped multi-collection proxy (all `/api/*` and `/stats` routes apply to `:name`; supports LRU unload & lazy reload) |\n"
      "| `/api/collections/:name` | `GET, DELETE` | Get collection info (without waking unloaded collections) or delete a non-default collection |\n"
      "| `/api/collections/:name/rows/upsert` | `POST` | Upsert a `dim: 0` table row (`pk`, columns, `ttl_sec`, `if_absent` / `if_match`, `atomic_inc`) |\n"
      "| `/api/collections/:name/rows/query` | `POST` | Query `dim: 0` table rows with structured metadata filter, sorting, and pagination |\n"
      "| `/api/collections/:name/rows/delete` | `POST` | Delete a `dim: 0` table row by JSON primary key (`{\"pk\": \"...\"}`) |\n"
      "| `/api/collections/:name/rows` | `GET, POST` | List/sort paginated `dim: 0` table rows or upsert a row |\n"
      "| `/api/collections/:name/rows/:pk` | `GET, DELETE` | Get or delete a `dim: 0` table row by primary key |\n"
      "| `/api/collections/:name/stats` | `GET` | Get `dim: 0` table row, slot, tombstone, and memory statistics |\n"
      "| `/api/collections/:name/health` | `GET` | Check `dim: 0` table collection readiness |\n"
      "| `/api/collections/:name/admin/save` | `POST` | Checkpoint `table.nbwt` WAL into `table.nbt` snapshot |\n"
      "| `/api/collections/:name/admin/checkpoint` | `POST` | Snapshot `table.nbt` and truncate `table.nbwt` WAL |\n"
      "| `/api/collections/:name/admin/compact` | `POST` | Rewrite `table.nbt` reclaiming deleted/expired tombstones |\n"
      "| `/api/collections/:name/admin/sweep` | `POST` | Sweep expired TTL rows and persist WAL tombstones |\n"
      "| `/api/vectors/:id` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector record CRUD |\n"
      "| `/api/vectors/:id/exists` | `GET` | Check whether vector ID exists |\n"
      "| `/api/vectors/:id/similar` | `GET, POST` | Find vectors similar to `:id` |\n"
      "| `/api/vectors/:id/metadata` | `GET, HEAD, PUT, PATCH, DELETE` | Single vector metadata CRUD |\n"
      "| `/api/vectors/:id/text` | `GET, HEAD, PUT, DELETE` | Single vector searchable text CRUD |\n"
      "\n## Authentication\n\n"
      "- Public routes (no Bearer token required): `/health`, `/metrics`, and Studio static assets when `--studio-dir` is enabled.\n"
      "- All other `/api/*` and `/stats` routes require `Authorization: Bearer <NBASE_API_KEY>` when `--api-key` is configured.\n");

  bool ok = !out.oom && write_or_check("docs/generated-http-api.md", &out, check_mode);
  sb_free(&out);
  free(src);
  return ok;
}

static bool extract_usage(const char *file_path, const char *prog_name, strbuf_t *out) {
  char *src = read_file_all(file_path, NULL);
  if (!src) return false;
  const char *p = strstr(src, "static void print_usage(const char *prog)");
  if (!p) {
    free(src);
    return false;
  }
  const char *end = strstr(p, "\n}");
  if (!end) {
    free(src);
    return false;
  }

  strbuf_t raw;
  sb_init(&raw);
  const char *c = p;
  while (c < end) {
    const char *q1 = strchr(c, '"');
    if (!q1 || q1 >= end) break;
    c = q1 + 1;
    while (c < end && *c != '"') {
      if (*c == '\\' && c + 1 < end) {
        c++;
        if (*c == 'n') {
          sb_append_ch(&raw, '\n');
        } else if (*c == 't') {
          sb_append_ch(&raw, '\t');
        } else {
          sb_append_ch(&raw, *c);
        }
      } else if (*c == '%' && c + 1 < end && c[1] == 's') {
        sb_append(&raw, prog_name);
        c++;
      } else if (*c == '%' && c + 1 < end && c[1] == '%') {
        sb_append_ch(&raw, '%');
        c++;
      } else {
        sb_append_ch(&raw, *c);
      }
      c++;
    }
    if (c < end) c++;
  }

  if (raw.data) {
    while (raw.len > 0U && (raw.data[raw.len - 1U] == '\n' || raw.data[raw.len - 1U] == ' ')) {
      raw.data[--raw.len] = '\0';
    }
    sb_append(out, raw.data);
  }
  sb_free(&raw);
  free(src);
  return true;
}

static bool generate_cli_docs(const char *ver, bool check_mode) {
  strbuf_t out;
  sb_init(&out);
  char hdr[512];
  snprintf(
      hdr,
      sizeof(hdr),
      "# CLI & Daemon Reference (`v%s`)\n\n"
      "> **Auto-generated** from [`apps/nbased.c`](../apps/nbased.c) and [`apps/nbase_cli.c`](../apps/nbase_cli.c) by `tools/generate_docs.c` (pure C11). Do not edit manually.\n\n"
      "## `nbased` (HTTP/WAL Daemon)\n\n"
      "```text\n",
      ver);
  sb_append(&out, hdr);
  if (!extract_usage("apps/nbased.c", "nbased", &out)) {
    fprintf(stderr, "Failed to extract usage from apps/nbased.c\n");
    sb_free(&out);
    return false;
  }
  sb_append(&out, "\n```\n\n## `nbase-cli` (Offline CLI & Updater)\n\n```text\n");
  if (!extract_usage("apps/nbase_cli.c", "nbase-cli", &out)) {
    fprintf(stderr, "Failed to extract usage from apps/nbase_cli.c\n");
    sb_free(&out);
    return false;
  }
  sb_append(&out, "\n```\n");

  bool ok = !out.oom && write_or_check("docs/generated-cli.md", &out, check_mode);
  sb_free(&out);
  return ok;
}

int main(int argc, char **argv) {
  bool check_mode = false;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--check") == 0) {
      check_mode = true;
    } else {
      fprintf(stderr, "Usage: %s [--check]\n", argv[0]);
      return 1;
    }
  }

  char ver[64];
  extract_version(ver);

  bool ok1 = generate_c_api(ver, check_mode);
  bool ok2 = generate_http_api(ver, check_mode);
  bool ok3 = generate_cli_docs(ver, check_mode);
  return (ok1 && ok2 && ok3) ? 0 : 1;
}
