/* Pure C11 Hugging Face Wikipedia + Docker Model Runner multi-precision benchmark.
 * Zero Python, zero external dependencies beyond libnbase + curl (at runtime).
 *
 * Example 1 (precomputed 384d English Wikipedia embeddings):
 *   ./nbase-hf-bench --dataset maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2 --count 200 --k 10
 *
 * Example 2 (Vietnamese Wikipedia + Docker Model Runner):
 *   ./nbase-hf-bench --dataset lantian520/vietnamese-wikipedia-clean --count 100 --k 10 \
 *     --embed-url http://127.0.0.1:12434/engines/llama.cpp/v1 --model ai/qwen3-embedding
 */
#define _POSIX_C_SOURCE 200809L

#include "nbase.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static char *shell_quote(const char *s) {
  size_t len = strlen(s);
  char *out = malloc(len * 4U + 3U);
  if (!out) return NULL;
  size_t j = 0U;
  out[j++] = '\'';
  for (size_t i = 0U; i < len; i++) {
    if (s[i] == '\'') {
      out[j++] = '\'';
      out[j++] = '\\';
      out[j++] = '\'';
      out[j++] = '\'';
    } else {
      out[j++] = s[i];
    }
  }
  out[j++] = '\'';
  out[j] = '\0';
  return out;
}

static char *http_exec(const char *cmd) {
  FILE *fp = popen(cmd, "r");
  if (!fp) return NULL;
  size_t cap = 65536U;
  size_t len = 0U;
  char *buf = malloc(cap);
  if (!buf) {
    pclose(fp);
    return NULL;
  }
  for (;;) {
    if (len + 16384U + 1U > cap) {
      cap *= 2U;
      char *tmp = realloc(buf, cap);
      if (!tmp) {
        free(buf);
        pclose(fp);
        return NULL;
      }
      buf = tmp;
    }
    size_t n = fread(buf + len, 1, 16384U, fp);
    len += n;
    if (n == 0U) break;
  }
  buf[len] = '\0';
  int rc = pclose(fp);
  if (rc != 0) {
    free(buf);
    return NULL;
  }
  return buf;
}

static char *fetch_hf_rows(const char *dataset, uint32_t offset, uint32_t length) {
  char url[512];
  snprintf(url, sizeof(url),
           "https://datasets-server.huggingface.co/rows?dataset=%s&config=default&split=train&offset=%u&length=%u",
           dataset, offset, length);
  char *qu = shell_quote(url);
  if (!qu) return NULL;
  char cmd[768];
  snprintf(cmd, sizeof(cmd), "curl -sS --fail --max-time 30 %s", qu);
  free(qu);
  return http_exec(cmd);
}

static bool parse_float_array(const char *p, float **out_vec, uint32_t *out_dim) {
  while (*p && *p != '[') p++;
  if (*p != '[') return false;
  p++;
  uint32_t cap = 384U;
  uint32_t n = 0U;
  float *v = malloc((size_t)cap * sizeof(float));
  if (!v) return false;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
    if (*p == ']') break;
    char *end = NULL;
    float val = strtof(p, &end);
    if (end == p) {
      free(v);
      return false;
    }
    if (n == cap) {
      cap *= 2U;
      float *tmp = realloc(v, (size_t)cap * sizeof(float));
      if (!tmp) {
        free(v);
        return false;
      }
      v = tmp;
    }
    v[n++] = val;
    p = end;
  }
  if (n == 0U) {
    free(v);
    return false;
  }
  *out_vec = v;
  *out_dim = n;
  return true;
}

static float l2_sq(const float *a, const float *b, uint32_t dim) {
  double sum = 0.0;
  for (uint32_t i = 0U; i < dim; i++) {
    double d = (double)a[i] - (double)b[i];
    sum += d * d;
  }
  return (float)sum;
}

static int cmp_res(const void *a, const void *b) {
  const nbase_result_t *ra = (const nbase_result_t *)a;
  const nbase_result_t *rb = (const nbase_result_t *)b;
  if (ra->distance < rb->distance) return -1;
  if (ra->distance > rb->distance) return 1;
  return (ra->id < rb->id) ? -1 : (ra->id > rb->id ? 1 : 0);
}

static double recall_at(const nbase_result_t *act, const nbase_result_t *gt, uint32_t k) {
  uint32_t hits = 0U;
  for (uint32_t i = 0U; i < k; i++) {
    for (uint32_t j = 0U; j < k; j++) {
      if (gt[i].id == act[j].id) {
        hits++;
        break;
      }
    }
  }
  return (double)hits / (double)k;
}

static char *extract_json_string(const char *start, size_t max_len) {
  while (*start && *start != '"') start++;
  if (*start != '"') return NULL;
  start++;
  char *out = malloc(max_len + 1U);
  if (!out) return NULL;
  size_t j = 0U;
  while (*start && *start != '"' && j < max_len) {
    if (*start == '\\' && start[1]) {
      start++;
      if (*start == 'n' || *start == 'r' || *start == 't') out[j++] = ' ';
      else out[j++] = *start;
    } else {
      out[j++] = *start;
    }
    start++;
  }
  /* Back off if we truncated inside a multi-byte UTF-8 sequence */
  while (j > 0U && ((unsigned char)out[j - 1U] & 0xC0U) == 0x80U) j--;
  if (j > 0U && (unsigned char)out[j - 1U] >= 0xC0U) j--;
  out[j] = '\0';
  return out;
}

static bool embed_via_server(const char *base_url, const char *model, const char *text, float **out_vec, uint32_t *out_dim) {
  char url[512];
  size_t ulen = strlen(base_url);
  while (ulen > 0U && base_url[ulen - 1U] == '/') ulen--;
  snprintf(url, sizeof(url), "%.*s/embeddings", (int)ulen, base_url);

  size_t tlen = strlen(text);
  size_t bcap = tlen * 2U + 256U;
  char *body = malloc(bcap);
  if (!body) return false;
  size_t pos = (size_t)snprintf(body, bcap, "{\"model\":\"%s\",\"input\":\"", model);
  for (size_t i = 0U; i < tlen && pos + 8U < bcap; i++) {
    unsigned char c = (unsigned char)text[i];
    if (c == '"' || c == '\\') {
      body[pos++] = '\\';
      body[pos++] = (char)c;
    } else if (c < 0x20U) {
      body[pos++] = ' ';
    } else {
      body[pos++] = (char)c;
    }
  }
  snprintf(body + pos, bcap - pos, "\"}");

  char *qu = shell_quote(url);
  char *qb = shell_quote(body);
  free(body);
  if (!qu || !qb) {
    free(qu);
    free(qb);
    return false;
  }
  size_t ccap = strlen(qu) + strlen(qb) + 128U;
  char *cmd = malloc(ccap);
  if (!cmd) {
    free(qu);
    free(qb);
    return false;
  }
  snprintf(cmd, ccap, "curl -sS --fail --max-time 30 -X POST -H 'Content-Type: application/json' -d %s %s", qb, qu);
  free(qu);
  free(qb);

  char *resp = http_exec(cmd);
  free(cmd);
  if (!resp) return false;

  const char *emb = strstr(resp, "\"embedding\"");
  bool ok = (emb != NULL) && parse_float_array(emb + 11, out_vec, out_dim);
  free(resp);
  return ok;
}

int main(int argc, char **argv) {
  const char *dataset = "maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2";
  const char *embed_url = NULL;
  const char *model = "ai/qwen3-embedding";
  uint32_t target_count = 200U;
  uint32_t num_queries = 20U;
  uint32_t k = 10U;

  for (int i = 1; i + 1 < argc; i++) {
    if (strcmp(argv[i], "--dataset") == 0) dataset = argv[++i];
    else if (strcmp(argv[i], "--embed-url") == 0) embed_url = argv[++i];
    else if (strcmp(argv[i], "--model") == 0) model = argv[++i];
    else if (strcmp(argv[i], "--count") == 0) target_count = (uint32_t)strtoul(argv[++i], NULL, 10);
    else if (strcmp(argv[i], "--queries") == 0) num_queries = (uint32_t)strtoul(argv[++i], NULL, 10);
    else if (strcmp(argv[i], "--k") == 0) k = (uint32_t)strtoul(argv[++i], NULL, 10);
  }
  if (target_count < 20U) target_count = 20U;
  if (k < 1U) k = 1U;
  if (k > target_count) k = target_count;
  if (num_queries > target_count) num_queries = target_count;

  printf("Dataset   : %s\n", dataset);
  if (embed_url) {
    printf("Embed API : %s (model: %s)\n", embed_url, model);
  } else {
    printf("Embed API : (precomputed \"emb\" column)\n");
  }

  float *vecs = NULL;
  uint32_t dim = 0U;
  uint32_t loaded = 0U;
  uint64_t *ids = calloc((size_t)target_count, sizeof(uint64_t));
  if (!ids) return 1;

  for (uint32_t off = 0U; off < target_count; off += 100U) {
    uint32_t batch = (target_count - off < 100U) ? (target_count - off) : 100U;
    char *json = fetch_hf_rows(dataset, off, batch);
    if (!json) {
      fprintf(stderr, "Error: failed to fetch rows %u..%u from Hugging Face.\n", off, off + batch);
      free(ids);
      free(vecs);
      return 1;
    }

    const char *cursor = json;
    while (loaded < target_count) {
      const char *marker = embed_url ? strstr(cursor, "\"text\":") : strstr(cursor, "\"emb\":");
      if (!marker) break;
      float *v = NULL;
      uint32_t vdim = 0U;
      bool ok = false;
      if (embed_url) {
        char *txt = extract_json_string(marker + 7, 256U);
        if (txt && txt[0]) {
          ok = embed_via_server(embed_url, model, txt, &v, &vdim);
          if (ok && ((loaded + 1U) % 5U == 0U || loaded == 0U)) {
            printf("  embedded %u/%u (%ud)\n", loaded + 1U, target_count, vdim);
            fflush(stdout);
          }
        }
        free(txt);
        cursor = marker + 7;
      } else {
        ok = parse_float_array(marker + 6, &v, &vdim);
        cursor = marker + 6;
      }
      if (!ok || !v) {
        free(v);
        continue;
      }
      if (dim == 0U) {
        dim = vdim;
        vecs = calloc((size_t)target_count * (size_t)dim, sizeof(float));
        if (!vecs) {
          free(v);
          free(json);
          free(ids);
          return 1;
        }
      }
      if (vdim == dim) {
        memcpy(vecs + (size_t)loaded * (size_t)dim, v, (size_t)dim * sizeof(float));
        ids[loaded] = (uint64_t)(loaded + 1U);
        loaded++;
      }
      free(v);
    }
    free(json);
  }

  if (loaded < k) {
    fprintf(stderr, "Error: only loaded %u vectors (need >= %u).\n", loaded, k);
    free(vecs);
    free(ids);
    return 1;
  }
  if (num_queries > loaded) num_queries = loaded;
  printf("Loaded    : %u real Wikipedia vectors (%ud)\n\n", loaded, dim);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.enable_hnsw = true;
  nbase_db_t *db = NULL;
  if (nbase_create(&cfg, &db) != NBASE_OK) return 1;
  double t0 = now_ms();
  for (uint32_t i = 0U; i < loaded; i++) {
    if (nbase_add(db, ids[i], vecs + (size_t)i * dim, dim) != NBASE_OK) return 1;
  }
  double index_ms = now_ms() - t0;

  nbase_sq8_t *sq8 = NULL;
  uint8_t *sq8_codes = malloc((size_t)loaded * dim);
  if (nbase_sq8_train(vecs, loaded, dim, &sq8) != NBASE_OK ||
      nbase_sq8_encode(sq8, vecs, loaded, sq8_codes) != NBASE_OK) {
    return 1;
  }

  nbase_bq_t *bq = NULL;
  if (nbase_bq_train(vecs, loaded, dim, &bq) != NBASE_OK) return 1;
  uint32_t bq_words = nbase_bq_words_per_vec(bq);
  uint64_t *bq_codes = malloc((size_t)loaded * bq_words * sizeof(uint64_t));
  if (nbase_bq_encode(bq, vecs, loaded, bq_codes) != NBASE_OK) return 1;

  double r_fp32_1 = 0, r_fp32_5 = 0, r_fp32_k = 0;
  double r_sq8_1 = 0, r_sq8_5 = 0, r_sq8_k = 0;
  double r_bq_1 = 0, r_bq_5 = 0, r_bq_k = 0;
  double t_fp32 = 0, t_sq8 = 0, t_bq = 0;

  nbase_result_t *gt = malloc((size_t)loaded * sizeof(nbase_result_t));
  nbase_result_t *res = malloc((size_t)loaded * sizeof(nbase_result_t));
  uint64_t *qwords = calloc((size_t)bq_words, sizeof(uint64_t));
  uint32_t k5 = (k < 5U) ? k : 5U;

  for (uint32_t qi = 0U; qi < num_queries; qi++) {
    uint32_t qidx = (qi * loaded) / num_queries;
    const float *q = vecs + (size_t)qidx * dim;

    for (uint32_t j = 0U; j < loaded; j++) {
      gt[j].id = ids[j];
      gt[j].distance = l2_sq(q, vecs + (size_t)j * dim, dim);
    }
    qsort(gt, loaded, sizeof(nbase_result_t), cmp_res);

    uint32_t got = 0U;
    double s0 = now_ms();
    nbase_search(db, q, dim, k, NULL, res, &got);
    t_fp32 += now_ms() - s0;
    r_fp32_1 += recall_at(res, gt, 1U);
    r_fp32_5 += recall_at(res, gt, k5);
    r_fp32_k += recall_at(res, gt, k);

    s0 = now_ms();
    for (uint32_t j = 0U; j < loaded; j++) {
      res[j].id = ids[j];
      res[j].distance = nbase_sq8_l2_sq_asymmetric(sq8, q, sq8_codes + (size_t)j * dim);
    }
    qsort(res, loaded, sizeof(nbase_result_t), cmp_res);
    t_sq8 += now_ms() - s0;
    r_sq8_1 += recall_at(res, gt, 1U);
    r_sq8_5 += recall_at(res, gt, k5);
    r_sq8_k += recall_at(res, gt, k);

    s0 = now_ms();
    nbase_bq_encode(bq, q, 1U, qwords);
    for (uint32_t j = 0U; j < loaded; j++) {
      res[j].id = ids[j];
      res[j].distance = (float)nbase_bq_hamming(qwords, bq_codes + (size_t)j * bq_words, bq_words);
    }
    qsort(res, loaded, sizeof(nbase_result_t), cmp_res);
    t_bq += now_ms() - s0;
    r_bq_1 += recall_at(res, gt, 1U);
    r_bq_5 += recall_at(res, gt, k5);
    r_bq_k += recall_at(res, gt, k);
  }

  printf("HNSW index time: %.2f ms  |  Queries: %u  |  K=%u\n", index_ms, num_queries, k);
  printf("%-10s  %9s  %9s  %9s  %12s  %10s\n",
         "Precision", "Recall@1", "Recall@5", "Recall@K", "Avg Query ms", "Mem Ratio");
  printf("------------------------------------------------------------------------\n");
  printf("%-10s  %9.3f  %9.3f  %9.3f  %12.3f  %10s\n",
         "FP32 HNSW", r_fp32_1 / num_queries, r_fp32_5 / num_queries, r_fp32_k / num_queries,
         t_fp32 / num_queries, "1.0x");
  printf("%-10s  %9.3f  %9.3f  %9.3f  %12.3f  %10s\n",
         "SQ8 (8b)", r_sq8_1 / num_queries, r_sq8_5 / num_queries, r_sq8_k / num_queries,
         t_sq8 / num_queries, "4.0x");
  printf("%-10s  %9.3f  %9.3f  %9.3f  %12.3f  %10s\n",
         "BQ  (1b)", r_bq_1 / num_queries, r_bq_5 / num_queries, r_bq_k / num_queries,
         t_bq / num_queries, "32.0x");

  free(qwords);
  free(res);
  free(gt);
  free(bq_codes);
  nbase_bq_destroy(bq);
  free(sq8_codes);
  nbase_sq8_destroy(sq8);
  nbase_close(db);
  free(vecs);
  free(ids);
  return 0;
}
