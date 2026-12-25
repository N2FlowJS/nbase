#include "test_common.h"

#include <pthread.h>
#ifndef _WIN32
#include <sched.h>
#include <time.h>
#endif
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool ivfpq_even_filter(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 2ULL) == 0ULL;
}

static void make_clustered_vectors(
    float *out,
    uint32_t clusters,
    uint32_t per_cluster,
    uint32_t dim,
    uint64_t seed) {
  uint32_t total = clusters * per_cluster;
  test_fill_vectors(out, total, dim, seed);
  for (uint32_t c = 0U; c < clusters; c++) {
    for (uint32_t i = 0U; i < per_cluster; i++) {
      float *v = out + ((size_t)c * per_cluster + i) * dim;
      for (uint32_t d = 0U; d < dim; d++) {
        v[d] = v[d] * 0.1f + ((d == (c % dim)) ? 4.0f : 0.0f);
      }
    }
  }
}

static void test_ivfpq_train_add_search_euclidean_and_save_load(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[300];
  snprintf(path, sizeof(path), "%s/index.nbiv", dir);

  const uint32_t dim = 32U;
  const uint32_t clusters = 8U;
  const uint32_t per_cluster = 120U;
  const uint32_t n = clusters * per_cluster;

  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);

  make_clustered_vectors(vecs, clusters, per_cluster, dim, 1111ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 1000ULL + i;
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 8U);
  cfg.num_centroids = 64U;
  cfg.max_iters = 15U;
  cfg.seed = 2222ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, n);
  ASSERT_EQ_U64(st.nlist, 8ULL);

  float query[32];
  for (uint32_t d = 0U; d < dim; d++) {
    query[d] = vecs[2U * dim + d] + 0.01f;
  }

  nbase_result_t oracle[10];
  uint32_t oracle_cnt = 0U;
  test_brute_force(ids, vecs, NULL, n, dim, query, 10U, NBASE_METRIC_EUCLIDEAN, NULL, NULL, oracle, &oracle_cnt);

  nbase_result_t hits[10];
  uint32_t hit_cnt = 0U;
  ASSERT_STATUS(nbase_ivfpq_search(idx, query, 10U, 4U, hits, &hit_cnt), NBASE_OK);
  ASSERT_EQ_U64(hit_cnt, 10ULL);
  for (uint32_t i = 1U; i < hit_cnt; i++) {
    ASSERT_TRUE(hits[i - 1U].distance <= hits[i].distance);
  }
  double recall = test_recall_at(hits, hit_cnt, oracle, oracle_cnt, 10U);
  ASSERT_TRUE(recall >= 0.6);

  /* Filtered IVF-PQ search keeps only even IDs */
  nbase_result_t fhits[10];
  uint32_t fcnt = 0U;
  ASSERT_STATUS(
      nbase_ivfpq_search_filtered(idx, query, 10U, 4U, ivfpq_even_filter, NULL, fhits, &fcnt),
      NBASE_OK);
  ASSERT_TRUE(fcnt > 0U);
  for (uint32_t i = 0U; i < fcnt; i++) {
    ASSERT_TRUE((fhits[i].id % 2ULL) == 0ULL);
  }

  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_OK);
  nbase_ivfpq_destroy(idx);

  nbase_ivfpq_t *loaded = NULL;
  ASSERT_STATUS(nbase_ivfpq_load(path, &loaded), NBASE_OK);
  nbase_result_t hits2[10];
  uint32_t hit_cnt2 = 0U;
  ASSERT_STATUS(nbase_ivfpq_search(loaded, query, 10U, 4U, hits2, &hit_cnt2), NBASE_OK);
  ASSERT_EQ_U64(hit_cnt2, hit_cnt);
  for (uint32_t i = 0U; i < hit_cnt; i++) {
    ASSERT_EQ_U64(hits2[i].id, hits[i].id);
    ASSERT_TRUE(fabsf(hits2[i].distance - hits[i].distance) < 1e-6f);
  }
  nbase_ivfpq_destroy(loaded);

  ASSERT_TRUE(test_flip_file_byte(path, 150L));
  ASSERT_STATUS(nbase_ivfpq_load(path, &loaded), NBASE_ERR_CORRUPT);

  free(vecs);
  free(ids);
  test_rm_rf(dir);
}

static void test_ivfpq_cosine_and_inner_product(void) {
  const uint32_t dim = 16U;
  const uint32_t n = 256U;
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);

  make_clustered_vectors(vecs, 8U, 32U, dim, 3333ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = i + 1ULL;
  }

  nbase_metric_t metrics[2] = {NBASE_METRIC_COSINE, NBASE_METRIC_INNER_PRODUCT};
  for (int mi = 0; mi < 2; mi++) {
    nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
    cfg.metric = metrics[mi];
    cfg.num_centroids = 32U;
    cfg.max_iters = 12U;

    nbase_ivfpq_t *idx = NULL;
    ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

    nbase_result_t hits[5];
    uint32_t got = 0U;
    ASSERT_STATUS(nbase_ivfpq_search(idx, vecs, 5U, 8U, hits, &got), NBASE_OK);
    ASSERT_EQ_U64(got, 5ULL);
    nbase_ivfpq_destroy(idx);
  }

  nbase_ivfpq_config_t bad = nbase_ivfpq_config_default(dim, 4U, 4U);
  bad.metric = NBASE_METRIC_MANHATTAN;
  nbase_ivfpq_t *bad_idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&bad, vecs, n, &bad_idx), NBASE_ERR_UNSUPPORTED);

  free(vecs);
  free(ids);
}

typedef struct ivfpq_tsan_ctx {
  nbase_ivfpq_t *index;
  const float *query;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_tsan_ctx_t;

static void *ivfpq_reader_fn(void *raw) {
  ivfpq_tsan_ctx_t *ctx = (ivfpq_tsan_ctx_t *)raw;
  for (uint32_t i = 0U; i < 40U && !atomic_load_explicit(&ctx->stop, memory_order_relaxed); i++) {
    nbase_result_t hits[5];
    uint32_t got = 0U;
    if (nbase_ivfpq_search(ctx->index, ctx->query, 5U, 4U, hits, &got) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    if (nbase_ivfpq_search_filtered(ctx->index, ctx->query, 5U, 4U, ivfpq_even_filter, NULL, hits, &got) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    nbase_ivfpq_stats_t st;
    if (nbase_ivfpq_stats(ctx->index, &st) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
  }
  return NULL;
}

static void test_ivfpq_concurrent_readers_writer_tsan(void) {
  const uint32_t dim = 16U;
  const uint32_t n = 160U;
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  make_clustered_vectors(vecs, 4U, 40U, dim, 7700ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = (uint64_t)i + 1ULL;
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
  cfg.metric = NBASE_METRIC_INNER_PRODUCT;
  cfg.num_centroids = 32U;
  cfg.max_iters = 10U;
  nbase_ivfpq_t *index = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &index), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(index, ids, vecs, 80U), NBASE_OK);

  ivfpq_tsan_ctx_t ctx = {index, vecs, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_reader_fn, &ctx) == 0);

  for (uint32_t i = 80U; i < n; i += 10U) {
    ASSERT_STATUS(nbase_ivfpq_add(index, ids + i, vecs + (size_t)i * dim, 10U), NBASE_OK);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(index, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, n);

  free(vecs);
  free(ids);
  nbase_ivfpq_destroy(index);
}

static void *ivfpq_batch_reader_fn(void *raw) {
  ivfpq_tsan_ctx_t *ctx = (ivfpq_tsan_ctx_t *)raw;
  const uint32_t qcnt = 6U;
  const uint32_t k = 5U;
  nbase_result_t *res = malloc((size_t)qcnt * (size_t)k * sizeof(nbase_result_t));
  uint32_t *counts = malloc((size_t)qcnt * sizeof(uint32_t));
  if (!res || !counts) {
    free(res);
    free(counts);
    atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
    return NULL;
  }
  for (uint32_t i = 0U; i < 20U && !atomic_load_explicit(&ctx->stop, memory_order_relaxed); i++) {
    nbase_status_t st = nbase_ivfpq_search_batch(ctx->index, ctx->query, qcnt, k, 4U, 2U, res, counts);
    if (st != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
  }
  free(res);
  free(counts);
  return NULL;
}

static void test_ivfpq_search_batch_mt_and_tsan(void) {
  const uint32_t dim = 16U;
  const uint32_t n = 160U;
  const uint32_t qcnt = 10U;
  const uint32_t k = 5U;
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  nbase_result_t *batch_res = malloc((size_t)qcnt * k * sizeof(nbase_result_t));
  nbase_result_t *single_res = malloc((size_t)k * sizeof(nbase_result_t));
  uint32_t *batch_cnts = malloc((size_t)qcnt * sizeof(uint32_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL && batch_res != NULL && single_res != NULL && batch_cnts != NULL);

  make_clustered_vectors(vecs, 4U, 40U, dim, 8800ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = (uint64_t)i + 1ULL;
  }

  static const nbase_metric_t ms[2] = {NBASE_METRIC_EUCLIDEAN, NBASE_METRIC_COSINE};
  for (int mi = 0; mi < 2; mi++) {
    nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
    cfg.metric = ms[mi];
    cfg.num_centroids = 32U;
    cfg.max_iters = 10U;
    nbase_ivfpq_t *index = NULL;
    ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &index), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_add(index, ids, vecs, n), NBASE_OK);

    ASSERT_STATUS(nbase_ivfpq_search_batch(index, vecs, 0U, k, 4U, 4U, NULL, NULL), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_search_batch(index, vecs, qcnt, k, 4U, 4U, batch_res, batch_cnts), NBASE_OK);

    for (uint32_t q = 0U; q < qcnt; q++) {
      uint32_t s_cnt = 0U;
      ASSERT_STATUS(nbase_ivfpq_search(index, vecs + (size_t)q * dim, k, 4U, single_res, &s_cnt), NBASE_OK);
      ASSERT_EQ_U64(batch_cnts[q], s_cnt);
      for (uint32_t r = 0U; r < s_cnt; r++) {
        ASSERT_EQ_U64(batch_res[(size_t)q * k + r].id, single_res[r].id);
        ASSERT_NEAR(batch_res[(size_t)q * k + r].distance, single_res[r].distance, 1e-6, 1e-6);
      }
    }

    float bad_q[16];
    memcpy(bad_q, vecs, sizeof(bad_q));
    bad_q[3] = (float)NAN;
    ASSERT_STATUS(nbase_ivfpq_search_batch(index, bad_q, 1U, k, 4U, 2U, batch_res, batch_cnts), NBASE_ERR_INVALID_VECTOR);
    ASSERT_STATUS(nbase_ivfpq_search_batch(index, NULL, 1U, k, 4U, 2U, batch_res, batch_cnts), NBASE_ERR_INVALID_ARG);

    nbase_ivfpq_destroy(index);
  }

  /* Concurrent MT batch search readers + writer add under TSan */
  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 32U;
  nbase_ivfpq_t *mt_idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &mt_idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(mt_idx, ids, vecs, 80U), NBASE_OK);

  ivfpq_tsan_ctx_t ctx = {mt_idx, vecs, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_batch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_batch_reader_fn, &ctx) == 0);
  for (uint32_t i = 80U; i < n; i += 10U) {
    ASSERT_STATUS(nbase_ivfpq_add(mt_idx, ids + i, vecs + (size_t)i * dim, 10U), NBASE_OK);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(mt_idx);
  free(batch_cnts);
  free(single_res);
  free(batch_res);
  free(ids);
  free(vecs);
}

static void *ivfpq_crud_reader_fn(void *raw) {
  ivfpq_tsan_ctx_t *ctx = (ivfpq_tsan_ctx_t *)raw;
  uint64_t page[16];
  for (uint32_t i = 0U; i < 40U && !atomic_load_explicit(&ctx->stop, memory_order_relaxed); i++) {
    nbase_result_t hits[5];
    uint32_t got = 0U;
    if (nbase_ivfpq_search(ctx->index, ctx->query, 5U, 4U, hits, &got) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    uint32_t lcnt = 0U;
    uint64_t ltot = 0ULL;
    if (nbase_ivfpq_list_ids(ctx->index, 0ULL, 16U, page, &lcnt, &ltot) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t j = 1U; j < lcnt; j++) {
      if (page[j - 1U] >= page[j]) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
        break;
      }
    }
    (void)nbase_ivfpq_contains(ctx->index, 1ULL);
  }
  return NULL;
}

static void test_ivfpq_crud_upsert_delete_list_compact_and_tsan(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[300];
  snprintf(path, sizeof(path), "%s/crud.nbiv", dir);

  const uint32_t dim = 16U;
  const uint32_t n = 128U;
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  make_clustered_vectors(vecs, 4U, 32U, dim, 6060ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = (uint64_t)(n - i) * 10ULL;
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
  cfg.num_centroids = 32U;
  cfg.max_iters = 10U;
  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);

  /* Insert unsorted initial IDs */
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, 40U), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(idx, ids[0]));
  ASSERT_TRUE(!nbase_ivfpq_contains(idx, 999999ULL));
  ASSERT_TRUE(!nbase_ivfpq_contains(NULL, 10ULL));

  /* Error guards */
  ASSERT_STATUS(nbase_ivfpq_delete(NULL, 10ULL), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_ivfpq_delete(idx, 999999ULL), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_ivfpq_upsert(idx, 10ULL, vecs, dim - 1U), NBASE_ERR_DIM_MISMATCH);
  float bad_vec[16];
  memcpy(bad_vec, vecs, sizeof(bad_vec));
  bad_vec[2] = (float)INFINITY;
  ASSERT_STATUS(nbase_ivfpq_upsert(idx, 10ULL, bad_vec, dim), NBASE_ERR_INVALID_VECTOR);
  ASSERT_STATUS(nbase_ivfpq_compact(NULL), NBASE_ERR_INVALID_ARG);

  /* Upsert replaces existing ID (moving across centroids cleanly) & inserts new ID */
  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 40ULL);

  ASSERT_STATUS(nbase_ivfpq_upsert(idx, ids[0], vecs + (size_t)99U * dim, dim), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 40ULL);

  ASSERT_STATUS(nbase_ivfpq_upsert(idx, 5ULL, vecs + (size_t)50U * dim, dim), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 41ULL);
  ASSERT_TRUE(nbase_ivfpq_contains(idx, 5ULL));

  /* Sorted paginated list_ids */
  uint64_t page[16];
  uint32_t got = 0U;
  uint64_t total = 0ULL;
  ASSERT_STATUS(nbase_ivfpq_list_ids(idx, 0ULL, 10U, page, &got, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 41ULL);
  ASSERT_EQ_U64(got, 10ULL);
  ASSERT_EQ_U64(page[0], 5ULL);
  for (uint32_t i = 1U; i < got; i++) {
    ASSERT_TRUE(page[i - 1U] < page[i]);
  }
  ASSERT_STATUS(nbase_ivfpq_list_ids(idx, 100ULL, 10U, page, &got, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 41ULL);
  ASSERT_EQ_U64(got, 0ULL);

  /* Delete half and compact, verify save/load preservation */
  for (uint32_t i = 0U; i < 20U; i++) {
    ASSERT_STATUS(nbase_ivfpq_delete(idx, ids[i]), NBASE_OK);
    ASSERT_TRUE(!nbase_ivfpq_contains(idx, ids[i]));
  }
  ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 21ULL);

  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_OK);
  nbase_ivfpq_destroy(idx);
  idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_load(path, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 21ULL);
  ASSERT_TRUE(nbase_ivfpq_contains(idx, 5ULL));

  /* Concurrent readers (search/list_ids/contains) + writer (upsert/delete/compact) under TSan */
  ivfpq_tsan_ctx_t ctx = {idx, vecs, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_crud_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_crud_reader_fn, &ctx) == 0);
  for (uint32_t round = 0U; round < 20U; round++) {
    uint64_t tid = 5000ULL + (uint64_t)round;
    ASSERT_STATUS(nbase_ivfpq_upsert(idx, tid, vecs + (size_t)(round % n) * dim, dim), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_upsert(idx, tid, vecs + (size_t)((round + 1U) % n) * dim, dim), NBASE_OK);
    if ((round % 2U) == 1U) {
      ASSERT_STATUS(nbase_ivfpq_delete(idx, tid), NBASE_OK);
    }
    if ((round % 5U) == 4U) {
      ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
    }
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(idx);
  free(ids);
  free(vecs);
  test_rm_rf(dir);
}

static void test_ivfpq_parallel_batch_add_mt_and_cosine(void) {
  const uint32_t dim = 64U;
  const uint32_t clusters = 16U;
  const uint32_t per_cluster = 32U; /* 512 * 16 * 64 = 524288 >= 262144 exercises MT add prep + encode */
  const uint32_t n = clusters * per_cluster;

  float *vecs = malloc((size_t)n * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  make_clustered_vectors(vecs, clusters, per_cluster, dim, 7777ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + (uint64_t)i;
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, clusters, 8U);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.num_centroids = 64U;
  cfg.max_iters = 10U;
  cfg.seed = 3333ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, n);

  nbase_result_t hits[5];
  uint32_t got = 0U;
  ASSERT_STATUS(nbase_ivfpq_search(idx, vecs, 5U, 4U, hits, &got), NBASE_OK);
  ASSERT_TRUE(got > 0U && hits[0].id >= 100ULL && hits[0].id < 100ULL + per_cluster);

  nbase_ivfpq_destroy(idx);
  free(ids);
  free(vecs);
}

typedef struct ivfpq_delbatch_tsan_ctx {
  nbase_ivfpq_t *idx;
  const float *query;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_delbatch_tsan_ctx_t;

static void *ivfpq_delbatch_reader_fn(void *raw) {
  ivfpq_delbatch_tsan_ctx_t *ctx = (ivfpq_delbatch_tsan_ctx_t *)raw;
  nbase_result_t hits[5];
  uint64_t list_buf[16];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    uint32_t got = 0U;
    if (nbase_ivfpq_search(ctx->idx, ctx->query, 5U, 4U, hits, &got) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    uint32_t lcnt = 0U;
    uint64_t total = 0ULL;
    if (nbase_ivfpq_list_ids(ctx->idx, 0ULL, 16U, list_buf, &lcnt, &total) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    (void)nbase_ivfpq_contains(ctx->idx, 100ULL);
  }
  return NULL;
}

static void test_ivfpq_delete_batch_and_tsan(void) {
  const uint32_t dim = 32U;
  const uint32_t n = 120U;
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, n, dim, 8881ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + (uint64_t)i;
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 32U;
  cfg.max_iters = 8U;
  cfg.seed = 4444ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  uint32_t del_cnt = 77U;
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, NULL, 0U, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, 0ULL);
  ASSERT_STATUS(nbase_ivfpq_delete_batch(NULL, ids, 1U, &del_cnt), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, NULL, 1U, &del_cnt), NBASE_ERR_INVALID_ARG);

  /* Delete mix of existing, missing, and duplicate input IDs. */
  uint64_t del_ids[5] = {110ULL, 999999ULL, 110ULL, 125ULL, 200ULL};
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, del_ids, 5U, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, 3ULL);
  ASSERT_TRUE(!nbase_ivfpq_contains(idx, 110ULL));
  ASSERT_TRUE(!nbase_ivfpq_contains(idx, 125ULL));
  ASSERT_TRUE(!nbase_ivfpq_contains(idx, 200ULL));
  ASSERT_TRUE(nbase_ivfpq_contains(idx, 100ULL));

  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, n - 3ULL);

  nbase_result_t hits[8];
  uint32_t got = 0U;
  ASSERT_STATUS(nbase_ivfpq_search(idx, vecs + (size_t)10U * dim, 8U, 8U, hits, &got), NBASE_OK);
  for (uint32_t i = 0U; i < got; i++) {
    ASSERT_TRUE(hits[i].id != 110ULL && hits[i].id != 125ULL && hits[i].id != 200ULL);
  }

  /* Concurrent readers vs delete_batch + upsert under TSan. */
  ivfpq_delbatch_tsan_ctx_t ctx = {idx, vecs, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_delbatch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_delbatch_reader_fn, &ctx) == 0);
  for (uint32_t b = 0U; b < 5U; b++) {
    uint64_t batch_del[2] = {150ULL + b * 2ULL, 151ULL + b * 2ULL};
    ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, batch_del, 2U, &del_cnt), NBASE_OK);
    ASSERT_EQ_U64(del_cnt, 2ULL);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, n - 13ULL);

  nbase_ivfpq_destroy(idx);
  free(ids);
  free(vecs);
}

typedef struct ivfpq_radius_tsan_ctx {
  nbase_ivfpq_t *idx;
  const float *query;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_radius_tsan_ctx_t;

static void *ivfpq_radius_reader_fn(void *raw) {
  ivfpq_radius_tsan_ctx_t *ctx = (ivfpq_radius_tsan_ctx_t *)raw;
  nbase_result_t hits[8];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    uint32_t got = 0U;
    if (nbase_ivfpq_search_radius(ctx->idx, ctx->query, 100.0f, 8U, 4U, NULL, NULL, hits, &got) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    (void)nbase_ivfpq_contains(ctx->idx, 100ULL);
  }
  return NULL;
}

static void test_ivfpq_upsert_batch_and_search_radius_tsan(void) {
  const uint32_t dim = 32U;
  const uint32_t n = 120U;
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, n, dim, 19901ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + (uint64_t)i;
  }

  static const nbase_metric_t metrics[3] = {
      NBASE_METRIC_EUCLIDEAN,
      NBASE_METRIC_COSINE,
      NBASE_METRIC_INNER_PRODUCT,
  };
  for (size_t mi = 0U; mi < 3U; mi++) {
    nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 8U, 4U);
    cfg.metric = metrics[mi];
    cfg.num_centroids = 32U;
    cfg.max_iters = 8U;
    cfg.seed = 4545ULL + (uint64_t)mi;

    nbase_ivfpq_t *idx = NULL;
    ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

    /* search_radius validation & filtering */
    nbase_result_t hits[16];
    uint32_t got = 99U;
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(NULL, vecs, 1.0f, 8U, 4U, NULL, NULL, hits, &got),
        NBASE_ERR_INVALID_ARG);
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, NAN, 8U, 4U, NULL, NULL, hits, &got),
        NBASE_ERR_INVALID_ARG);
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, INFINITY, 8U, 4U, NULL, NULL, hits, &got),
        NBASE_ERR_INVALID_ARG);
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, 10.0f, 8U, 4U, NULL, NULL, NULL, &got),
        NBASE_ERR_INVALID_ARG);
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, 10.0f, 0U, 4U, NULL, NULL, NULL, &got),
        NBASE_OK);
    ASSERT_EQ_U64(got, 0ULL);

    float tight_r = (metrics[mi] == NBASE_METRIC_INNER_PRODUCT) ? -1000.0f : -1.0f;
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, tight_r, 8U, 8U, NULL, NULL, hits, &got),
        NBASE_OK);
    ASSERT_EQ_U64(got, 0ULL);

    /* Use nearest hit distance from top-k search as radius threshold (negative works for IP too). */
    nbase_result_t top5[5];
    uint32_t tgot = 0U;
    ASSERT_STATUS(nbase_ivfpq_search(idx, vecs, 5U, 8U, top5, &tgot), NBASE_OK);
    ASSERT_TRUE(tgot >= 3U);
    float rad = top5[2].distance + 1e-4f;
    ASSERT_STATUS(
        nbase_ivfpq_search_radius(idx, vecs, rad, 16U, 8U, NULL, NULL, hits, &got),
        NBASE_OK);
    ASSERT_TRUE(got >= 3U);
    for (uint32_t j = 0U; j < got; j++) {
      ASSERT_TRUE(hits[j].distance <= rad);
      if (j > 0U) {
        ASSERT_TRUE(hits[j - 1U].distance <= hits[j].distance);
      }
    }

    ASSERT_STATUS(
        nbase_ivfpq_search_radius(
            idx, vecs, rad + 5.0f, 16U, 8U, ivfpq_even_filter, NULL, hits, &got),
        NBASE_OK);
    for (uint32_t j = 0U; j < got; j++) {
      ASSERT_TRUE((hits[j].id % 2ULL) == 0ULL);
      ASSERT_TRUE(hits[j].distance <= rad + 5.0f);
    }

    /* upsert_batch validation, small (<32) and large (>=32 parallel) batches + TSan */
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, NULL, NULL, 0U), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(NULL, ids, vecs, 1U), NBASE_ERR_INVALID_ARG);
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, NULL, vecs, 1U), NBASE_ERR_INVALID_ARG);

    uint64_t dup_ids[2] = {100ULL, 100ULL};
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, dup_ids, vecs, 2U), NBASE_ERR_ALREADY_EXISTS);

    float bad_vec[32] = {0.0f};
    bad_vec[5] = NAN;
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, ids, bad_vec, 1U), NBASE_ERR_INVALID_VECTOR);

    nbase_ivfpq_stats_t st;
    ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
    ASSERT_EQ_U64(st.count, n);

    /* Small mixed overwrite + new IDs (< 32) */
    uint64_t small_ids[4] = {101ULL, 102ULL, 9001ULL, 9002ULL};
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, small_ids, vecs, 4U), NBASE_OK);
    ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
    ASSERT_EQ_U64(st.count, n + 2ULL);
    ASSERT_TRUE(nbase_ivfpq_contains(idx, 9001ULL) && nbase_ivfpq_contains(idx, 9002ULL));

    if (mi == 0U) {
      /* Large mixed overwrite + new IDs (>= 32 exercises parallel prep & PQ encode) + TSan */
      ivfpq_radius_tsan_ctx_t ctx = {idx, vecs, false, 0};
      pthread_t r1, r2;
      ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_radius_reader_fn, &ctx) == 0);
      ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_radius_reader_fn, &ctx) == 0);

      uint64_t big_ids[40];
      for (uint32_t b = 0U; b < 40U; b++) {
        big_ids[b] = (b < 20U) ? (100ULL + b) : (9100ULL + b);
      }
      ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, big_ids, vecs, 40U), NBASE_OK);

      atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
      pthread_join(r1, NULL);
      pthread_join(r2, NULL);
      ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

      ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
      ASSERT_EQ_U64(st.count, n + 22ULL);
      ASSERT_TRUE(nbase_ivfpq_contains(idx, 9139ULL));
    }

    nbase_ivfpq_destroy(idx);
  }

  free(ids);
  free(vecs);
}

typedef struct ivfpq_flt_batch_tsan_ctx {
  nbase_ivfpq_t *idx;
  const float *qs;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_flt_batch_tsan_ctx_t;

static void *ivfpq_flt_batch_reader_fn(void *raw) {
  ivfpq_flt_batch_tsan_ctx_t *ctx = (ivfpq_flt_batch_tsan_ctx_t *)raw;
  nbase_result_t res[20];
  uint32_t cnts[4];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_ivfpq_search_batch_filtered(
            ctx->idx, ctx->qs, 4U, 5U, 4U, 2U, ivfpq_even_filter, NULL, res, cnts) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 4U; q++) {
      for (uint32_t i = 0U; i < cnts[q]; i++) {
        if ((res[(size_t)q * 5U + i].id % 2ULL) != 0ULL) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          return NULL;
        }
      }
    }
  }
  return NULL;
}

static void test_ivfpq_search_batch_filtered_and_tsan(void) {
  const uint32_t dim = 32U;
  const uint32_t clusters = 8U;
  const uint32_t per_cluster = 16U;
  const uint32_t n = clusters * per_cluster;
  const uint32_t nq = 6U;
  const uint32_t k = 5U;

  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *qs = malloc((size_t)nq * (size_t)dim * sizeof(float));
  nbase_result_t *bres = malloc((size_t)nq * k * sizeof(nbase_result_t));
  uint32_t *bcnts = malloc((size_t)nq * sizeof(uint32_t));
  ASSERT_TRUE(vecs && ids && qs && bres && bcnts);

  make_clustered_vectors(vecs, clusters, per_cluster, dim, 9301ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + i;
  }
  for (uint32_t q = 0U; q < nq; q++) {
    memcpy(qs + (size_t)q * dim, vecs + (size_t)(q * per_cluster) * dim, (size_t)dim * sizeof(float));
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, clusters, 4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 32U;
  cfg.max_iters = 8U;
  cfg.seed = 9402ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  const uint32_t threads[2] = {1U, 4U};
  for (size_t ti = 0; ti < 2; ti++) {
    ASSERT_STATUS(
        nbase_ivfpq_search_batch_filtered(
            idx, qs, nq, k, 4U, threads[ti], ivfpq_even_filter, NULL, bres, bcnts),
        NBASE_OK);
    for (uint32_t q = 0U; q < nq; q++) {
      nbase_result_t sres[5];
      uint32_t scnt = 0U;
      ASSERT_STATUS(
          nbase_ivfpq_search_filtered(
              idx, qs + (size_t)q * dim, k, 4U, ivfpq_even_filter, NULL, sres, &scnt),
          NBASE_OK);
      ASSERT_EQ_U64(bcnts[q], scnt);
      for (uint32_t r = 0U; r < scnt; r++) {
        ASSERT_EQ_U64(bres[(size_t)q * k + r].id, sres[r].id);
        ASSERT_TRUE((sres[r].id % 2ULL) == 0ULL);
        ASSERT_NEAR((double)bres[(size_t)q * k + r].distance, (double)sres[r].distance, 1e-6, 0.0);
      }
    }
  }

  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          NULL, qs, nq, k, 4U, 2U, ivfpq_even_filter, NULL, bres, bcnts),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, NULL, 0U, k, 4U, 2U, ivfpq_even_filter, NULL, NULL, NULL),
      NBASE_OK);
  bcnts[0] = 44U;
  bcnts[1] = 55U;
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, qs, 2U, 0U, 4U, 2U, ivfpq_even_filter, NULL, NULL, bcnts),
      NBASE_OK);
  ASSERT_EQ_U64(bcnts[0], 0ULL);
  ASSERT_EQ_U64(bcnts[1], 0ULL);
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, qs, 2U, 0U, 4U, 2U, ivfpq_even_filter, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, qs, 2U, k, 4U, 2U, ivfpq_even_filter, NULL, NULL, bcnts),
      NBASE_ERR_INVALID_ARG);
  float bad_fq[32] = {0};
  bad_fq[0] = NAN;
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, bad_fq, 1U, k, 4U, 1U, ivfpq_even_filter, NULL, bres, bcnts),
      NBASE_ERR_INVALID_VECTOR);
  bad_fq[0] = INFINITY;
  ASSERT_STATUS(
      nbase_ivfpq_search_batch_filtered(
          idx, bad_fq, 1U, 0U, 4U, 1U, ivfpq_even_filter, NULL, NULL, bcnts),
      NBASE_ERR_INVALID_VECTOR);

  ivfpq_flt_batch_tsan_ctx_t ctx = {idx, qs, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_flt_batch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_flt_batch_reader_fn, &ctx) == 0);
  for (uint32_t step = 0U; step < 12U; step++) {
    uint64_t tid = 4000ULL + (step % 4ULL);
    ASSERT_STATUS(nbase_ivfpq_upsert(idx, tid, vecs + (size_t)step * dim, dim), NBASE_OK);
    if ((step % 3U) == 2U) {
      ASSERT_STATUS(nbase_ivfpq_delete(idx, tid), NBASE_OK);
    }
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(idx);
  free(bcnts);
  free(bres);
  free(qs);
  free(ids);
  free(vecs);
}

typedef struct ivfpq_rad_batch_tsan_ctx {
  nbase_ivfpq_t *idx;
  const float *qs;
  float max_distance;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_rad_batch_tsan_ctx_t;

static void *ivfpq_rad_batch_reader_fn(void *raw) {
  ivfpq_rad_batch_tsan_ctx_t *ctx = (ivfpq_rad_batch_tsan_ctx_t *)raw;
  nbase_result_t res[20];
  uint32_t cnts[4];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_ivfpq_search_radius_batch(
            ctx->idx, ctx->qs, 4U, ctx->max_distance, 5U, 4U, 2U, ivfpq_even_filter, NULL, res, cnts) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 4U; q++) {
      for (uint32_t i = 0U; i < cnts[q]; i++) {
        nbase_result_t item = res[(size_t)q * 5U + i];
        if ((item.id % 2ULL) != 0ULL || item.distance > ctx->max_distance) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          return NULL;
        }
      }
    }
  }
  return NULL;
}

static void test_ivfpq_search_radius_batch_and_tsan(void) {
  const uint32_t dim = 32U;
  const uint32_t clusters = 10U;
  const uint32_t per_cluster = 16U;
  const uint32_t n = clusters * per_cluster;
  const uint32_t nq = 6U;
  const uint32_t max_res = 6U;

  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *qs = malloc((size_t)nq * (size_t)dim * sizeof(float));
  nbase_result_t *bres1 = malloc((size_t)nq * max_res * sizeof(nbase_result_t));
  nbase_result_t *bres4 = malloc((size_t)nq * max_res * sizeof(nbase_result_t));
  uint32_t *bcnts1 = malloc((size_t)nq * sizeof(uint32_t));
  uint32_t *bcnts4 = malloc((size_t)nq * sizeof(uint32_t));
  ASSERT_TRUE(vecs && ids && qs && bres1 && bres4 && bcnts1 && bcnts4);

  make_clustered_vectors(vecs, clusters, per_cluster, dim, 9601ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 200ULL + (uint64_t)i;
  }
  for (uint32_t q = 0U; q < nq; q++) {
    memcpy(qs + (size_t)q * dim, vecs + (size_t)(q * per_cluster) * dim, (size_t)dim * sizeof(float));
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, clusters, 4U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 32U;
  cfg.max_iters = 8U;
  cfg.seed = 9602ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(NULL, qs, nq, 2.0f, max_res, 4U, 2U, NULL, NULL, bres1, bcnts1),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, NULL, 0U, NAN, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, NULL, 0U, INFINITY, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, NULL, 0U, 2.0f, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_OK);
  uint32_t zc[2] = {5U, 5U};
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, qs, 2U, 2.0f, 0U, 4U, 2U, NULL, NULL, NULL, zc),
      NBASE_OK);
  ASSERT_EQ_U64(zc[0], 0ULL);
  ASSERT_EQ_U64(zc[1], 0ULL);

  float bad_q[32] = {0};
  bad_q[0] = NAN;
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, bad_q, 1U, 2.0f, max_res, 4U, 1U, NULL, NULL, bres1, bcnts1),
      NBASE_ERR_INVALID_VECTOR);
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, bad_q, 1U, 2.0f, 0U, 4U, 1U, NULL, NULL, NULL, bcnts1),
      NBASE_ERR_INVALID_VECTOR);
  bcnts1[0] = 7U;
  bcnts1[1] = 8U;
  ASSERT_STATUS(
      nbase_ivfpq_search_radius_batch(idx, qs, 2U, -1.0f, max_res, 4U, 1U, NULL, NULL, bres1, bcnts1),
      NBASE_OK);
  ASSERT_EQ_U64(bcnts1[0], 0ULL);
  ASSERT_EQ_U64(bcnts1[1], 0ULL);

  const float max_dist = 2.5f;
  const uint32_t nprobes[2] = {4U, 10U};
  for (size_t pi = 0; pi < 2; pi++) {
    uint32_t np = nprobes[pi];
    for (int flt_mode = 0; flt_mode < 2; flt_mode++) {
      nbase_filter_fn fn = (flt_mode == 1) ? ivfpq_even_filter : NULL;
      ASSERT_STATUS(
          nbase_ivfpq_search_radius_batch(idx, qs, nq, max_dist, max_res, np, 1U, fn, NULL, bres1, bcnts1),
          NBASE_OK);
      ASSERT_STATUS(
          nbase_ivfpq_search_radius_batch(idx, qs, nq, max_dist, max_res, np, 4U, fn, NULL, bres4, bcnts4),
          NBASE_OK);
      for (uint32_t q = 0U; q < nq; q++) {
        nbase_result_t sres[6];
        uint32_t scnt = 0U;
        ASSERT_STATUS(
            nbase_ivfpq_search_radius(
                idx, qs + (size_t)q * dim, max_dist, max_res, np, fn, NULL, sres, &scnt),
            NBASE_OK);
        ASSERT_EQ_U64(bcnts1[q], scnt);
        ASSERT_EQ_U64(bcnts4[q], scnt);
        for (uint32_t i = 0U; i < scnt; i++) {
          nbase_result_t r1 = bres1[(size_t)q * max_res + i];
          nbase_result_t r4 = bres4[(size_t)q * max_res + i];
          ASSERT_EQ_U64(r1.id, sres[i].id);
          ASSERT_EQ_U64(r4.id, sres[i].id);
          ASSERT_TRUE(r1.distance <= max_dist);
          ASSERT_TRUE(fabsf(r1.distance - sres[i].distance) < 1e-6f);
          ASSERT_TRUE(fabsf(r4.distance - sres[i].distance) < 1e-6f);
        }
      }
    }
  }

  ivfpq_rad_batch_tsan_ctx_t ctx = {idx, qs, max_dist, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_rad_batch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_rad_batch_reader_fn, &ctx) == 0);
  for (uint32_t step = 0U; step < 12U; step++) {
    uint64_t tid = 4200ULL + (step % 4ULL);
    ASSERT_STATUS(nbase_ivfpq_upsert(idx, tid, vecs + (size_t)step * dim, dim), NBASE_OK);
    if ((step % 3U) == 2U) {
      ASSERT_STATUS(nbase_ivfpq_delete(idx, tid), NBASE_OK);
    }
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(idx);
  free(bcnts4);
  free(bcnts1);
  free(bres4);
  free(bres1);
  free(qs);
  free(ids);
  free(vecs);
}

static bool ivfpq_even_id_filter(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 2ULL) == 0ULL;
}

typedef struct {
  const nbase_ivfpq_t *idx;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_sim_tsan_ctx_t;

static void *ivfpq_sim_tsan_reader(void *raw) {
  ivfpq_sim_tsan_ctx_t *ctx = (ivfpq_sim_tsan_ctx_t *)raw;
  const uint64_t qids[3] = {100ULL, 105ULL, 110ULL};
  nbase_result_t res[12];
  uint32_t cnts[3];
  float rvecs[3U * 16U];
  bool found[3];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_ivfpq_find_similar_batch(ctx->idx, qids, 3U, 4U, 4U, 2U, NULL, NULL, res, cnts) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t i = 0U; i < 3U; i++) {
      for (uint32_t j = 0U; j < cnts[i]; j++) {
        if (res[i * 4U + j].id == qids[i]) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
        }
      }
    }
    if (nbase_ivfpq_reconstruct_batch(ctx->idx, qids, 3U, 16U, rvecs, found) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
  }
  return NULL;
}

static void test_ivfpq_reconstruct_and_find_similar_batch_tsan(void) {
  const uint32_t dim = 16U;
  const uint32_t n = 40U;
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);

  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + i;
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[(size_t)i * dim + d] = sinf((float)(i + 1U) * 0.21f + (float)d * 0.13f);
    }
  }

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 4U, 4U);
  cfg.num_centroids = 8U;
  cfg.max_iters = 8U;
  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, vecs, n, &idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  float rec[16];
  ASSERT_STATUS(nbase_ivfpq_reconstruct(idx, 100ULL, rec, 8U), NBASE_ERR_DIM_MISMATCH);
  ASSERT_STATUS(nbase_ivfpq_reconstruct(idx, 9999ULL, rec, dim), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_ivfpq_reconstruct(idx, 100ULL, rec, dim), NBASE_OK);
  for (uint32_t d = 0U; d < dim; d++) {
    ASSERT_TRUE(isfinite(rec[d]));
  }

  const uint64_t bids[3] = {100ULL, 9999ULL, 110ULL};
  float brec[3U * 16U];
  bool bfound[3] = {false, true, false};
  ASSERT_STATUS(nbase_ivfpq_reconstruct_batch(idx, bids, 3U, dim, brec, bfound), NBASE_OK);
  ASSERT_TRUE(bfound[0]);
  ASSERT_TRUE(!bfound[1]);
  ASSERT_TRUE(bfound[2]);
  for (uint32_t d = 0U; d < dim; d++) {
    ASSERT_TRUE(fabsf(brec[d] - rec[d]) < 1e-6f);
  }

  nbase_result_t sres[5];
  uint32_t scnt = 99U;
  ASSERT_STATUS(
      nbase_ivfpq_find_similar(idx, 9999ULL, 5U, 4U, NULL, NULL, sres, &scnt),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_ivfpq_find_similar(idx, 100ULL, 0U, 4U, NULL, NULL, NULL, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 0ULL);

  ASSERT_STATUS(
      nbase_ivfpq_find_similar(idx, 100ULL, 5U, 4U, NULL, NULL, sres, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 5ULL);
  for (uint32_t i = 0U; i < scnt; i++) {
    ASSERT_TRUE(sres[i].id != 100ULL);
    if (i > 0U) {
      ASSERT_TRUE(sres[i - 1U].distance <= sres[i].distance);
    }
  }

  nbase_result_t fres[5];
  uint32_t fcnt = 0U;
  ASSERT_STATUS(
      nbase_ivfpq_find_similar(idx, 100ULL, 5U, 4U, ivfpq_even_id_filter, NULL, fres, &fcnt),
      NBASE_OK);
  ASSERT_TRUE(fcnt > 0U);
  for (uint32_t i = 0U; i < fcnt; i++) {
    ASSERT_TRUE(fres[i].id != 100ULL && (fres[i].id % 2ULL) == 0ULL);
  }

  const uint64_t qids[3] = {100ULL, 105ULL, 110ULL};
  nbase_result_t bres1[15];
  nbase_result_t bres4[15];
  uint32_t bcnts1[3] = {0};
  uint32_t bcnts4[3] = {0};
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_batch(idx, qids, 3U, 5U, 4U, 1U, NULL, NULL, bres1, bcnts1),
      NBASE_OK);
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_batch(idx, qids, 3U, 5U, 4U, 4U, NULL, NULL, bres4, bcnts4),
      NBASE_OK);
  for (uint32_t q = 0U; q < 3U; q++) {
    ASSERT_EQ_U64(bcnts1[q], bcnts4[q]);
    ASSERT_EQ_U64(bcnts1[q], 5ULL);
    for (uint32_t j = 0U; j < bcnts1[q]; j++) {
      ASSERT_EQ_U64(bres1[q * 5U + j].id, bres4[q * 5U + j].id);
      ASSERT_TRUE(bres4[q * 5U + j].id != qids[q]);
    }
  }
  ASSERT_EQ_U64(bres4[0].id, sres[0].id);

  const uint64_t missing_qids[2] = {100ULL, 9999ULL};
  uint32_t mcnts[2] = {0};
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_batch(idx, missing_qids, 2U, 0U, 4U, 1U, NULL, NULL, NULL, mcnts),
      NBASE_ERR_NOT_FOUND);

  ivfpq_sim_tsan_ctx_t tctx;
  tctx.idx = idx;
  atomic_init(&tctx.stop, false);
  atomic_init(&tctx.errors, 0);
  pthread_t r1;
  pthread_t r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, ivfpq_sim_tsan_reader, &tctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, ivfpq_sim_tsan_reader, &tctx) == 0);
  for (uint32_t step = 0U; step < 10U; step++) {
    ASSERT_STATUS(
        nbase_ivfpq_upsert(idx, 120ULL + (step % 4U), vecs + (size_t)step * dim, dim), NBASE_OK);
  }
  atomic_store_explicit(&tctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&tctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(idx);
  free(ids);
  free(vecs);
}

typedef struct ivfpq_rad_tsan_ctx {
  nbase_ivfpq_t *idx;
  atomic_bool stop;
  atomic_int errors;
} ivfpq_rad_tsan_ctx_t;

static void *ivfpq_rad_tsan_reader(void *raw) {
  ivfpq_rad_tsan_ctx_t *ctx = (ivfpq_rad_tsan_ctx_t *)raw;
  uint64_t cids[4] = {1ULL, 2ULL, 9999ULL, 10ULL};
  uint64_t qids[2] = {1ULL, 2ULL};
  nbase_result_t res[16];
  uint32_t cnts[2];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    bool found[4] = {false};
    uint32_t ex_cnt = 0U;
    if (nbase_ivfpq_contains_batch(ctx->idx, cids, 4U, found, &ex_cnt) != NBASE_OK ||
        !found[0] || !found[1] || found[2] || !found[3] || ex_cnt != 3U) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    if (nbase_ivfpq_find_similar_radius_batch(
            ctx->idx, qids, 2U, 100.0f, 8U, 4U, 2U, NULL, NULL, res, cnts) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
#ifndef _WIN32
    struct timespec pause = {0, 200000L}; /* 200us so readers don't starve the writer under ASan */
    nanosleep(&pause, NULL);
#endif
  }
  return NULL;
}

static void test_ivfpq_contains_batch_and_find_similar_radius_tsan(void) {
  const uint32_t dim = 8U;
  const uint32_t ntrain = 64U;
  float *train_vecs = malloc((size_t)ntrain * (size_t)dim * sizeof(float));
  ASSERT_TRUE(train_vecs != NULL);
  test_fill_vectors(train_vecs, ntrain, dim, 5151ULL);

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 4U, 2U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 8U;
  cfg.max_iters = 5U;
  cfg.seed = 5151ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, train_vecs, ntrain, &idx), NBASE_OK);
  free(train_vecs);

  uint64_t ids[32];
  float vecs[32U * 8U];
  for (uint32_t i = 0U; i < 32U; i++) {
    ids[i] = (uint64_t)(i + 1U);
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[i * dim + d] = (float)i * 0.05f + (d == 0U ? 0.0f : 0.01f);
    }
  }
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, 32U), NBASE_OK);

  /* 1. contains_batch */
  uint64_t cids[5] = {1ULL, 999ULL, 16ULL, 1ULL, 32ULL};
  bool found[5] = {false};
  uint32_t ex_cnt = 0U;
  ASSERT_STATUS(nbase_ivfpq_contains_batch(idx, cids, 5U, found, &ex_cnt), NBASE_OK);
  ASSERT_TRUE(found[0] && !found[1] && found[2] && found[3] && found[4]);
  ASSERT_EQ_U64(ex_cnt, 4ULL);
  ASSERT_STATUS(nbase_ivfpq_contains_batch(idx, NULL, 0U, NULL, &ex_cnt), NBASE_OK);
  ASSERT_EQ_U64(ex_cnt, 0ULL);
  ASSERT_STATUS(nbase_ivfpq_contains_batch(idx, cids, 1U, NULL, NULL), NBASE_ERR_INVALID_ARG);

  /* 2. find_similar_radius */
  nbase_result_t sres[16];
  uint32_t scnt = 0U;
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius(idx, 10ULL, 10.0f, 16U, 4U, NULL, NULL, sres, &scnt),
      NBASE_OK);
  ASSERT_TRUE(scnt > 0U);
  for (uint32_t i = 0U; i < scnt; i++) {
    ASSERT_TRUE(sres[i].id != 10ULL);
    ASSERT_TRUE(sres[i].distance <= 10.0f + 1e-5f);
  }
  uint32_t fcnt = 0U;
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius(
          idx, 10ULL, 10.0f, 16U, 4U, ivfpq_even_filter, NULL, sres, &fcnt),
      NBASE_OK);
  for (uint32_t i = 0U; i < fcnt; i++) {
    ASSERT_TRUE((sres[i].id % 2ULL) == 0ULL && sres[i].id != 10ULL);
  }
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius(idx, 9999ULL, 1.0f, 4U, 4U, NULL, NULL, sres, &scnt),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius(idx, 10ULL, NAN, 4U, 4U, NULL, NULL, sres, &scnt),
      NBASE_ERR_INVALID_ARG);

  /* 3. find_similar_radius_batch: 1t vs 4t parity + edge cases */
  uint64_t qids[3] = {1ULL, 10ULL, 32ULL};
  nbase_result_t b1[3U * 8U];
  nbase_result_t b4[3U * 8U];
  uint32_t c1[3] = {0};
  uint32_t c4[3] = {0};
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius_batch(
          idx, qids, 3U, 10.0f, 8U, 4U, 1U, NULL, NULL, b1, c1),
      NBASE_OK);
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius_batch(
          idx, qids, 3U, 10.0f, 8U, 4U, 4U, NULL, NULL, b4, c4),
      NBASE_OK);
  for (uint32_t q = 0U; q < 3U; q++) {
    ASSERT_EQ_U64(c1[q], c4[q]);
    for (uint32_t j = 0U; j < c1[q]; j++) {
      ASSERT_EQ_U64(b1[q * 8U + j].id, b4[q * 8U + j].id);
      ASSERT_TRUE(b4[q * 8U + j].id != qids[q]);
    }
  }
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius_batch(
          idx, qids, 0U, 1.0f, 8U, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_OK);
  uint64_t miss_ids[2] = {1ULL, 9999ULL};
  ASSERT_STATUS(
      nbase_ivfpq_find_similar_radius_batch(
          idx, miss_ids, 2U, 1.0f, 8U, 4U, 2U, NULL, NULL, b1, c1),
      NBASE_ERR_NOT_FOUND);

  /* 4. Concurrent TSan readers + writer */
  ivfpq_rad_tsan_ctx_t tctx;
  tctx.idx = idx;
  atomic_init(&tctx.stop, false);
  atomic_init(&tctx.errors, 0);
  pthread_t t1, t2;
  ASSERT_TRUE(pthread_create(&t1, NULL, ivfpq_rad_tsan_reader, &tctx) == 0);
  ASSERT_TRUE(pthread_create(&t2, NULL, ivfpq_rad_tsan_reader, &tctx) == 0);
  for (uint32_t step = 0U; step < 30U; step++) {
    float uv[8];
    for (uint32_t d = 0U; d < dim; d++) {
      uv[d] = 5.0f + (float)step * 0.1f;
    }
    ASSERT_STATUS(nbase_ivfpq_upsert(idx, 100ULL + step, uv, dim), NBASE_OK);
  }
  atomic_store_explicit(&tctx.stop, true, memory_order_relaxed);
  pthread_join(t1, NULL);
  pthread_join(t2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&tctx.errors, memory_order_relaxed), 0ULL);

  nbase_ivfpq_destroy(idx);
}

static void test_ivfpq_id_map_swap_delete_reload_and_duplicates(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[256];
  snprintf(path, sizeof(path), "%s/idmap.nbiv", dir);

  const uint32_t dim = 8U;
  const uint32_t train_n = 64U;
  float train_vecs[64U * 8U];
  for (uint32_t i = 0U; i < train_n; i++) {
    for (uint32_t d = 0U; d < dim; d++) {
      train_vecs[(size_t)i * dim + d] = (float)(i + 1U) * 0.25f + (float)d * 0.03f;
    }
  }

  /* Single coarse list (nlist=1) forces all items into list 0 to stress swap-with-last. */
  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 1U, 2U);
  cfg.num_centroids = 16U;
  cfg.max_iters = 8U;
  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, train_vecs, train_n, &idx), NBASE_OK);

  const uint32_t n = 40U;
  uint64_t ids[40];
  float vecs[40U * 8U];
  for (uint32_t i = 0U; i < n; i++) {
    if (i == 0U) {
      ids[i] = 0ULL;
    } else if (i == n - 1U) {
      ids[i] = UINT64_MAX;
    } else {
      ids[i] = 1000ULL + (uint64_t)i;
    }
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[(size_t)i * dim + d] = (float)(i + 1U) * 0.2f + (float)d * 0.05f;
    }
  }
  ASSERT_STATUS(nbase_ivfpq_add(idx, ids, vecs, n), NBASE_OK);

  /* Record reference reconstructed vectors before deletions. */
  float ref_vecs[40U * 8U];
  bool ref_found[40];
  ASSERT_STATUS(nbase_ivfpq_reconstruct_batch(idx, ids, n, dim, ref_vecs, ref_found), NBASE_OK);
  for (uint32_t i = 0U; i < n; i++) {
    ASSERT_TRUE(ref_found[i]);
  }

  /* Delete first, middle, and last (UINT64_MAX) in a single batch so swap-delete moves
   * elements that may also appear later in the delete list. */
  uint64_t del_batch[5] = {0ULL, 1005ULL, 1038ULL, UINT64_MAX, 999999ULL};
  uint32_t del_cnt = 0U;
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, del_batch, 5U, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, 4ULL);
  ASSERT_STATUS(nbase_ivfpq_delete(idx, 1010ULL), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_delete(idx, 1010ULL), NBASE_ERR_NOT_FOUND);

  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 35ULL);

  bool cfound[40] = {false};
  uint32_t cex = 0U;
  ASSERT_STATUS(nbase_ivfpq_contains_batch(idx, ids, n, cfound, &cex), NBASE_OK);
  ASSERT_EQ_U64(cex, 35ULL);

  float got_vecs[40U * 8U];
  bool rfound[40] = {false};
  ASSERT_STATUS(nbase_ivfpq_reconstruct_batch(idx, ids, n, dim, got_vecs, rfound), NBASE_OK);
  for (uint32_t i = 0U; i < n; i++) {
    bool expect = !(ids[i] == 0ULL || ids[i] == 1005ULL || ids[i] == 1010ULL ||
                    ids[i] == 1038ULL || ids[i] == UINT64_MAX);
    ASSERT_TRUE(cfound[i] == expect);
    ASSERT_TRUE(rfound[i] == expect);
    ASSERT_TRUE(nbase_ivfpq_contains(idx, ids[i]) == expect);
    if (expect) {
      for (uint32_t d = 0U; d < dim; d++) {
        ASSERT_NEAR(got_vecs[(size_t)i * dim + d], ref_vecs[(size_t)i * dim + d], 1e-6, 1e-6);
      }
    }
  }

  /* Upsert both existing and new IDs, compact, save, and reload. */
  uint64_t up_ids[3] = {1001ULL, 0ULL, UINT64_MAX};
  float up_vecs[3U * 8U];
  for (uint32_t i = 0U; i < 3U; i++) {
    for (uint32_t d = 0U; d < dim; d++) {
      up_vecs[(size_t)i * dim + d] = (float)(i + 50U) * 0.1f + (float)d * 0.02f;
    }
  }
  ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, up_ids, up_vecs, 3U), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_upsert(idx, 1002ULL, up_vecs, dim), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_OK);
  nbase_ivfpq_destroy(idx);

  nbase_ivfpq_t *reloaded = NULL;
  ASSERT_STATUS(nbase_ivfpq_load(path, &reloaded), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, 0ULL));
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, UINT64_MAX));
  ASSERT_TRUE(!nbase_ivfpq_contains(reloaded, 1005ULL));
  float rec_u[8];
  ASSERT_STATUS(nbase_ivfpq_reconstruct(reloaded, UINT64_MAX, rec_u, dim), NBASE_OK);

  /* Duplicate ID added via nbase_ivfpq_add disables id_map safely and falls back to linear scan. */
  uint64_t dup_ids[2] = {0ULL, 7777ULL};
  ASSERT_STATUS(nbase_ivfpq_add(reloaded, dup_ids, up_vecs, 2U), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, 0ULL));
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, 7777ULL));
  bool dup_found[3] = {false};
  uint64_t chk_ids[3] = {0ULL, 7777ULL, 1005ULL};
  ASSERT_STATUS(nbase_ivfpq_contains_batch(reloaded, chk_ids, 3U, dup_found, &cex), NBASE_OK);
  ASSERT_TRUE(dup_found[0] && dup_found[1] && !dup_found[2]);
  ASSERT_EQ_U64(cex, 2ULL);

  /* Deleting 0ULL removes all duplicate occurrences; compact then rebuilds id_map. */
  ASSERT_STATUS(nbase_ivfpq_delete(reloaded, 0ULL), NBASE_OK);
  ASSERT_TRUE(!nbase_ivfpq_contains(reloaded, 0ULL));
  ASSERT_STATUS(nbase_ivfpq_compact(reloaded), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, 7777ULL));
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, UINT64_MAX));

  /* Deleting all entries resets id_map cleanly for subsequent adds. */
  uint64_t all_ids[64];
  uint32_t listed = 0U;
  uint64_t total_listed = 0ULL;
  ASSERT_STATUS(nbase_ivfpq_list_ids(reloaded, 0ULL, 64U, all_ids, &listed, &total_listed), NBASE_OK);
  ASSERT_EQ_U64(listed, total_listed);
  ASSERT_STATUS(nbase_ivfpq_delete_batch(reloaded, all_ids, listed, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, total_listed);
  ASSERT_STATUS(nbase_ivfpq_upsert(reloaded, 42ULL, up_vecs, dim), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(reloaded, 42ULL));

  nbase_ivfpq_destroy(reloaded);
  test_rm_rf(dir);
}

static void test_ivfpq_save_io_fault_preserves_snapshot(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[256];
  snprintf(path, sizeof(path), "%s/index.nbiv", dir);
  char tmp_path[264];
  snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);

  const uint32_t dim = 8U;
  const uint32_t train_n = 32U;
  float train_vecs[32U * 8U];
  test_fill_vectors(train_vecs, train_n, dim, 5151ULL);

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 4U, 2U);
  cfg.num_centroids = 8U;
  cfg.max_iters = 5U;
  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, train_vecs, train_n, &idx), NBASE_OK);

  uint64_t id1 = 10ULL;
  ASSERT_STATUS(nbase_ivfpq_add(idx, &id1, train_vecs, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_OK);

  uint64_t id2 = 20ULL;
  ASSERT_STATUS(nbase_ivfpq_add(idx, &id2, train_vecs + dim, 1U), NBASE_OK);

  ASSERT_TRUE(mkdir(tmp_path, 0755) == 0);
  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(tmp_path) == 0);

  nbase_ivfpq_t *disk = NULL;
  ASSERT_STATUS(nbase_ivfpq_load(path, &disk), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(disk, 10ULL) && !nbase_ivfpq_contains(disk, 20ULL));
  nbase_ivfpq_destroy(disk);

  ASSERT_STATUS(nbase_ivfpq_save(idx, path), NBASE_OK);
  nbase_ivfpq_destroy(idx);

  ASSERT_STATUS(nbase_ivfpq_load(path, &disk), NBASE_OK);
  ASSERT_TRUE(nbase_ivfpq_contains(disk, 10ULL) && nbase_ivfpq_contains(disk, 20ULL));
  nbase_ivfpq_destroy(disk);
  test_rm_rf(dir);
}

static void *ivfpq_id_map_churn_reader(void *raw) {
  ivfpq_rad_tsan_ctx_t *ctx = (ivfpq_rad_tsan_ctx_t *)raw;
  const uint64_t anchor_ids[4] = {100ULL, 102ULL, 105ULL, 107ULL};
  const uint64_t mixed_ids[6] = {100ULL, 99999ULL, 107ULL, 2010ULL, 3020ULL, 88888ULL};
  float rec[4U * 8U];
  bool rfound[4];
  bool mfound[6];
  uint32_t mex = 0U;
  nbase_result_t sres[16];
  nbase_result_t bres[2U * 8U];
  uint32_t bcnts[2];
  float q[8] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f};

  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_ivfpq_contains_batch(ctx->idx, mixed_ids, 6U, mfound, &mex) != NBASE_OK ||
        !mfound[0] || mfound[1] || !mfound[2] || mfound[5]) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    if (nbase_ivfpq_reconstruct_batch(ctx->idx, anchor_ids, 4U, 8U, rec, rfound) != NBASE_OK ||
        !rfound[0] || !rfound[1] || !rfound[2] || !rfound[3]) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    uint32_t sc = 0U;
    if (nbase_ivfpq_search_radius(ctx->idx, q, 100.0f, 8U, 4U, NULL, NULL, sres, &sc) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    uint64_t sim_q[2] = {100ULL, 107ULL};
    if (nbase_ivfpq_find_similar_radius_batch(
            ctx->idx, sim_q, 2U, 100.0f, 8U, 4U, 2U, NULL, NULL, bres, bcnts) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
#ifndef _WIN32
    struct timespec pause = {0, 200000L}; /* 200us so 3 readers don't starve the writer under ASan */
    nanosleep(&pause, NULL);
#endif
  }
  return NULL;
}

static void test_ivfpq_id_map_heavy_churn_compact_and_tsan(void) {
  const uint32_t dim = 8U;
  const uint32_t train_n = 64U;
  float train_vecs[64U * 8U];
  test_fill_vectors(train_vecs, train_n, dim, 6464ULL);

  nbase_ivfpq_config_t cfg = nbase_ivfpq_config_default(dim, 4U, 2U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.num_centroids = 8U;
  cfg.max_iters = 5U;
  cfg.seed = 6464ULL;

  nbase_ivfpq_t *idx = NULL;
  ASSERT_STATUS(nbase_ivfpq_train(&cfg, train_vecs, train_n, &idx), NBASE_OK);

  /* Phase 1: Grow id_map past 64-entry threshold (>200 entries). */
  const uint32_t n_grow = 220U;
  uint64_t *grow_ids = malloc((size_t)n_grow * sizeof(uint64_t));
  float *grow_vecs = malloc((size_t)n_grow * (size_t)dim * sizeof(float));
  ASSERT_TRUE(grow_ids != NULL && grow_vecs != NULL);
  test_fill_vectors(grow_vecs, n_grow, dim, 7070ULL);
  for (uint32_t i = 0U; i < n_grow; i++) {
    grow_ids[i] = 2000ULL + (uint64_t)i;
  }
  ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, grow_ids, grow_vecs, n_grow), NBASE_OK);

  /* Phase 2: Delete/insert cycles without compact to trigger tombstone-clearing rehashes. */
  uint64_t batch_ids[120];
  float batch_vecs[120U * 8U];
  test_fill_vectors(batch_vecs, 120U, dim, 8080ULL);
  for (uint32_t cycle = 0U; cycle < 4U; cycle++) {
    uint64_t del_base = 2000ULL + (uint64_t)cycle * 1000ULL;
    for (uint32_t i = 0U; i < 120U; i++) {
      batch_ids[i] = del_base + (uint64_t)i;
    }
    uint32_t del_cnt = 0U;
    ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, batch_ids, 120U, &del_cnt), NBASE_OK);
    ASSERT_EQ_U64(del_cnt, 120ULL);

    uint64_t ins_base = 3000ULL + (uint64_t)cycle * 1000ULL;
    for (uint32_t i = 0U; i < 120U; i++) {
      batch_ids[i] = ins_base + (uint64_t)i;
    }
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, batch_ids, batch_vecs, 120U), NBASE_OK);
  }

  /* Phase 3: Delete down to 20 entries and call compact repeatedly to force shrink & idempotency. */
  uint64_t live_ids[512];
  uint32_t got_cnt = 0U;
  uint64_t total_cnt = 0ULL;
  ASSERT_STATUS(nbase_ivfpq_list_ids(idx, 0ULL, 512U, live_ids, &got_cnt, &total_cnt), NBASE_OK);
  ASSERT_EQ_U64(got_cnt, 220ULL);
  ASSERT_EQ_U64(total_cnt, 220ULL);

  uint32_t del_cnt = 0U;
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, live_ids, 200U, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, 200ULL);
  ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
  ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);

  bool found20[20] = {false};
  uint32_t ex20 = 0U;
  ASSERT_STATUS(nbase_ivfpq_contains_batch(idx, live_ids + 200U, 20U, found20, &ex20), NBASE_OK);
  ASSERT_EQ_U64(ex20, 20ULL);
  for (uint32_t i = 0U; i < 20U; i++) {
    ASSERT_TRUE(found20[i]);
    ASSERT_TRUE(nbase_ivfpq_contains(idx, live_ids[200U + i]));
  }
  ASSERT_TRUE(!nbase_ivfpq_contains(idx, live_ids[0]));

  /* Phase 4: Delete all (count == 0 -> compact frees id_map) then grow again. */
  ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, live_ids + 200U, 20U, &del_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_cnt, 20ULL);
  ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
  nbase_ivfpq_stats_t st;
  ASSERT_STATUS(nbase_ivfpq_stats(idx, &st), NBASE_OK);
  ASSERT_EQ_U64(st.count, 0ULL);
  ASSERT_EQ_U64(st.dim, dim);

  /* Insert 8 fixed anchor IDs that stay live throughout Phase 5 TSan stress. */
  uint64_t anchor_ids[8];
  float anchor_vecs[8U * 8U];
  test_fill_vectors(anchor_vecs, 8U, dim, 9191ULL);
  for (uint32_t i = 0U; i < 8U; i++) {
    anchor_ids[i] = 100ULL + (uint64_t)i;
  }
  ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, anchor_ids, anchor_vecs, 8U), NBASE_OK);

  /* Phase 5: Concurrent TSan churn (disable via duplicate add + rebuild via compact + grow/shrink). */
  ivfpq_rad_tsan_ctx_t rctx;
  rctx.idx = idx;
  atomic_init(&rctx.stop, false);
  atomic_init(&rctx.errors, 0);

  pthread_t readers[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&readers[t], NULL, ivfpq_id_map_churn_reader, &rctx) == 0);
  }

  for (uint32_t round = 0U; round < 10U; round++) {
    uint64_t cids[80];
    for (uint32_t i = 0U; i < 80U; i++) {
      cids[i] = 2000ULL + (uint64_t)round * 10ULL + (uint64_t)i;
    }
    ASSERT_STATUS(nbase_ivfpq_upsert_batch(idx, cids, grow_vecs, 80U), NBASE_OK);
    if ((round % 3U) == 1U) {
      /* Duplicate ID added via nbase_ivfpq_add disables id_map under concurrent readers. */
      uint64_t dup_id = cids[0];
      ASSERT_STATUS(nbase_ivfpq_add(idx, &dup_id, grow_vecs, 1U), NBASE_OK);
      ASSERT_STATUS(nbase_ivfpq_delete(idx, dup_id), NBASE_OK);
      ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
    } else {
      uint32_t dcnt = 0U;
      ASSERT_STATUS(nbase_ivfpq_delete_batch(idx, cids, 60U, &dcnt), NBASE_OK);
      if ((round % 2U) == 0U) {
        ASSERT_STATUS(nbase_ivfpq_compact(idx), NBASE_OK);
      }
    }
  }

  atomic_store_explicit(&rctx.stop, true, memory_order_relaxed);
  for (int t = 0; t < 3; t++) {
    pthread_join(readers[t], NULL);
  }
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&rctx.errors, memory_order_relaxed), 0ULL);

  free(grow_ids);
  free(grow_vecs);
  nbase_ivfpq_destroy(idx);
}

void test_ivfpq_run(void) {
  RUN_TEST(test_ivfpq_train_add_search_euclidean_and_save_load);
  RUN_TEST(test_ivfpq_cosine_and_inner_product);
  RUN_TEST(test_ivfpq_concurrent_readers_writer_tsan);
  RUN_TEST(test_ivfpq_search_batch_mt_and_tsan);
  RUN_TEST(test_ivfpq_crud_upsert_delete_list_compact_and_tsan);
  RUN_TEST(test_ivfpq_parallel_batch_add_mt_and_cosine);
  RUN_TEST(test_ivfpq_delete_batch_and_tsan);
  RUN_TEST(test_ivfpq_upsert_batch_and_search_radius_tsan);
  RUN_TEST(test_ivfpq_search_batch_filtered_and_tsan);
  RUN_TEST(test_ivfpq_search_radius_batch_and_tsan);
  RUN_TEST(test_ivfpq_reconstruct_and_find_similar_batch_tsan);
  RUN_TEST(test_ivfpq_contains_batch_and_find_similar_radius_tsan);
  RUN_TEST(test_ivfpq_id_map_swap_delete_reload_and_duplicates);
  RUN_TEST(test_ivfpq_save_io_fault_preserves_snapshot);
  RUN_TEST(test_ivfpq_id_map_heavy_churn_compact_and_tsan);
}
