#include "test_common.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void test_clustered_online_assign_search_and_recluster(void) {
  nbase_clustered_config_t cfg = nbase_clustered_config_default(4U);
  cfg.target_cluster_size = 4U;
  cfg.max_clusters = 16U;
  cfg.distance_threshold = 0.35f;
  cfg.seed = 2025ULL;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  /* Two separated clusters around (0,0,0,0) and (5,5,0,0) */
  float a0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  float a1[4] = {0.1f, 0.0f, 0.0f, 0.0f};
  float a2[4] = {0.0f, 0.1f, 0.0f, 0.0f};
  float b0[4] = {5.0f, 5.0f, 0.0f, 0.0f};
  float b1[4] = {5.1f, 5.0f, 0.0f, 0.0f};
  float c0[4] = {10.0f, 0.0f, 0.0f, 0.0f};

  ASSERT_STATUS(nbase_clustered_add(cl, 1ULL, a0, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 2ULL, a1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 3ULL, a2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 4ULL, b0, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 5ULL, b1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 6ULL, c0, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_add(cl, 1ULL, a0, 4U), NBASE_ERR_ALREADY_EXISTS);

  nbase_clustered_stats_t st;
  ASSERT_STATUS(nbase_clustered_stats(cl, &st), NBASE_OK);
  ASSERT_EQ_U64(st.active_vectors, 6ULL);
  ASSERT_EQ_U64(st.cluster_count, 3ULL);
  ASSERT_TRUE(st.memory_bytes > 0ULL);

  nbase_result_t hits[3];
  uint32_t cnt = 0U;
  ASSERT_STATUS(nbase_clustered_search(cl, b0, 4U, 2U, 1U, hits, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 2ULL);
  ASSERT_EQ_U64(hits[0].id, 4ULL);
  ASSERT_EQ_U64(hits[1].id, 5ULL);

  /* Upsert moves id 6 from c0 near a0 and delete removes id 5 */
  float a3[4] = {0.05f, 0.05f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_clustered_upsert(cl, 6ULL, a3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_delete(cl, 5ULL), NBASE_OK);
  ASSERT_TRUE(!nbase_clustered_contains(cl, 5ULL));

  float out_v[4] = {0};
  ASSERT_STATUS(nbase_clustered_get(cl, 6ULL, out_v, 4U), NBASE_OK);
  ASSERT_NEAR(out_v[0], 0.05, 1e-6, 0.0);

  /* K-Means recluster into 2 clusters */
  ASSERT_STATUS(nbase_clustered_recluster(cl, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_stats(cl, &st), NBASE_OK);
  ASSERT_EQ_U64(st.cluster_count, 2ULL);
  ASSERT_EQ_U64(st.active_vectors, 5ULL);

  ASSERT_STATUS(nbase_clustered_search(cl, a0, 4U, 3U, 0U, hits, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(hits[0].id, 1ULL);

  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[300];
  snprintf(path, sizeof(path), "%s/index.nbcl", dir);
  ASSERT_STATUS(nbase_clustered_save(cl, path), NBASE_OK);
  nbase_clustered_destroy(cl);

  nbase_clustered_t *loaded = NULL;
  ASSERT_STATUS(nbase_clustered_load(path, &loaded), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_stats(loaded, &st), NBASE_OK);
  ASSERT_EQ_U64(st.active_vectors, 5ULL);
  ASSERT_EQ_U64(st.cluster_count, 2ULL);
  ASSERT_STATUS(nbase_clustered_search(loaded, b0, 4U, 1U, 1U, hits, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 1ULL);
  ASSERT_EQ_U64(hits[0].id, 4ULL);
  nbase_clustered_destroy(loaded);

  ASSERT_TRUE(test_flip_file_byte(path, 20L));
  ASSERT_STATUS(nbase_clustered_load(path, &loaded), NBASE_ERR_CORRUPT);

  test_rm_rf(dir);
}

static bool cl_even_filter(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 2ULL) == 0ULL;
}

typedef struct cl_mt_arg {
  nbase_clustered_t *cl;
  int err;
} cl_mt_arg_t;

static void *cl_reader_thread(void *raw) {
  cl_mt_arg_t *arg = (cl_mt_arg_t *)raw;
  float q[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  nbase_result_t hits[4];
  for (int iter = 0; iter < 50; iter++) {
    uint32_t cnt = 0U;
    nbase_status_t st = nbase_clustered_search(arg->cl, q, 4U, 4U, 0U, hits, &cnt);
    if (st != NBASE_OK) {
      arg->err = 1;
      break;
    }
    nbase_clustered_stats_t st_info;
    if (nbase_clustered_stats(arg->cl, &st_info) != NBASE_OK) {
      arg->err = 1;
      break;
    }
  }
  return NULL;
}

static void test_clustered_batch_filtered_and_concurrent(void) {
  nbase_clustered_config_t cfg = nbase_clustered_config_default(4U);
  cfg.target_cluster_size = 4U;
  cfg.max_clusters = 16U;
  cfg.distance_threshold = 0.5f;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t ids[6] = {10ULL, 11ULL, 12ULL, 13ULL, 14ULL, 15ULL};
  float vecs[24] = {
      1.0f, 0.0f, 0.0f, 0.0f,
      0.99f, 0.01f, 0.0f, 0.0f,
      0.98f, 0.02f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f, 0.0f,
      0.0f, 0.99f, 0.01f, 0.0f,
      0.0f, 0.0f, 1.0f, 0.0f
  };
  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, 6U, 4U), NBASE_OK);

  /* Duplicate ID inside add_batch fails cleanly without inserting partial batch */
  uint64_t bad_ids[2] = {100ULL, 100ULL};
  ASSERT_STATUS(nbase_clustered_add_batch(cl, bad_ids, vecs, 2U, 4U), NBASE_ERR_ALREADY_EXISTS);
  ASSERT_TRUE(!nbase_clustered_contains(cl, 100ULL));

  /* Filtered search selects only even IDs */
  float q[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  nbase_result_t hits[4];
  uint32_t cnt = 0U;
  ASSERT_STATUS(
      nbase_clustered_search_filtered(cl, q, 4U, 4U, 0U, cl_even_filter, NULL, hits, &cnt),
      NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  for (uint32_t i = 0U; i < cnt; i++) {
    ASSERT_TRUE((hits[i].id % 2ULL) == 0ULL);
  }
  ASSERT_EQ_U64(hits[0].id, 10ULL);

  /* Batch delete removes found IDs and ignores missing IDs */
  uint64_t del_ids[3] = {11ULL, 13ULL, 999ULL};
  uint32_t deleted = 0U;
  ASSERT_STATUS(nbase_clustered_delete_batch(cl, del_ids, 3U, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 2ULL);
  ASSERT_TRUE(!nbase_clustered_contains(cl, 11ULL));
  ASSERT_TRUE(!nbase_clustered_contains(cl, 13ULL));
  ASSERT_TRUE(nbase_clustered_contains(cl, 12ULL));

  /* Concurrent readers + writer verify rwlock under TSan */
  pthread_t readers[2];
  cl_mt_arg_t args[2] = {{cl, 0}, {cl, 0}};
  for (int t = 0; t < 2; t++) {
    ASSERT_TRUE(pthread_create(&readers[t], NULL, cl_reader_thread, &args[t]) == 0);
  }
  for (uint64_t wid = 1000ULL; wid < 1030ULL; wid++) {
    float wv[4] = {(float)(wid % 5ULL), 0.1f, 0.0f, 0.0f};
    ASSERT_STATUS(nbase_clustered_upsert(cl, wid, wv, 4U), NBASE_OK);
  }
  for (int t = 0; t < 2; t++) {
    pthread_join(readers[t], NULL);
    ASSERT_EQ_I64(args[t].err, 0);
  }

  nbase_clustered_destroy(cl);
}

static void *cl_list_reader_thread(void *raw) {
  cl_mt_arg_t *arg = (cl_mt_arg_t *)raw;
  uint64_t ids_buf[8];
  for (int iter = 0; iter < 50; iter++) {
    uint32_t got = 0U;
    uint64_t total = 0ULL;
    nbase_status_t st = nbase_clustered_list_ids(arg->cl, 0ULL, 8U, ids_buf, &got, &total);
    if (st != NBASE_OK || got > 8U) {
      arg->err = 1;
      break;
    }
    for (uint32_t i = 1U; i < got; i++) {
      if (ids_buf[i] <= ids_buf[i - 1U]) {
        arg->err = 1;
        break;
      }
    }
  }
  return NULL;
}

static void test_clustered_upsert_batch_and_list_ids(void) {
  nbase_clustered_config_t cfg = nbase_clustered_config_default(3U);
  cfg.target_cluster_size = 4U;
  cfg.max_clusters = 16U;
  cfg.distance_threshold = 0.5f;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t init_ids[3] = {30ULL, 10ULL, 20ULL};
  float init_vecs[9] = {
      0.0f, 0.0f, 1.0f,
      1.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f
  };
  ASSERT_STATUS(nbase_clustered_upsert_batch(cl, init_ids, init_vecs, 3U, 3U), NBASE_OK);

  /* Overwrite 20 + add 40 and 5 in a single batch */
  uint64_t up_ids[3] = {40ULL, 20ULL, 5ULL};
  float up_vecs[9] = {
      1.0f, 1.0f, 0.0f,
      0.0f, 0.5f, 0.5f,
      0.2f, 0.0f, 0.0f
  };
  ASSERT_STATUS(nbase_clustered_upsert_batch(cl, up_ids, up_vecs, 3U, 3U), NBASE_OK);

  float got_v[3] = {0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_clustered_get(cl, 20ULL, got_v, 3U), NBASE_OK);
  ASSERT_NEAR(got_v[1], 0.5, 1e-6, 0.0);

  /* Reject duplicate ID within same batch without adding new ID 99 */
  uint64_t dup_ids[3] = {99ULL, 40ULL, 99ULL};
  ASSERT_STATUS(nbase_clustered_upsert_batch(cl, dup_ids, up_vecs, 3U, 3U), NBASE_ERR_ALREADY_EXISTS);
  ASSERT_TRUE(!nbase_clustered_contains(cl, 99ULL));

  /* Reject NaN vector atomically without adding ID 88 */
  uint64_t nan_ids[2] = {88ULL, 89ULL};
  float nan_vecs[6] = {1.0f, 0.0f, 0.0f, 0.0f, NAN, 0.0f};
  ASSERT_STATUS(nbase_clustered_upsert_batch(cl, nan_ids, nan_vecs, 2U, 3U), NBASE_ERR_INVALID_VECTOR);
  ASSERT_TRUE(!nbase_clustered_contains(cl, 88ULL));

  /* Sorted paginated listing: [5, 10, 20, 30, 40] */
  uint64_t page[3];
  uint32_t cnt = 0U;
  uint64_t total = 0ULL;
  ASSERT_STATUS(nbase_clustered_list_ids(cl, 0ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 5ULL);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(page[0], 5ULL);
  ASSERT_EQ_U64(page[1], 10ULL);
  ASSERT_EQ_U64(page[2], 20ULL);

  ASSERT_STATUS(nbase_clustered_list_ids(cl, 3ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 5ULL);
  ASSERT_EQ_U64(cnt, 2ULL);
  ASSERT_EQ_U64(page[0], 30ULL);
  ASSERT_EQ_U64(page[1], 40ULL);

  ASSERT_STATUS(nbase_clustered_list_ids(cl, 10ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 5ULL);
  ASSERT_EQ_U64(cnt, 0ULL);

  /* Concurrent list_ids reader + batch upsert writer under TSan */
  pthread_t rthr;
  cl_mt_arg_t rarg = {cl, 0};
  ASSERT_TRUE(pthread_create(&rthr, NULL, cl_list_reader_thread, &rarg) == 0);
  for (uint64_t step = 0ULL; step < 20ULL; step++) {
    uint64_t bids[2] = {500ULL + step, 600ULL + (step % 4ULL)};
    float bvecs[6] = {
        (float)step * 0.1f, 0.2f, 0.3f,
        0.4f, (float)step * 0.05f, 0.1f
    };
    ASSERT_STATUS(nbase_clustered_upsert_batch(cl, bids, bvecs, 2U, 3U), NBASE_OK);
  }
  pthread_join(rthr, NULL);
  ASSERT_EQ_I64(rarg.err, 0);

  nbase_clustered_destroy(cl);
}

static void *cl_batch_radius_reader_thread(void *raw) {
  cl_mt_arg_t *arg = (cl_mt_arg_t *)raw;
  uint64_t gids[3] = {10ULL, 20ULL, 999999ULL};
  float gvecs[9];
  bool gfound[3];
  float q[3] = {1.0f, 0.0f, 0.0f};
  nbase_result_t rres[8];
  for (int iter = 0; iter < 50; iter++) {
    if (nbase_clustered_get_batch(arg->cl, gids, 3U, 3U, gvecs, gfound) != NBASE_OK ||
        !gfound[0] || gfound[2]) {
      arg->err = 1;
      break;
    }
    uint32_t got = 0U;
    if (nbase_clustered_search_radius(arg->cl, q, 3U, 1.5f, 8U, 0U, NULL, NULL, rres, &got) != NBASE_OK) {
      arg->err = 2;
      break;
    }
    for (uint32_t i = 0U; i < got; i++) {
      if (rres[i].distance > 1.5f) {
        arg->err = 3;
        break;
      }
    }
  }
  return NULL;
}

static void test_clustered_get_batch_and_search_radius(void) {
  nbase_clustered_config_t cfg = nbase_clustered_config_default(3U);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.target_cluster_size = 3U;
  cfg.max_clusters = 16U;
  cfg.distance_threshold = 0.6f;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t ids[5] = {10ULL, 11ULL, 20ULL, 21ULL, 30ULL};
  float vecs[15] = {
      1.0f, 0.0f, 0.0f,
      1.2f, 0.0f, 0.0f,
      1.0f, 0.4f, 0.0f,
      0.0f, 3.0f, 0.0f,
      1.0f, 0.8f, 0.0f
  };
  ASSERT_STATUS(nbase_clustered_upsert_batch(cl, ids, vecs, 5U, 3U), NBASE_OK);

  /* Batch retrieval including missing ID + NULL out_found + count == 0 */
  uint64_t qids[4] = {30ULL, 999ULL, 10ULL, 11ULL};
  float out_v[12];
  bool found[4] = {false, true, false, false};
  for (int i = 0; i < 12; i++) {
    out_v[i] = 99.0f;
  }
  ASSERT_STATUS(nbase_clustered_get_batch(cl, qids, 4U, 3U, out_v, found), NBASE_OK);
  ASSERT_TRUE(found[0] && !found[1] && found[2] && found[3]);
  ASSERT_NEAR(out_v[0], 1.0, 1e-6, 0.0);
  ASSERT_NEAR(out_v[1], 0.8, 1e-6, 0.0);
  ASSERT_NEAR(out_v[3], 0.0, 1e-6, 0.0);
  ASSERT_NEAR(out_v[4], 0.0, 1e-6, 0.0);
  ASSERT_NEAR(out_v[5], 0.0, 1e-6, 0.0);
  ASSERT_NEAR(out_v[6], 1.0, 1e-6, 0.0);
  ASSERT_NEAR(out_v[9], 1.2, 1e-6, 0.0);
  ASSERT_STATUS(nbase_clustered_get_batch(cl, qids, 4U, 3U, out_v, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_get_batch(cl, NULL, 0U, 3U, NULL, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_get_batch(cl, qids, 4U, 2U, out_v, found), NBASE_ERR_DIM_MISMATCH);
  ASSERT_STATUS(nbase_clustered_get_batch(NULL, qids, 1U, 3U, out_v, found), NBASE_ERR_INVALID_ARG);

  /* Radius search: query [1, 0, 0], max_distance 0.45 should match IDs 10 (0.0), 11 (0.2), 20 (0.4) */
  float q[3] = {1.0f, 0.0f, 0.0f};
  nbase_result_t res[5];
  uint32_t cnt = 0U;
  ASSERT_STATUS(nbase_clustered_search_radius(cl, q, 3U, 0.45f, 5U, 0U, NULL, NULL, res, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(res[0].id, 10ULL);
  ASSERT_EQ_U64(res[1].id, 11ULL);
  ASSERT_EQ_U64(res[2].id, 20ULL);

  /* Filtered radius search skips odd ID 11 */
  ASSERT_STATUS(
      nbase_clustered_search_radius(cl, q, 3U, 0.45f, 5U, 0U, cl_even_filter, NULL, res, &cnt),
      NBASE_OK);
  ASSERT_EQ_U64(cnt, 2ULL);
  ASSERT_EQ_U64(res[0].id, 10ULL);
  ASSERT_EQ_U64(res[1].id, 20ULL);

  /* Radius error and zero-capacity checks */
  ASSERT_STATUS(nbase_clustered_search_radius(cl, q, 3U, 0.45f, 0U, 0U, NULL, NULL, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 0ULL);
  ASSERT_STATUS(nbase_clustered_search_radius(cl, q, 3U, NAN, 5U, 0U, NULL, NULL, res, &cnt), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_clustered_search_radius(cl, q, 2U, 0.5f, 5U, 0U, NULL, NULL, res, &cnt), NBASE_ERR_DIM_MISMATCH);
  float nanq[3] = {1.0f, NAN, 0.0f};
  ASSERT_STATUS(nbase_clustered_search_radius(cl, nanq, 3U, 0.5f, 5U, 0U, NULL, NULL, res, &cnt), NBASE_ERR_INVALID_VECTOR);

  /* Concurrent get_batch + search_radius readers against upsert writer under TSan */
  pthread_t readers[2];
  cl_mt_arg_t args[2] = {{cl, 0}, {cl, 0}};
  for (int t = 0; t < 2; t++) {
    ASSERT_TRUE(pthread_create(&readers[t], NULL, cl_batch_radius_reader_thread, &args[t]) == 0);
  }
  for (uint64_t step = 0ULL; step < 25ULL; step++) {
    float wv[3] = {0.0f, 5.0f + (float)step * 0.1f, 0.0f};
    ASSERT_STATUS(nbase_clustered_upsert(cl, 700ULL + step, wv, 3U), NBASE_OK);
  }
  for (int t = 0; t < 2; t++) {
    pthread_join(readers[t], NULL);
    ASSERT_EQ_I64(args[t].err, 0);
  }

  nbase_clustered_destroy(cl);
}

static void *cl_search_batch_reader_thread(void *raw) {
  cl_mt_arg_t *arg = (cl_mt_arg_t *)raw;
  float qs[4U * 4U];
  test_fill_vectors(qs, 4U, 4U, 9911ULL);
  nbase_result_t bres[4U * 3U];
  uint32_t bcnts[4U];
  for (int iter = 0; iter < 40; iter++) {
    if (nbase_clustered_search_batch(arg->cl, qs, 4U, 4U, 3U, 2U, 2U, bres, bcnts) != NBASE_OK) {
      arg->err = 1;
      break;
    }
  }
  return NULL;
}

static void test_clustered_compact_and_search_batch_mt(void) {
  const uint32_t dim = 4U;
  const uint32_t n = 120U;
  const uint32_t nq = 10U;
  const uint32_t k = 5U;

  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.target_cluster_size = 16U;
  cfg.max_clusters = 32U;
  cfg.distance_threshold = 0.5f;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  float *qs = malloc((size_t)nq * dim * sizeof(float));
  nbase_result_t *bres = malloc((size_t)nq * k * sizeof(nbase_result_t));
  uint32_t *bcnts = malloc((size_t)nq * sizeof(uint32_t));
  ASSERT_TRUE(ids && vecs && qs && bres && bcnts);

  test_fill_vectors(vecs, n, dim, 3100ULL);
  test_fill_vectors(qs, nq, dim, 3200ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + i;
  }
  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, n, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_recluster(cl, 8U), NBASE_OK);

  /* Batch search with 1 and 4 threads must match serial nbase_clustered_search */
  const uint32_t threads[2] = {1U, 4U};
  for (size_t ti = 0; ti < 2; ti++) {
    ASSERT_STATUS(
        nbase_clustered_search_batch(cl, qs, nq, dim, k, 4U, threads[ti], bres, bcnts),
        NBASE_OK);
    for (uint32_t q = 0U; q < nq; q++) {
      nbase_result_t single[5];
      uint32_t sc = 0U;
      ASSERT_STATUS(
          nbase_clustered_search(cl, qs + (size_t)q * dim, dim, k, 4U, single, &sc),
          NBASE_OK);
      ASSERT_EQ_U64(bcnts[q], sc);
      for (uint32_t r = 0U; r < sc; r++) {
        ASSERT_EQ_U64(bres[(size_t)q * k + r].id, single[r].id);
        ASSERT_NEAR(bres[(size_t)q * k + r].distance, single[r].distance, 1e-6, 1e-6);
      }
    }
  }

  /* Validation & edge cases */
  ASSERT_STATUS(nbase_clustered_search_batch(cl, NULL, 0U, dim, k, 2U, 2U, NULL, NULL), NBASE_OK);
  bcnts[0] = 77U;
  ASSERT_STATUS(nbase_clustered_search_batch(cl, qs, 2U, dim, 0U, 2U, 2U, NULL, bcnts), NBASE_OK);
  ASSERT_EQ_U64(bcnts[0], 0ULL);
  ASSERT_STATUS(nbase_clustered_search_batch(cl, qs, 2U, dim - 1U, k, 2U, 2U, bres, bcnts), NBASE_ERR_DIM_MISMATCH);
  qs[dim] = NAN;
  ASSERT_STATUS(nbase_clustered_search_batch(cl, qs, 2U, dim, k, 2U, 2U, bres, bcnts), NBASE_ERR_INVALID_VECTOR);
  qs[dim] = 0.25f;

  /* Delete 90 vectors to build tombstones, verify compact reclaims memory and preserves results */
  ASSERT_STATUS(nbase_clustered_delete_batch(cl, ids, 90U, NULL), NBASE_OK);
  nbase_clustered_stats_t pre_st, post_st;
  ASSERT_STATUS(nbase_clustered_stats(cl, &pre_st), NBASE_OK);
  ASSERT_EQ_U64(pre_st.active_vectors, 30ULL);

  ASSERT_STATUS(nbase_clustered_compact(cl), NBASE_OK);
  /* Idempotent no-op when tombstones == 0 */
  ASSERT_STATUS(nbase_clustered_compact(cl), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_stats(cl, &post_st), NBASE_OK);
  ASSERT_EQ_U64(post_st.active_vectors, 30ULL);
  ASSERT_TRUE(post_st.memory_bytes < pre_st.memory_bytes);
  ASSERT_STATUS(nbase_clustered_compact(NULL), NBASE_ERR_INVALID_ARG);

  float got_v[4] = {0};
  ASSERT_STATUS(nbase_clustered_get(cl, ids[95], got_v, dim), NBASE_OK);
  ASSERT_NEAR(got_v[0], vecs[95U * dim], 1e-6, 0.0);

  /* Concurrent batch searches + writer under TSan */
  pthread_t readers[2];
  cl_mt_arg_t rargs[2] = {{cl, 0}, {cl, 0}};
  for (int t = 0; t < 2; t++) {
    ASSERT_TRUE(pthread_create(&readers[t], NULL, cl_search_batch_reader_thread, &rargs[t]) == 0);
  }
  for (uint64_t wid = 1000ULL; wid < 1020ULL; wid++) {
    float wv[4] = {1.0f, (float)wid * 0.01f, 0.2f, 0.3f};
    ASSERT_STATUS(nbase_clustered_upsert(cl, wid, wv, dim), NBASE_OK);
  }
  for (int t = 0; t < 2; t++) {
    pthread_join(readers[t], NULL);
    ASSERT_EQ_I64(rargs[t].err, 0);
  }

  /* Verify save + load round-trip post-compact */
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[300];
  snprintf(path, sizeof(path), "%s/compacted.nbcl", dir);
  ASSERT_STATUS(nbase_clustered_save(cl, path), NBASE_OK);
  nbase_clustered_t *reloaded = NULL;
  ASSERT_STATUS(nbase_clustered_load(path, &reloaded), NBASE_OK);
  ASSERT_TRUE(nbase_clustered_contains(reloaded, ids[95]));
  ASSERT_TRUE(!nbase_clustered_contains(reloaded, ids[0]));
  nbase_clustered_destroy(reloaded);
  test_rm_rf(dir);

  free(bcnts);
  free(bres);
  free(qs);
  free(vecs);
  free(ids);
  nbase_clustered_destroy(cl);
}

typedef struct cl_sim_tsan_ctx {
  const nbase_clustered_t *cl;
  atomic_bool stop;
  atomic_int errors;
} cl_sim_tsan_ctx_t;

static void *cl_sim_reader_fn(void *raw) {
  cl_sim_tsan_ctx_t *ctx = (cl_sim_tsan_ctx_t *)raw;
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    nbase_result_t out[5];
    uint32_t got = 0U;
    if (nbase_clustered_find_similar(ctx->cl, 100ULL, 5U, 8U, NULL, NULL, out, &got) != NBASE_OK ||
        got == 0U) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t i = 0U; i < got; i++) {
      if (out[i].id == 100ULL) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      }
    }
  }
  return NULL;
}

static void test_clustered_find_similar_and_tsan(void) {
  const uint32_t dim = 8U;
  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.target_cluster_size = 8U;
  cfg.max_clusters = 8U;
  cfg.seed = 4418ULL;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  const uint32_t n = 32U;
  uint64_t *ids = malloc(n * sizeof(uint64_t));
  float *vecs = malloc((size_t)n * dim * sizeof(float));
  ASSERT_TRUE(ids != NULL && vecs != NULL);
  test_fill_vectors(vecs, n, dim, 5118ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + i;
  }
  /* Make id 101 closest to id 100, and id 102 second closest (even). */
  for (uint32_t d = 0U; d < dim; d++) {
    vecs[1U * dim + d] = vecs[d] + 0.01f;
    vecs[2U * dim + d] = vecs[d] + 0.05f;
  }

  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, n, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_recluster(cl, 4U), NBASE_OK);

  nbase_result_t res[5];
  uint32_t got = 0U;
  ASSERT_STATUS(nbase_clustered_find_similar(NULL, 100ULL, 5U, 4U, NULL, NULL, res, &got), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_clustered_find_similar(cl, 100ULL, 5U, 4U, NULL, NULL, NULL, &got), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_clustered_find_similar(cl, 100ULL, 5U, 4U, NULL, NULL, res, NULL), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_clustered_find_similar(cl, 9999ULL, 5U, 4U, NULL, NULL, res, &got), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_clustered_find_similar(cl, 100ULL, 0U, 4U, NULL, NULL, NULL, &got), NBASE_OK);
  ASSERT_EQ_U64(got, 0ULL);

  ASSERT_STATUS(nbase_clustered_find_similar(cl, 100ULL, 5U, 0U, NULL, NULL, res, &got), NBASE_OK);
  ASSERT_EQ_U64(got, 5ULL);
  ASSERT_EQ_U64(res[0].id, 101ULL);
  for (uint32_t i = 0U; i < got; i++) {
    ASSERT_TRUE(res[i].id != 100ULL);
  }

  ASSERT_STATUS(nbase_clustered_find_similar(cl, 100ULL, 4U, 0U, cl_even_filter, NULL, res, &got), NBASE_OK);
  ASSERT_EQ_U64(got, 4ULL);
  ASSERT_EQ_U64(res[0].id, 102ULL);
  for (uint32_t i = 0U; i < got; i++) {
    ASSERT_TRUE((res[i].id % 2ULL) == 0ULL && res[i].id != 100ULL);
  }

  cl_sim_tsan_ctx_t ctx;
  ctx.cl = cl;
  atomic_init(&ctx.stop, false);
  atomic_init(&ctx.errors, 0);
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, cl_sim_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, cl_sim_reader_fn, &ctx) == 0);
  for (uint32_t step = 0U; step < 8U; step++) {
    ASSERT_STATUS(
        nbase_clustered_upsert(cl, 110ULL + (step % 4U), vecs + (size_t)(10U + step) * dim, dim),
        NBASE_OK);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  free(vecs);
  free(ids);
  nbase_clustered_destroy(cl);
}

typedef struct cl_flt_batch_tsan_ctx {
  nbase_clustered_t *cl;
  const float *qs;
  uint32_t dim;
  atomic_bool stop;
  atomic_int errors;
} cl_flt_batch_tsan_ctx_t;

static void *cl_flt_batch_reader_fn(void *raw) {
  cl_flt_batch_tsan_ctx_t *ctx = (cl_flt_batch_tsan_ctx_t *)raw;
  nbase_result_t res[20];
  uint32_t cnts[4];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_clustered_search_batch_filtered(
            ctx->cl, ctx->qs, 4U, ctx->dim, 5U, 4U, 2U, cl_even_filter, NULL, res, cnts) !=
        NBASE_OK) {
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

static void test_clustered_search_batch_filtered_and_tsan(void) {
  const uint32_t dim = 16U;
  const uint32_t n = 160U;
  const uint32_t nq = 6U;
  const uint32_t k = 5U;
  static const nbase_metric_t metrics[2] = {NBASE_METRIC_COSINE, NBASE_METRIC_EUCLIDEAN};

  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  float *qs = malloc((size_t)nq * (size_t)dim * sizeof(float));
  nbase_result_t *bres = malloc((size_t)nq * k * sizeof(nbase_result_t));
  uint32_t *bcnts = malloc((size_t)nq * sizeof(uint32_t));
  ASSERT_TRUE(ids && vecs && qs && bres && bcnts);

  test_fill_vectors(vecs, n, dim, 5101ULL);
  test_fill_vectors(qs, nq, dim, 5202ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 100ULL + i;
  }

  for (size_t mi = 0; mi < 2; mi++) {
    nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
    cfg.metric = metrics[mi];
    cfg.target_cluster_size = 24U;
    cfg.max_clusters = 16U;
    cfg.distance_threshold = 2.0f;
    cfg.seed = 4040ULL + (uint64_t)mi;

    nbase_clustered_t *cl = NULL;
    ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);
    ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, n, dim), NBASE_OK);
    ASSERT_STATUS(nbase_clustered_recluster(cl, 4U), NBASE_OK);

    const uint32_t threads[2] = {1U, 4U};
    for (size_t ti = 0; ti < 2; ti++) {
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, qs, nq, dim, k, 4U, threads[ti], cl_even_filter, NULL, bres, bcnts),
          NBASE_OK);
      for (uint32_t q = 0U; q < nq; q++) {
        nbase_result_t sres[5];
        uint32_t scnt = 0U;
        ASSERT_STATUS(
            nbase_clustered_search_filtered(
                cl, qs + (size_t)q * dim, dim, k, 4U, cl_even_filter, NULL, sres, &scnt),
            NBASE_OK);
        ASSERT_EQ_U64(bcnts[q], scnt);
        for (uint32_t r = 0U; r < scnt; r++) {
          ASSERT_EQ_U64(bres[(size_t)q * k + r].id, sres[r].id);
          ASSERT_TRUE((sres[r].id % 2ULL) == 0ULL);
          ASSERT_NEAR((double)bres[(size_t)q * k + r].distance, (double)sres[r].distance, 1e-5, 1e-5);
        }
      }
    }

    if (mi == 0U) {
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              NULL, qs, nq, dim, k, 4U, 2U, cl_even_filter, NULL, bres, bcnts),
          NBASE_ERR_INVALID_ARG);
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, NULL, 0U, dim, k, 4U, 2U, cl_even_filter, NULL, NULL, NULL),
          NBASE_OK);
      bcnts[0] = 55U;
      bcnts[1] = 77U;
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, qs, 2U, dim, 0U, 4U, 2U, cl_even_filter, NULL, NULL, bcnts),
          NBASE_OK);
      ASSERT_EQ_U64(bcnts[0], 0ULL);
      ASSERT_EQ_U64(bcnts[1], 0ULL);
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, qs, 2U, dim, 0U, 4U, 2U, cl_even_filter, NULL, NULL, NULL),
          NBASE_ERR_INVALID_ARG);
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, qs, 2U, dim, k, 4U, 2U, cl_even_filter, NULL, NULL, bcnts),
          NBASE_ERR_INVALID_ARG);
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, qs, 2U, dim + 1U, k, 4U, 2U, cl_even_filter, NULL, bres, bcnts),
          NBASE_ERR_DIM_MISMATCH);
      float bad_fq[16] = {0};
      bad_fq[0] = NAN;
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, bad_fq, 1U, dim, k, 4U, 1U, cl_even_filter, NULL, bres, bcnts),
          NBASE_ERR_INVALID_VECTOR);
      bad_fq[0] = -INFINITY;
      ASSERT_STATUS(
          nbase_clustered_search_batch_filtered(
              cl, bad_fq, 1U, dim, 0U, 4U, 1U, cl_even_filter, NULL, NULL, bcnts),
          NBASE_ERR_INVALID_VECTOR);

      cl_flt_batch_tsan_ctx_t ctx = {cl, qs, dim, false, 0};
      pthread_t r1, r2;
      ASSERT_TRUE(pthread_create(&r1, NULL, cl_flt_batch_reader_fn, &ctx) == 0);
      ASSERT_TRUE(pthread_create(&r2, NULL, cl_flt_batch_reader_fn, &ctx) == 0);
      for (uint32_t step = 0U; step < 10U; step++) {
        uint64_t tid = 2000ULL + (step % 4ULL);
        ASSERT_STATUS(
            nbase_clustered_upsert(cl, tid, vecs + (size_t)(step * 3U) * dim, dim),
            NBASE_OK);
      }
      atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
      pthread_join(r1, NULL);
      pthread_join(r2, NULL);
      ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);
    }

    nbase_clustered_destroy(cl);
  }

  free(bcnts);
  free(bres);
  free(qs);
  free(vecs);
  free(ids);
}

typedef struct cl_sim_batch_tsan_ctx {
  const nbase_clustered_t *cl;
  const uint64_t *qids;
  uint32_t qcnt;
  atomic_bool stop;
  atomic_int errors;
} cl_sim_batch_tsan_ctx_t;

static bool cl_sim_even_filter(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 2ULL) == 0ULL;
}

static void *cl_sim_batch_reader_fn(void *raw) {
  cl_sim_batch_tsan_ctx_t *ctx = (cl_sim_batch_tsan_ctx_t *)raw;
  nbase_result_t res[16];
  uint32_t cnts[4] = {0};
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_clustered_find_similar_batch(
            ctx->cl, ctx->qids, ctx->qcnt, 4U, 4U, 2U, cl_sim_even_filter, NULL, res, cnts) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < ctx->qcnt; q++) {
      for (uint32_t j = 0U; j < cnts[q]; j++) {
        uint64_t rid = res[(size_t)q * 4U + (size_t)j].id;
        if (rid == ctx->qids[q] || (rid % 2ULL) != 0ULL) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          break;
        }
      }
    }
  }
  return NULL;
}

static void test_clustered_find_similar_batch_and_tsan(void) {
  const uint32_t n = 100U;
  const uint32_t dim = 8U;
  const uint32_t k = 5U;

  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.target_cluster_size = 16U;
  cfg.max_clusters = 16U;
  cfg.seed = 9001ULL;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  ASSERT_TRUE(ids && vecs);
  test_fill_vectors(vecs, n, dim, 9101ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = (i == 0U) ? 0ULL : (200ULL + (uint64_t)i);
  }
  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, n, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_recluster(cl, 8U), NBASE_OK);

  const uint64_t qids[4] = {0ULL, 211ULL, 240ULL, 289ULL};
  const uint32_t qcnt = 4U;
  nbase_result_t b1[4U * 5U];
  nbase_result_t b4[4U * 5U];
  nbase_result_t single[5U];
  uint32_t c1[4] = {0};
  uint32_t c4[4] = {0};

  const uint64_t missing[2] = {0ULL, 999999ULL};
  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, missing, 2U, k, 4U, 2U, NULL, NULL, b1, c1),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, NULL, 0U, k, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_OK);
  uint32_t zc[2] = {8U, 8U};
  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, qids, 2U, 0U, 4U, 2U, NULL, NULL, NULL, zc),
      NBASE_OK);
  ASSERT_EQ_U64(zc[0], 0ULL);
  ASSERT_EQ_U64(zc[1], 0ULL);
  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, qids, 2U, k, 4U, 2U, NULL, NULL, NULL, c1),
      NBASE_ERR_INVALID_ARG);

  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, qids, qcnt, k, 4U, 1U, cl_sim_even_filter, NULL, b1, c1),
      NBASE_OK);
  ASSERT_STATUS(
      nbase_clustered_find_similar_batch(cl, qids, qcnt, k, 4U, 4U, cl_sim_even_filter, NULL, b4, c4),
      NBASE_OK);
  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_clustered_find_similar(cl, qids[q], k, 4U, cl_sim_even_filter, NULL, single, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(c1[q], sc);
    ASSERT_EQ_U64(c4[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * (size_t)k + (size_t)j;
      ASSERT_TRUE(b1[idx].id != qids[q]);
      ASSERT_EQ_U64(b1[idx].id, single[j].id);
      ASSERT_EQ_U64(b4[idx].id, single[j].id);
      ASSERT_NEAR(b1[idx].distance, single[j].distance, 1e-6, 1e-6);
      ASSERT_EQ_U64(b1[idx].id % 2ULL, 0ULL);
    }
  }

  /* TSan concurrent find_similar_batch readers + upserts */
  cl_sim_batch_tsan_ctx_t ctx = {cl, qids, qcnt, false, 0};
  pthread_t r1, r2;
  ASSERT_TRUE(pthread_create(&r1, NULL, cl_sim_batch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&r2, NULL, cl_sim_batch_reader_fn, &ctx) == 0);
  for (uint32_t step = 0U; step < 10U; step++) {
    uint64_t uid = 205ULL + (uint64_t)(step % 3U);
    ASSERT_STATUS(
        nbase_clustered_upsert(cl, uid, vecs + (size_t)(step * 2U) * (size_t)dim, dim),
        NBASE_OK);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(r1, NULL);
  pthread_join(r2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_clustered_destroy(cl);
  free(vecs);
  free(ids);
}

typedef struct cl_rad_batch_tsan_ctx {
  const nbase_clustered_t *cl;
  const float *qs;
  uint32_t dim;
  float max_distance;
  atomic_bool stop;
  atomic_int errors;
} cl_rad_batch_tsan_ctx_t;

static void *cl_rad_batch_reader_fn(void *raw) {
  cl_rad_batch_tsan_ctx_t *ctx = (cl_rad_batch_tsan_ctx_t *)raw;
  nbase_result_t res[16];
  uint32_t cnts[4] = {0};
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    if (nbase_clustered_search_radius_batch(
            ctx->cl, ctx->qs, 4U, ctx->dim, ctx->max_distance, 4U, 4U, 2U, cl_sim_even_filter, NULL, res, cnts) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 4U; q++) {
      for (uint32_t j = 0U; j < cnts[q]; j++) {
        nbase_result_t item = res[(size_t)q * 4U + (size_t)j];
        if ((item.id % 2ULL) != 0ULL || item.distance > ctx->max_distance) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          break;
        }
      }
    }
  }
  return NULL;
}

static void test_clustered_search_radius_batch_and_tsan(void) {
  const uint32_t n = 96U;
  const uint32_t dim = 8U;
  const uint32_t nq = 4U;
  const uint32_t max_res = 6U;

  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.target_cluster_size = 16U;
  cfg.max_clusters = 16U;
  cfg.seed = 9501ULL;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t *ids = malloc((size_t)n * sizeof(uint64_t));
  float *vecs = malloc((size_t)n * (size_t)dim * sizeof(float));
  float *qs = malloc((size_t)nq * (size_t)dim * sizeof(float));
  ASSERT_TRUE(ids && vecs && qs);
  test_fill_vectors(vecs, n, dim, 9502ULL);
  for (uint32_t i = 0U; i < n; i++) {
    ids[i] = 500ULL + (uint64_t)i;
  }
  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, n, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_recluster(cl, 8U), NBASE_OK);

  for (uint32_t q = 0U; q < nq; q++) {
    memcpy(qs + (size_t)q * (size_t)dim, vecs + (size_t)(q * 16U) * (size_t)dim, (size_t)dim * sizeof(float));
  }

  nbase_result_t b1[4U * 6U];
  nbase_result_t b4[4U * 6U];
  nbase_result_t single[6U];
  uint32_t c1[4] = {0};
  uint32_t c4[4] = {0};

  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(NULL, qs, nq, dim, 1.0f, max_res, 4U, 2U, NULL, NULL, b1, c1),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, NULL, 0U, dim, NAN, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, NULL, 0U, dim, INFINITY, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, qs, nq, dim + 1U, 1.0f, max_res, 4U, 2U, NULL, NULL, b1, c1),
      NBASE_ERR_DIM_MISMATCH);
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, NULL, 0U, dim, 1.0f, max_res, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_OK);
  uint32_t zc[2] = {9U, 9U};
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, qs, 2U, dim, 1.0f, 0U, 4U, 2U, NULL, NULL, NULL, zc),
      NBASE_OK);
  ASSERT_EQ_U64(zc[0], 0ULL);
  ASSERT_EQ_U64(zc[1], 0ULL);

  float bad_q[8] = {0};
  bad_q[0] = NAN;
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, bad_q, 1U, dim, 1.0f, max_res, 4U, 1U, NULL, NULL, b1, c1),
      NBASE_ERR_INVALID_VECTOR);
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, bad_q, 1U, dim, 1.0f, 0U, 4U, 1U, NULL, NULL, NULL, c1),
      NBASE_ERR_INVALID_VECTOR);
  c1[0] = 3U;
  c1[1] = 4U;
  ASSERT_STATUS(
      nbase_clustered_search_radius_batch(cl, qs, 2U, dim, -1.0f, max_res, 4U, 1U, NULL, NULL, b1, c1),
      NBASE_OK);
  ASSERT_EQ_U64(c1[0], 0ULL);
  ASSERT_EQ_U64(c1[1], 0ULL);

  const float max_dist = 1.15f;
  for (int flt_mode = 0; flt_mode < 2; flt_mode++) {
    nbase_filter_fn fn = (flt_mode == 1) ? cl_sim_even_filter : NULL;
    ASSERT_STATUS(
        nbase_clustered_search_radius_batch(cl, qs, nq, dim, max_dist, max_res, 4U, 1U, fn, NULL, b1, c1),
        NBASE_OK);
    ASSERT_STATUS(
        nbase_clustered_search_radius_batch(cl, qs, nq, dim, max_dist, max_res, 4U, 4U, fn, NULL, b4, c4),
        NBASE_OK);
    for (uint32_t q = 0U; q < nq; q++) {
      uint32_t sc = 0U;
      ASSERT_STATUS(
          nbase_clustered_search_radius(
              cl, qs + (size_t)q * (size_t)dim, dim, max_dist, max_res, 4U, fn, NULL, single, &sc),
          NBASE_OK);
      ASSERT_EQ_U64(c1[q], sc);
      ASSERT_EQ_U64(c4[q], sc);
      for (uint32_t j = 0U; j < sc; j++) {
        nbase_result_t r1 = b1[(size_t)q * (size_t)max_res + (size_t)j];
        nbase_result_t r4 = b4[(size_t)q * (size_t)max_res + (size_t)j];
        ASSERT_EQ_U64(r1.id, single[j].id);
        ASSERT_EQ_U64(r4.id, single[j].id);
        ASSERT_TRUE(r1.distance <= max_dist);
        ASSERT_TRUE(fabsf(r1.distance - single[j].distance) < 1e-6f);
        ASSERT_TRUE(fabsf(r4.distance - single[j].distance) < 1e-6f);
      }
    }
  }

  cl_rad_batch_tsan_ctx_t ctx = {cl, qs, dim, max_dist, false, 0};
  pthread_t t1, t2;
  ASSERT_TRUE(pthread_create(&t1, NULL, cl_rad_batch_reader_fn, &ctx) == 0);
  ASSERT_TRUE(pthread_create(&t2, NULL, cl_rad_batch_reader_fn, &ctx) == 0);
  for (uint32_t step = 0U; step < 10U; step++) {
    uint64_t uid = 510ULL + (uint64_t)(step % 4U) * 2ULL;
    ASSERT_STATUS(
        nbase_clustered_upsert(cl, uid, vecs + (size_t)(step * 2U) * (size_t)dim, dim),
        NBASE_OK);
  }
  atomic_store_explicit(&ctx.stop, true, memory_order_relaxed);
  pthread_join(t1, NULL);
  pthread_join(t2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_clustered_destroy(cl);
  free(qs);
  free(vecs);
  free(ids);
}

typedef struct cl_rad_tsan_ctx {
  nbase_clustered_t *cl;
  atomic_bool stop;
  atomic_int errors;
} cl_rad_tsan_ctx_t;

static bool cl_even_id_filter(uint64_t id, void *ctx) {
  (void)ctx;
  return (id % 2ULL) == 0ULL;
}

static void *cl_rad_tsan_reader(void *raw) {
  cl_rad_tsan_ctx_t *ctx = (cl_rad_tsan_ctx_t *)raw;
  uint64_t cids[4] = {1ULL, 2ULL, 9999ULL, 4ULL};
  uint64_t qids[2] = {1ULL, 2ULL};
  nbase_result_t res[16];
  uint32_t cnts[2];
  while (!atomic_load_explicit(&ctx->stop, memory_order_relaxed)) {
    bool found[4] = {false};
    uint32_t ex_cnt = 0U;
    if (nbase_clustered_contains_batch(ctx->cl, cids, 4U, found, &ex_cnt) != NBASE_OK ||
        !found[0] || !found[1] || found[2] || !found[3] || ex_cnt != 3U) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    if (nbase_clustered_find_similar_radius_batch(
            ctx->cl, qids, 2U, 0.6f, 8U, 4U, 2U, NULL, NULL, res, cnts) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
  }
  return NULL;
}

static void test_clustered_contains_batch_and_find_similar_radius_tsan(void) {
  const uint32_t dim = 4U;
  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.max_clusters = 4U;
  cfg.seed = 777ULL;
  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  for (uint64_t i = 1ULL; i <= 20ULL; i++) {
    float v[4] = {(float)i * 0.1f, 0.0f, 0.0f, 0.0f};
    ASSERT_STATUS(nbase_clustered_add(cl, i, v, dim), NBASE_OK);
  }

  /* 1. contains_batch */
  uint64_t q_exists[5] = {1ULL, 500ULL, 10ULL, 1ULL, 20ULL};
  bool found[5] = {false};
  uint32_t ex_cnt = 0U;
  ASSERT_STATUS(nbase_clustered_contains_batch(cl, q_exists, 5U, found, &ex_cnt), NBASE_OK);
  ASSERT_TRUE(found[0] && !found[1] && found[2] && found[3] && found[4]);
  ASSERT_EQ_U64(ex_cnt, 4ULL);
  ASSERT_STATUS(nbase_clustered_contains_batch(cl, NULL, 0U, NULL, &ex_cnt), NBASE_OK);
  ASSERT_EQ_U64(ex_cnt, 0ULL);
  ASSERT_STATUS(nbase_clustered_contains_batch(cl, q_exists, 1U, NULL, NULL), NBASE_ERR_INVALID_ARG);

  /* 2. find_similar_radius */
  nbase_result_t sres[16];
  uint32_t scnt = 0U;
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius(cl, 10ULL, 0.25f, 16U, 4U, NULL, NULL, sres, &scnt),
      NBASE_OK);
  ASSERT_TRUE(scnt >= 2U);
  for (uint32_t i = 0U; i < scnt; i++) {
    ASSERT_TRUE(sres[i].id != 10ULL);
    ASSERT_TRUE(sres[i].distance <= 0.25f + 1e-5f);
  }
  uint32_t fcnt = 0U;
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius(
          cl, 10ULL, 0.25f, 16U, 4U, cl_even_id_filter, NULL, sres, &fcnt),
      NBASE_OK);
  for (uint32_t i = 0U; i < fcnt; i++) {
    ASSERT_TRUE((sres[i].id % 2ULL) == 0ULL && sres[i].id != 10ULL);
  }
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius(cl, 9999ULL, 0.5f, 4U, 4U, NULL, NULL, sres, &scnt),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius(cl, 10ULL, NAN, 4U, 4U, NULL, NULL, sres, &scnt),
      NBASE_ERR_INVALID_ARG);

  /* 3. find_similar_radius_batch: 1t vs 4t parity + edge cases */
  uint64_t batch_ids[3] = {1ULL, 10ULL, 20ULL};
  nbase_result_t b1[3U * 8U];
  nbase_result_t b4[3U * 8U];
  uint32_t c1[3] = {0};
  uint32_t c4[3] = {0};
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius_batch(
          cl, batch_ids, 3U, 0.25f, 8U, 4U, 1U, NULL, NULL, b1, c1),
      NBASE_OK);
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius_batch(
          cl, batch_ids, 3U, 0.25f, 8U, 4U, 4U, NULL, NULL, b4, c4),
      NBASE_OK);
  for (uint32_t q = 0U; q < 3U; q++) {
    ASSERT_EQ_U64(c1[q], c4[q]);
    for (uint32_t j = 0U; j < c1[q]; j++) {
      ASSERT_EQ_U64(b1[q * 8U + j].id, b4[q * 8U + j].id);
      ASSERT_TRUE(b4[q * 8U + j].id != batch_ids[q]);
    }
  }
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius_batch(
          cl, batch_ids, 0U, 0.25f, 8U, 4U, 2U, NULL, NULL, NULL, NULL),
      NBASE_OK);
  uint64_t miss_ids[2] = {1ULL, 9999ULL};
  ASSERT_STATUS(
      nbase_clustered_find_similar_radius_batch(
          cl, miss_ids, 2U, 0.25f, 8U, 4U, 2U, NULL, NULL, b1, c1),
      NBASE_ERR_NOT_FOUND);

  /* 4. Concurrent TSan readers + writer */
  cl_rad_tsan_ctx_t tctx;
  tctx.cl = cl;
  atomic_init(&tctx.stop, false);
  atomic_init(&tctx.errors, 0);
  pthread_t t1, t2;
  ASSERT_TRUE(pthread_create(&t1, NULL, cl_rad_tsan_reader, &tctx) == 0);
  ASSERT_TRUE(pthread_create(&t2, NULL, cl_rad_tsan_reader, &tctx) == 0);
  for (uint32_t step = 0U; step < 30U; step++) {
    float uv[4] = {10.0f + (float)step * 0.1f, 0.0f, 0.0f, 0.0f};
    ASSERT_STATUS(nbase_clustered_upsert(cl, 100ULL + step, uv, dim), NBASE_OK);
  }
  atomic_store_explicit(&tctx.stop, true, memory_order_relaxed);
  pthread_join(t1, NULL);
  pthread_join(t2, NULL);
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&tctx.errors, memory_order_relaxed), 0ULL);

  nbase_clustered_destroy(cl);
}

static void test_clustered_save_io_fault_preserves_snapshot(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char path[256];
  snprintf(path, sizeof(path), "%s/index.nbcl", dir);
  char tmp_path[264];
  snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);

  const uint32_t dim = 4U;
  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_clustered_add(cl, 10ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_save(cl, path), NBASE_OK);

  ASSERT_STATUS(nbase_clustered_add(cl, 20ULL, v2, dim), NBASE_OK);
  ASSERT_TRUE(mkdir(tmp_path, 0755) == 0);
  ASSERT_STATUS(nbase_clustered_save(cl, path), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(tmp_path) == 0);

  nbase_clustered_t *disk = NULL;
  ASSERT_STATUS(nbase_clustered_load(path, &disk), NBASE_OK);
  ASSERT_TRUE(nbase_clustered_contains(disk, 10ULL) && !nbase_clustered_contains(disk, 20ULL));
  nbase_clustered_destroy(disk);

  ASSERT_STATUS(nbase_clustered_save(cl, path), NBASE_OK);
  nbase_clustered_destroy(cl);

  ASSERT_STATUS(nbase_clustered_load(path, &disk), NBASE_OK);
  ASSERT_TRUE(nbase_clustered_contains(disk, 10ULL) && nbase_clustered_contains(disk, 20ULL));
  nbase_clustered_destroy(disk);
  test_rm_rf(dir);
}

typedef struct cl_rc_tsan_ctx {
  nbase_clustered_t *cl;
  const float *qs;
  uint32_t dim;
  atomic_bool stop;
  atomic_int errors;
} cl_rc_tsan_ctx_t;

static void *cl_rc_tsan_reader(void *raw) {
  cl_rc_tsan_ctx_t *ctx = (cl_rc_tsan_ctx_t *)raw;
  const uint64_t cids[4] = {1ULL, 12ULL, 24ULL, 9999ULL};
  const uint64_t sids[3] = {1ULL, 10ULL, 24ULL};
  nbase_result_t rres[3U * 6U];
  uint32_t rcnt[3];
  nbase_result_t sres[3U * 5U];
  uint32_t scnt[3];
  nbase_result_t fres[2U * 4U];
  uint32_t fcnt[2];

  while (!atomic_load_explicit(&ctx->stop, memory_order_acquire)) {
    bool cfound[4] = {false, false, false, false};
    uint32_t ex_cnt = 0U;
    if (nbase_clustered_contains_batch(ctx->cl, cids, 4U, cfound, &ex_cnt) != NBASE_OK ||
        !cfound[0] || !cfound[1] || !cfound[2] || cfound[3] || ex_cnt != 3U) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }

    if (nbase_clustered_search_radius_batch(
            ctx->cl, ctx->qs, 3U, ctx->dim, 4.0f, 6U, 4U, 2U, NULL, NULL, rres, rcnt) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 3U; q++) {
      if (rcnt[q] > 6U) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
        return NULL;
      }
      for (uint32_t j = 0U; j < rcnt[q]; j++) {
        if (rres[(size_t)q * 6U + (size_t)j].distance > 4.0f + 1e-4f) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          return NULL;
        }
      }
    }

    if (nbase_clustered_find_similar_batch(
            ctx->cl, sids, 3U, 5U, 4U, 2U, NULL, NULL, sres, scnt) != NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 3U; q++) {
      if (scnt[q] > 5U) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
        return NULL;
      }
      for (uint32_t j = 0U; j < scnt[q]; j++) {
        if (sres[(size_t)q * 5U + (size_t)j].id == sids[q]) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          return NULL;
        }
      }
    }

    if (nbase_clustered_search_batch_filtered(
            ctx->cl, ctx->qs, 2U, ctx->dim, 4U, 4U, 2U, cl_even_id_filter, NULL, fres, fcnt) !=
        NBASE_OK) {
      atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
      break;
    }
    for (uint32_t q = 0U; q < 2U; q++) {
      if (fcnt[q] > 4U) {
        atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
        return NULL;
      }
      for (uint32_t j = 0U; j < fcnt[q]; j++) {
        if ((fres[(size_t)q * 4U + (size_t)j].id % 2ULL) != 0ULL) {
          atomic_fetch_add_explicit(&ctx->errors, 1, memory_order_relaxed);
          return NULL;
        }
      }
    }

    struct timespec pause_ts = {0, 100000L};
    nanosleep(&pause_ts, NULL);
  }
  return NULL;
}

static void test_clustered_recluster_compact_tsan(void) {
  const uint32_t dim = 8U;
  const uint32_t total_vecs = 120U;
  const uint32_t pinned_vecs = 24U;
  const uint32_t churn_vecs = total_vecs - pinned_vecs;

  nbase_clustered_config_t cfg = nbase_clustered_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.target_cluster_size = 12U;
  cfg.max_clusters = 12U;
  cfg.distance_threshold = 2.5f;
  cfg.seed = 20261219ULL;

  nbase_clustered_t *cl = NULL;
  ASSERT_STATUS(nbase_clustered_create(&cfg, &cl), NBASE_OK);

  uint64_t *ids = malloc((size_t)total_vecs * sizeof(uint64_t));
  float *vecs = malloc((size_t)total_vecs * (size_t)dim * sizeof(float));
  float qs[3U * 8U];
  ASSERT_TRUE(ids && vecs);
  test_fill_vectors(vecs, total_vecs, dim, 4242ULL);
  for (uint32_t idx = 0U; idx < total_vecs; idx++) {
    ids[idx] = (uint64_t)(idx + 1U);
  }
  for (uint32_t q = 0U; q < 3U; q++) {
    memcpy(qs + (size_t)q * (size_t)dim, vecs + (size_t)(q * 8U) * (size_t)dim, (size_t)dim * sizeof(float));
  }

  ASSERT_STATUS(nbase_clustered_add_batch(cl, ids, vecs, total_vecs, dim), NBASE_OK);
  ASSERT_STATUS(nbase_clustered_recluster(cl, 6U), NBASE_OK);

  cl_rc_tsan_ctx_t ctx;
  ctx.cl = cl;
  ctx.qs = qs;
  ctx.dim = dim;
  atomic_init(&ctx.stop, false);
  atomic_init(&ctx.errors, 0);

  pthread_t readers[3];
  for (size_t r = 0U; r < 3U; r++) {
    ASSERT_TRUE(pthread_create(&readers[r], NULL, cl_rc_tsan_reader, &ctx) == 0);
  }

  const uint32_t cluster_targets[3] = {4U, 8U, 0U};
  for (uint32_t round = 0U; round < 8U; round++) {
    uint32_t del_offset = ((round % 2U) == 0U) ? pinned_vecs : (pinned_vecs + churn_vecs / 2U);
    uint32_t half_churn = churn_vecs / 2U;
    uint32_t deleted = 0U;
    ASSERT_STATUS(
        nbase_clustered_delete_batch(cl, ids + del_offset, half_churn, &deleted), NBASE_OK);
    ASSERT_EQ_U64(deleted, (uint64_t)half_churn);

    ASSERT_STATUS(nbase_clustered_compact(cl), NBASE_OK);
    ASSERT_STATUS(nbase_clustered_recluster(cl, cluster_targets[round % 3U]), NBASE_OK);

    for (uint32_t idx = pinned_vecs; idx < total_vecs; idx++) {
      vecs[(size_t)idx * (size_t)dim] += 0.01f;
    }
    ASSERT_STATUS(
        nbase_clustered_upsert_batch(
            cl, ids + pinned_vecs, vecs + (size_t)pinned_vecs * (size_t)dim, churn_vecs, dim),
        NBASE_OK);
    ASSERT_STATUS(nbase_clustered_recluster(cl, 6U), NBASE_OK);
    ASSERT_STATUS(nbase_clustered_compact(cl), NBASE_OK);
  }

  atomic_store_explicit(&ctx.stop, true, memory_order_release);
  for (size_t r = 0U; r < 3U; r++) {
    pthread_join(readers[r], NULL);
  }
  ASSERT_EQ_U64((uint64_t)atomic_load_explicit(&ctx.errors, memory_order_relaxed), 0ULL);

  nbase_clustered_stats_t st;
  ASSERT_STATUS(nbase_clustered_stats(cl, &st), NBASE_OK);
  ASSERT_EQ_U64(st.active_vectors, (uint64_t)total_vecs);
  ASSERT_EQ_U64(st.dim, (uint64_t)dim);
  ASSERT_TRUE(st.cluster_count > 0U && st.memory_bytes > 0ULL);

  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char snap_path[256];
  snprintf(snap_path, sizeof(snap_path), "%s/rc_tsan.nbcl", dir);
  ASSERT_STATUS(nbase_clustered_save(cl, snap_path), NBASE_OK);

  nbase_clustered_t *reloaded = NULL;
  ASSERT_STATUS(nbase_clustered_load(snap_path, &reloaded), NBASE_OK);
  nbase_clustered_stats_t r_st;
  ASSERT_STATUS(nbase_clustered_stats(reloaded, &r_st), NBASE_OK);
  ASSERT_EQ_U64(r_st.active_vectors, (uint64_t)total_vecs);
  ASSERT_TRUE(nbase_clustered_contains(reloaded, 1ULL));
  ASSERT_TRUE(nbase_clustered_contains(reloaded, 24ULL));
  ASSERT_TRUE(nbase_clustered_contains(reloaded, 120ULL));
  nbase_clustered_destroy(reloaded);

  test_rm_rf(dir);
  nbase_clustered_destroy(cl);
  free(vecs);
  free(ids);
}

void test_clustered_run(void) {
  RUN_TEST(test_clustered_online_assign_search_and_recluster);
  RUN_TEST(test_clustered_batch_filtered_and_concurrent);
  RUN_TEST(test_clustered_upsert_batch_and_list_ids);
  RUN_TEST(test_clustered_get_batch_and_search_radius);
  RUN_TEST(test_clustered_compact_and_search_batch_mt);
  RUN_TEST(test_clustered_find_similar_and_tsan);
  RUN_TEST(test_clustered_search_batch_filtered_and_tsan);
  RUN_TEST(test_clustered_find_similar_batch_and_tsan);
  RUN_TEST(test_clustered_search_radius_batch_and_tsan);
  RUN_TEST(test_clustered_contains_batch_and_find_similar_radius_tsan);
  RUN_TEST(test_clustered_save_io_fault_preserves_snapshot);
  RUN_TEST(test_clustered_recluster_compact_tsan);
}
