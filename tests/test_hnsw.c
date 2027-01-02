#include "test_common.h"
#include "nbase_internal.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static bool filter_mod_10(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 10ULL) == 0ULL;
}

static void test_hnsw_recall_500x16(void) {
  const uint32_t count = 500U;
  const uint32_t dim = 16U;
  const uint32_t k = 10U;

  float *vecs = malloc((size_t)count * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, count, dim, 1234ULL);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 42ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = (uint64_t)i;
    ASSERT_STATUS(nbase_add(db, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
  }

  float query[16];
  for (uint32_t q = 0U; q < 5U; q++) {
    test_fill_vectors(query, 1U, dim, 9000ULL + q);
    nbase_result_t actual[10];
    nbase_result_t expected[10];
    uint32_t act_n = 0U;
    uint32_t exp_n = 0U;
    ASSERT_STATUS(nbase_search(db, query, dim, k, NULL, actual, &act_n), NBASE_OK);
    test_brute_force(ids, vecs, NULL, count, dim, query, k, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);
    double recall = test_recall_at(actual, act_n, expected, exp_n, k);
    ASSERT_TRUE(recall >= 1.0);
  }

  nbase_close(db);
  free(vecs);
  free(ids);
}

static void test_hnsw_recall_2000x64(void) {
  const uint32_t count = 2000U;
  const uint32_t dim = 64U;
  const uint32_t k = 10U;
  const uint32_t nqueries = 10U;

  float *vecs = malloc((size_t)count * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, count, dim, 5678ULL);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 1337ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = (uint64_t)i;
    ASSERT_STATUS(nbase_add(db, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
  }

  float query[64];
  double sum_recall = 0.0;
  for (uint32_t q = 0U; q < nqueries; q++) {
    test_fill_vectors(query, 1U, dim, 20000ULL + q);
    nbase_result_t actual[10];
    nbase_result_t expected[10];
    uint32_t act_n = 0U;
    uint32_t exp_n = 0U;
    ASSERT_STATUS(nbase_search(db, query, dim, k, NULL, actual, &act_n), NBASE_OK);
    test_brute_force(ids, vecs, NULL, count, dim, query, k, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);
    sum_recall += test_recall_at(actual, act_n, expected, exp_n, k);
  }

  double avg_recall = sum_recall / (double)nqueries;
  ASSERT_TRUE(avg_recall >= 0.95);

  nbase_close(db);
  free(vecs);
  free(ids);
}

static void test_hnsw_ef_search_dial(void) {
  const uint32_t count = 2000U;
  const uint32_t dim = 64U;
  const uint32_t k = 10U;
  const uint32_t nqueries = 10U;

  float *vecs = malloc((size_t)count * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, count, dim, 31415ULL);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.hnsw_m = 8U;
  cfg.hnsw_ef_construction = 64U;
  cfg.hnsw_ef_search = 10U;
  cfg.seed = 27182ULL;

  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = (uint64_t)i;
    ASSERT_STATUS(nbase_add(db, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
  }

  float query[64];
  double sum_low = 0.0;
  double sum_high = 0.0;
  for (uint32_t q = 0U; q < nqueries; q++) {
    test_fill_vectors(query, 1U, dim, 40000ULL + q);
    nbase_result_t expected[10];
    nbase_result_t act_low[10];
    nbase_result_t act_high[10];
    uint32_t exp_n = 0U;
    uint32_t low_n = 0U;
    uint32_t high_n = 0U;
    test_brute_force(ids, vecs, NULL, count, dim, query, k, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);

    nbase_search_opts_t opts = nbase_search_opts_default();
    opts.ef_search = 1U;
    ASSERT_STATUS(nbase_search(db, query, dim, k, &opts, act_low, &low_n), NBASE_OK);
    opts.ef_search = 200U;
    ASSERT_STATUS(nbase_search(db, query, dim, k, &opts, act_high, &high_n), NBASE_OK);

    sum_low += test_recall_at(act_low, low_n, expected, exp_n, k);
    sum_high += test_recall_at(act_high, high_n, expected, exp_n, k);
  }

  double avg_low = sum_low / (double)nqueries;
  double avg_high = sum_high / (double)nqueries;
  ASSERT_TRUE(avg_high > avg_low);
  ASSERT_TRUE(avg_high >= 0.95);

  nbase_close(db);
  free(vecs);
  free(ids);
}

static void test_hnsw_metric_override_and_id_zero(void) {
  const uint32_t count = 800U;
  const uint32_t dim = 32U;
  const uint32_t k = 10U;

  float *vecs = malloc((size_t)count * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, count, dim, 8888ULL);

  /* Scale vector norms so Euclidean and Cosine top-k diverge sharply. */
  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = (uint64_t)i;
    float scale = 0.2f + (float)(i % 15U) * 1.5f;
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[(size_t)i * dim + d] *= scale;
    }
  }

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.seed = 999ULL;

  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  for (uint32_t i = 0U; i < count; i++) {
    ASSERT_STATUS(nbase_add(db, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
  }

  /* Verify id == 0 is returned when queried with its exact vector. */
  nbase_result_t zero_hit[1];
  uint32_t zero_n = 0U;
  ASSERT_STATUS(nbase_search(db, vecs, dim, 1U, NULL, zero_hit, &zero_n), NBASE_OK);
  ASSERT_EQ_U64(zero_n, 1ULL);
  ASSERT_EQ_U64(zero_hit[0].id, 0ULL);
  ASSERT_NEAR(zero_hit[0].distance, 0.0, 1e-6, 0.0);

  /* Per-search cosine override on Euclidean-built index. */
  float query[32];
  test_fill_vectors(query, 1U, dim, 7777ULL);

  nbase_search_opts_t opts = nbase_search_opts_default();
  opts.mode = NBASE_SEARCH_HNSW;
  opts.use_metric_override = true;
  opts.metric = NBASE_METRIC_COSINE;
  opts.ef_search = 150U;

  nbase_result_t actual[10];
  nbase_result_t expected[10];
  uint32_t act_n = 0U;
  uint32_t exp_n = 0U;
  ASSERT_STATUS(nbase_search(db, query, dim, k, &opts, actual, &act_n), NBASE_OK);
  test_brute_force(ids, vecs, NULL, count, dim, query, k, NBASE_METRIC_COSINE, NULL, NULL, expected, &exp_n);

  double recall = test_recall_at(actual, act_n, expected, exp_n, k);
  ASSERT_TRUE(recall >= 0.90);
  for (uint32_t i = 0U; i < act_n; i++) {
    double expected_cos = test_ref_distance(NBASE_METRIC_COSINE, query, vecs + (size_t)actual[i].id * dim, dim);
    ASSERT_NEAR(actual[i].distance, expected_cos, 1e-5, 1e-4);
  }

  nbase_close(db);
  free(vecs);
  free(ids);
}

static void test_hnsw_tombstones_rebuild_filter_and_seed(void) {
  const uint32_t count = 600U;
  const uint32_t dim = 16U;
  const uint32_t k = 10U;

  float *vecs = malloc((size_t)count * dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  bool *deleted = calloc(count, sizeof(bool));
  ASSERT_TRUE(vecs != NULL && ids != NULL && deleted != NULL);
  test_fill_vectors(vecs, count, dim, 2222ULL);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 2026ULL;

  nbase_db_t *db1 = NULL;
  nbase_db_t *db2 = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db1), NBASE_OK);
  ASSERT_STATUS(nbase_create(&cfg, &db2), NBASE_OK);

  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = (uint64_t)i;
    ASSERT_STATUS(nbase_add(db1, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
    ASSERT_STATUS(nbase_add(db2, ids[i], vecs + (size_t)i * dim, dim), NBASE_OK);
  }

  /* Deterministic reproducibility across identical seeded builds. */
  nbase_stats_t st1, st2;
  ASSERT_STATUS(nbase_stats(db1, &st1), NBASE_OK);
  ASSERT_STATUS(nbase_stats(db2, &st2), NBASE_OK);
  ASSERT_EQ_I64(st1.hnsw_max_level, st2.hnsw_max_level);

  float query[16];
  test_fill_vectors(query, 1U, dim, 4444ULL);
  nbase_result_t r1[10], r2[10];
  uint32_t n1 = 0U, n2 = 0U;
  ASSERT_STATUS(nbase_search(db1, query, dim, k, NULL, r1, &n1), NBASE_OK);
  ASSERT_STATUS(nbase_search(db2, query, dim, k, NULL, r2, &n2), NBASE_OK);
  ASSERT_EQ_U64(n1, n2);
  for (uint32_t i = 0U; i < n1; i++) {
    ASSERT_EQ_U64(r1[i].id, r2[i].id);
  }
  nbase_close(db2);

  /* Filter callback selects only 10% of vectors (id % 10 == 0). */
  nbase_search_opts_t fopts = nbase_search_opts_default();
  fopts.filter = filter_mod_10;
  fopts.ef_search = 100U;
  ASSERT_STATUS(nbase_search(db1, query, dim, k, &fopts, r1, &n1), NBASE_OK);
  ASSERT_EQ_U64(n1, k);
  for (uint32_t i = 0U; i < n1; i++) {
    ASSERT_TRUE((r1[i].id % 10ULL) == 0ULL);
  }

  /* Delete nearest hits (including id 0 and several top matches) -> never returned, even after save/open. */
  nbase_result_t top_before[10];
  uint32_t tb_n = 0U;
  ASSERT_STATUS(nbase_search(db1, vecs, dim, 5U, NULL, top_before, &tb_n), NBASE_OK);
  for (uint32_t i = 0U; i < tb_n; i++) {
    deleted[top_before[i].id] = true;
    ASSERT_STATUS(nbase_delete(db1, top_before[i].id), NBASE_OK);
  }

  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  ASSERT_STATUS(nbase_save(db1, dir), NBASE_OK);
  nbase_close(db1);

  ASSERT_STATUS(nbase_open(dir, &db1), NBASE_OK);
  ASSERT_STATUS(nbase_stats(db1, &st1), NBASE_OK);
  ASSERT_EQ_U64(st1.hnsw_deleted_nodes, tb_n);
  ASSERT_EQ_U64(st1.hnsw_active_nodes, count - tb_n);

  nbase_result_t after[10];
  uint32_t after_n = 0U;
  ASSERT_STATUS(nbase_search(db1, vecs, dim, k, NULL, after, &after_n), NBASE_OK);
  ASSERT_EQ_U64(after_n, k);
  for (uint32_t i = 0U; i < after_n; i++) {
    ASSERT_TRUE(!deleted[after[i].id]);
  }

  /* Rebuild clears tombstones and maintains high recall. */
  ASSERT_STATUS(nbase_rebuild_hnsw(db1), NBASE_OK);
  ASSERT_STATUS(nbase_stats(db1, &st1), NBASE_OK);
  ASSERT_EQ_U64(st1.hnsw_deleted_nodes, 0ULL);
  ASSERT_EQ_U64(st1.hnsw_active_nodes, count - tb_n);

  nbase_result_t expected[10];
  uint32_t exp_n = 0U;
  ASSERT_STATUS(nbase_search(db1, query, dim, k, NULL, after, &after_n), NBASE_OK);
  test_brute_force(ids, vecs, deleted, count, dim, query, k, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);
  ASSERT_TRUE(test_recall_at(after, after_n, expected, exp_n, k) >= 0.95);

  nbase_close(db1);
  test_rm_rf(dir);
  free(vecs);
  free(ids);
  free(deleted);
}

static void test_hnsw_batched_cosine_and_metric_override_recall(void) {
  const uint32_t count = 800U;
  const uint32_t dim = 64U;
  const uint32_t k = 10U;
  const uint32_t nqueries = 8U;

  float *vecs = malloc((size_t)count * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  bool *deleted = calloc(count, sizeof(bool));
  float *live_vecs = malloc((size_t)count * (size_t)dim * sizeof(float));
  uint64_t *live_ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL && deleted != NULL && live_vecs != NULL && live_ids != NULL);

  test_fill_vectors(vecs, count, dim, 6060ULL);
  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = 500ULL + (uint64_t)i;
    float scale = 0.25f + 0.5f * (float)(i % 5U);
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[(size_t)i * (size_t)dim + (size_t)d] *= scale;
    }
  }

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.hnsw_m = 16U;
  cfg.hnsw_ef_construction = 120U;
  cfg.hnsw_ef_search = 120U;
  cfg.seed = 2027ULL;

  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, count, dim, 4U), NBASE_OK);

  /* Exercise tombstones and upserts over the batched HNSW graph. */
  for (uint32_t i = 0U; i < count; i += 10U) {
    ASSERT_STATUS(nbase_delete(db, ids[i]), NBASE_OK);
    deleted[i] = true;
  }
  float up_vec[64];
  for (uint32_t d = 0U; d < dim; d++) {
    up_vec[d] = 0.1f + 0.01f * (float)d;
  }
  for (uint32_t i = 1U; i < count; i += 40U) {
    for (uint32_t d = 0U; d < dim; d++) {
      vecs[(size_t)i * (size_t)dim + (size_t)d] = up_vec[d] + 0.005f * (float)((i + d) % 7U);
    }
    ASSERT_STATUS(nbase_upsert(db, ids[i], vecs + (size_t)i * (size_t)dim, dim), NBASE_OK);
  }

  uint32_t live_cnt = 0U;
  for (uint32_t i = 0U; i < count; i++) {
    if (!deleted[i]) {
      live_ids[live_cnt] = ids[i];
      memcpy(live_vecs + (size_t)live_cnt * (size_t)dim,
             vecs + (size_t)i * (size_t)dim,
             (size_t)dim * sizeof(float));
      live_cnt++;
    }
  }

  float queries[8U * 64U];
  test_fill_vectors(queries, nqueries, dim, 7070ULL);

  nbase_result_t batch_res[8U * 10U];
  uint32_t batch_cnts[8] = {0};
  nbase_search_opts_t bopts = nbase_search_opts_default();
  bopts.mode = NBASE_SEARCH_HNSW;
  bopts.ef_search = 150U;
  bopts.num_threads = 4U;
  ASSERT_STATUS(
      nbase_search_batch(db, queries, nqueries, dim, k, &bopts, batch_res, batch_cnts),
      NBASE_OK);

  double cos_recall_sum = 0.0;
  for (uint32_t q = 0U; q < nqueries; q++) {
    ASSERT_EQ_U64(batch_cnts[q], k);
    nbase_result_t expected[10];
    uint32_t exp_n = 0U;
    test_brute_force(
        live_ids,
        live_vecs,
        NULL,
        live_cnt,
        dim,
        queries + (size_t)q * (size_t)dim,
        k,
        NBASE_METRIC_COSINE,
        NULL,
        NULL,
        expected,
        &exp_n);
    cos_recall_sum += test_recall_at(
        batch_res + (size_t)q * (size_t)k, batch_cnts[q], expected, exp_n, k);
    for (uint32_t j = 0U; j < batch_cnts[q]; j++) {
      uint32_t orig_idx = (uint32_t)(batch_res[(size_t)q * (size_t)k + (size_t)j].id - 500ULL);
      ASSERT_TRUE(!deleted[orig_idx]);
      double ref_d = test_ref_distance(
          NBASE_METRIC_COSINE,
          queries + (size_t)q * (size_t)dim,
          vecs + (size_t)orig_idx * (size_t)dim,
          dim);
      ASSERT_NEAR(batch_res[(size_t)q * (size_t)k + (size_t)j].distance, ref_d, 1e-4, 1e-4);
    }
  }
  ASSERT_TRUE((cos_recall_sum / (double)nqueries) >= 0.92);

  /* Inner product and Euclidean per-search overrides through batched HNSW traversal */
  nbase_metric_t overrides[2] = {NBASE_METRIC_INNER_PRODUCT, NBASE_METRIC_EUCLIDEAN};
  for (int m = 0; m < 2; m++) {
    nbase_search_opts_t oopts = nbase_search_opts_default();
    oopts.mode = NBASE_SEARCH_HNSW;
    oopts.ef_search = 160U;
    oopts.use_metric_override = true;
    oopts.metric = overrides[m];
    nbase_result_t actual[10];
    nbase_result_t expected[10];
    uint32_t act_n = 0U;
    uint32_t exp_n = 0U;
    ASSERT_STATUS(nbase_search(db, queries, dim, k, &oopts, actual, &act_n), NBASE_OK);
    test_brute_force(
        live_ids, live_vecs, NULL, live_cnt, dim, queries, k, overrides[m], NULL, NULL, expected, &exp_n);
    double r = test_recall_at(actual, act_n, expected, exp_n, k);
    ASSERT_TRUE(r >= 0.90);
    for (uint32_t j = 0U; j < act_n; j++) {
      uint32_t orig_idx = (uint32_t)(actual[j].id - 500ULL);
      double ref_d = test_ref_distance(overrides[m], queries, vecs + (size_t)orig_idx * (size_t)dim, dim);
      ASSERT_NEAR(actual[j].distance, ref_d, 1e-4, 1e-4);
    }
  }

  nbase_close(db);
  free(vecs);
  free(ids);
  free(deleted);
  free(live_vecs);
  free(live_ids);
}

static void test_hnsw_ef_construction_config_and_rebuild_ex(void) {
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(NULL), 0ULL);
  ASSERT_STATUS(nbase_rebuild_hnsw_ex(NULL, 2U, 100U), NBASE_ERR_INVALID_ARG);

  nbase_config_t no_hnsw_cfg = nbase_config_default(8U);
  no_hnsw_cfg.enable_hnsw = false;
  nbase_db_t *no_hnsw = NULL;
  ASSERT_STATUS(nbase_create(&no_hnsw_cfg, &no_hnsw), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(no_hnsw), 0ULL);
  ASSERT_STATUS(nbase_rebuild_hnsw_ex(no_hnsw, 2U, 100U), NBASE_ERR_UNSUPPORTED);
  nbase_close(no_hnsw);

  const uint32_t count = 400U;
  const uint32_t dim = 16U;
  const uint32_t k = 10U;
  float *vecs = malloc((size_t)count * (size_t)dim * sizeof(float));
  uint64_t *ids = malloc((size_t)count * sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  test_fill_vectors(vecs, count, dim, 7711ULL);

  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 909ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(db), 200ULL);

  for (uint32_t i = 0U; i < count; i++) {
    ids[i] = 1000ULL + (uint64_t)i;
  }
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, count, dim, 2U), NBASE_OK);

  ASSERT_STATUS(nbase_rebuild_hnsw_ex(db, 2U, 100U), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(db), 100ULL);

  /* ef_construction == 0 preserves existing ef_construction */
  ASSERT_STATUS(nbase_rebuild_hnsw_ex(db, 0U, 0U), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(db), 100ULL);

  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  nbase_close(db);

  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open(dir, &reopened), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(reopened), 100ULL);

  ASSERT_STATUS(nbase_rebuild_hnsw_ex(reopened, 2U, 240U), NBASE_OK);
  ASSERT_EQ_U64(nbase_hnsw_ef_construction(reopened), 240ULL);

  float query[16];
  test_fill_vectors(query, 1U, dim, 8822ULL);
  nbase_result_t actual[10];
  nbase_result_t expected[10];
  uint32_t act_n = 0U;
  uint32_t exp_n = 0U;
  ASSERT_STATUS(nbase_search(reopened, query, dim, k, NULL, actual, &act_n), NBASE_OK);
  test_brute_force(ids, vecs, NULL, count, dim, query, k, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);
  ASSERT_TRUE(test_recall_at(actual, act_n, expected, exp_n, k) >= 0.95);

  nbase_close(reopened);
  test_rm_rf(dir);
  free(vecs);
  free(ids);
}

static void test_hnsw_load_rejects_overflow_headers(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[320];
  snprintf(path, sizeof(path), "%s/bad.nbi", dir);

  /* 1. Crafted active_nodes + deleted_nodes wrapping uint64_t to 0. */
  nbi_header_t hdr;
  memset(&hdr, 0, sizeof(hdr));
  memcpy(hdr.magic, NBASE_NBI_MAGIC, 8);
  hdr.version = NBASE_NBI_VERSION;
  hdr.m = 16U;
  hdr.ef_construction = 200U;
  hdr.ef_search = 64U;
  hdr.node_count = 0U;
  hdr.active_nodes = UINT64_MAX;
  hdr.deleted_nodes = 1ULL;
  hdr.max_level = -1;
  hdr.entry_point = NBASE_INVALID_SLOT;
  hdr.payload_bytes = 0ULL;
  hdr.header_crc32 = nbase_crc32(&hdr, offsetof(nbi_header_t, header_crc32));

  FILE *fp = fopen(path, "wb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_TRUE(fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
  fclose(fp);

  nbase_hnsw_t *hnsw = NULL;
  ASSERT_STATUS(nbase_hnsw_load(path, &hnsw), NBASE_ERR_CORRUPT);
  ASSERT_TRUE(hnsw == NULL);

  /* 2. Crafted payload_bytes wrapping sizeof(nbi_header_t) + payload_bytes. */
  hdr.active_nodes = 0ULL;
  hdr.deleted_nodes = 0ULL;
  hdr.payload_bytes = UINT64_MAX - (uint64_t)sizeof(nbi_header_t) + 1ULL;
  hdr.header_crc32 = nbase_crc32(&hdr, offsetof(nbi_header_t, header_crc32));

  fp = fopen(path, "wb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_TRUE(fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
  fclose(fp);

  ASSERT_STATUS(nbase_hnsw_load(path, &hnsw), NBASE_ERR_CORRUPT);
  ASSERT_TRUE(hnsw == NULL);

  test_rm_rf(dir);
}

void test_hnsw_run(void) {
  RUN_TEST(test_hnsw_recall_500x16);
  RUN_TEST(test_hnsw_recall_2000x64);
  RUN_TEST(test_hnsw_ef_search_dial);
  RUN_TEST(test_hnsw_metric_override_and_id_zero);
  RUN_TEST(test_hnsw_tombstones_rebuild_filter_and_seed);
  RUN_TEST(test_hnsw_batched_cosine_and_metric_override_recall);
  RUN_TEST(test_hnsw_ef_construction_config_and_rebuild_ex);
  RUN_TEST(test_hnsw_load_rejects_overflow_headers);
}
