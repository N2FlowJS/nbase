#include "test_common.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_pdb_durable_eviction_and_partition_ids(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.seed = 4242ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[6 * 4];
  uint64_t ids[6] = {0ULL, 1ULL, 2ULL, 3ULL, 4ULL, 5ULL};
  test_fill_vectors(vecs, 6U, 4U, 888ULL);

  for (uint32_t i = 0U; i < 6U; i++) {
    ASSERT_STATUS(nbase_pdb_add(pdb, ids[i], vecs + (size_t)i * 4U, 4U), NBASE_OK);
    char label[16];
    snprintf(label, sizeof(label), "vec-%u", i);
    nbase_meta_field_t f[2] = {
        {"label", {.type = NBASE_META_STRING, .as = {.str = label}}},
        {"seq", {.type = NBASE_META_INT64, .as = {.i64 = (int64_t)i}}},
    };
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, ids[i], f, 2U), NBASE_OK);
  }
  ASSERT_STATUS(nbase_pdb_add(pdb, 0ULL, vecs, 4U), NBASE_ERR_ALREADY_EXISTS);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 6ULL);
  ASSERT_EQ_U64(st.total_partitions, 3ULL);
  ASSERT_EQ_U64(st.loaded_partitions, 1ULL);
  ASSERT_TRUE(st.eviction_count >= 2ULL);

  /* Search explicit evicted partition 0 even though partition 2 is currently active. */
  uint32_t target_pid = 0U;
  nbase_pdb_search_opts_t p_opts = nbase_pdb_search_opts_default();
  p_opts.partition_ids = &target_pid;
  p_opts.partition_id_count = 1U;

  nbase_result_t p0_hits[4];
  uint32_t p0_n = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, vecs, 4U, 4U, &p_opts, p0_hits, &p0_n), NBASE_OK);
  ASSERT_EQ_U64(p0_n, 2ULL);
  ASSERT_EQ_U64(p0_hits[0].id, 0ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Reopen from disk -> all 6 of 6 vectors and metadata must survive eviction & restart. */
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 6ULL);
  ASSERT_EQ_U64(st.total_partitions, 3ULL);

  for (uint32_t i = 0U; i < 6U; i++) {
    ASSERT_TRUE(nbase_pdb_contains(pdb, ids[i]));
    float out_v[4] = {0};
    ASSERT_STATUS(nbase_pdb_get(pdb, ids[i], out_v, 4U), NBASE_OK);
    for (uint32_t d = 0U; d < 4U; d++) {
      ASSERT_NEAR(out_v[d], vecs[i * 4U + d], 1e-6, 0.0);
    }
    nbase_meta_value_t mv;
    char sbuf[32];
    ASSERT_STATUS(nbase_pdb_get_meta(pdb, ids[i], "label", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
    char expected_lbl[16];
    snprintf(expected_lbl, sizeof(expected_lbl), "vec-%u", i);
    ASSERT_TRUE(strcmp(mv.as.str, expected_lbl) == 0);
  }

  /* Cross-partition search (HNSW and EXACT) matches brute-force oracle across all 3 partitions. */
  float query[4] = {0.25f, 0.5f, 0.75f, 0.1f};
  nbase_pdb_search_opts_t all_opts = nbase_pdb_search_opts_default();
  all_opts.search_all_partitions = true;
  all_opts.search.mode = NBASE_SEARCH_EXACT;

  nbase_result_t actual[6], expected[6];
  uint32_t act_n = 0U, exp_n = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, query, 4U, 6U, &all_opts, actual, &act_n), NBASE_OK);
  test_brute_force(ids, vecs, NULL, 6U, 4U, query, 6U, NBASE_METRIC_EUCLIDEAN, NULL, NULL, expected, &exp_n);
  ASSERT_EQ_U64(act_n, exp_n);
  for (uint32_t i = 0U; i < exp_n; i++) {
    ASSERT_EQ_U64(actual[i].id, expected[i].id);
  }

  all_opts.search.mode = NBASE_SEARCH_HNSW;
  ASSERT_STATUS(nbase_pdb_search(pdb, query, 4U, 6U, &all_opts, actual, &act_n), NBASE_OK);
  ASSERT_TRUE(test_recall_at(actual, act_n, expected, exp_n, 4U) >= 0.99);

  /* Upsert & delete across evicted partitions. */
  float updated[4] = {9.0f, 9.0f, 9.0f, 9.0f};
  ASSERT_STATUS(nbase_pdb_upsert(pdb, 0ULL, updated, 4U), NBASE_OK);
  float got[4] = {0};
  ASSERT_STATUS(nbase_pdb_get(pdb, 0ULL, got, 4U), NBASE_OK);
  ASSERT_NEAR(got[0], 9.0, 1e-6, 0.0);

  ASSERT_STATUS(nbase_pdb_delete(pdb, 1ULL), NBASE_OK);
  ASSERT_TRUE(!nbase_pdb_contains(pdb, 1ULL));
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Corrupt manifest.nbp -> open rejects with NBASE_ERR_CORRUPT. */
  char mpath[256];
  snprintf(mpath, sizeof(mpath), "%s/manifest.nbp", dir);
  ASSERT_TRUE(test_flip_file_byte(mpath, 16L));
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_ERR_CORRUPT);

  test_rm_rf(dir);
}

static void test_pdb_batch_text_hybrid_and_cache_stats(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.seed = 3131ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t ids[4] = {10ULL, 20ULL, 30ULL, 40ULL};
  float vecs[4 * 4] = {
      1.0f, 0.0f, 0.0f, 0.0f,
      0.95f, 0.05f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f, 0.0f,
      0.88f, 0.12f, 0.0f, 0.0f,
  };
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 4U, 4U, 2U), NBASE_OK);

  nbase_meta_field_t mf_sys = {"group", {.type = NBASE_META_STRING, .as = {.str = "sys"}}};
  nbase_meta_field_t mf_ml = {"group", {.type = NBASE_META_STRING, .as = {.str = "ml"}}};
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 10ULL, &mf_sys, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 20ULL, &mf_ml, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 40ULL, &mf_sys, 1U), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_set_text(pdb, 10ULL, "python machine learning model"), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 20ULL, "pure c11 avx2 hybrid vector engine"), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 40ULL, "avx2 simd quantization engine"), NBASE_OK);

  char tbuf[128];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 20ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "pure c11 avx2 hybrid vector engine") == 0);

  /* Cross-partition metadata query */
  nbase_meta_cond_t cond = {"group", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "sys"}}};
  nbase_meta_filter_t mflt = {&cond, 1U};
  uint64_t qids[4];
  uint32_t qcnt = 0U;
  ASSERT_STATUS(nbase_pdb_query_meta(pdb, &mflt, 4U, qids, &qcnt), NBASE_OK);
  ASSERT_EQ_U64(qcnt, 2ULL);
  ASSERT_EQ_U64(qids[0], 10ULL);
  ASSERT_EQ_U64(qids[1], 40ULL);

  /* Cross-partition text and hybrid search */
  nbase_scored_id_t thits[4];
  uint32_t thit_n = 0U;
  ASSERT_STATUS(nbase_pdb_search_text(pdb, "avx2 engine", 4U, NULL, thits, &thit_n), NBASE_OK);
  ASSERT_EQ_U64(thit_n, 2ULL);

  float qv[4] = {0.9f, 0.1f, 0.0f, 0.0f};
  nbase_scored_id_t hhits[4];
  uint32_t hhit_n = 0U;
  ASSERT_STATUS(nbase_pdb_search_hybrid(pdb, qv, 4U, "avx2 hybrid", 4U, 0.5f, 60.0f, NULL, hhits, &hhit_n), NBASE_OK);
  ASSERT_TRUE(hhit_n >= 2U);

  /* Cross-partition find_similar excludes source id */
  nbase_result_t sim[3];
  uint32_t sim_n = 0U;
  ASSERT_STATUS(nbase_pdb_find_similar(pdb, 10ULL, 2U, NULL, sim, &sim_n), NBASE_OK);
  ASSERT_EQ_U64(sim_n, 2ULL);
  ASSERT_TRUE(sim[0].id != 10ULL && sim[1].id != 10ULL);

  /* Compact, rebuild HNSW, and check cache_hits/cache_misses/memory_bytes */
  ASSERT_STATUS(nbase_pdb_compact(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_mt(pdb, 2U), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_delete_meta(pdb, 40ULL), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_delete_text(pdb, 40ULL), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 40ULL, tbuf, sizeof(tbuf), NULL), NBASE_ERR_NOT_FOUND);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_TRUE(st.cache_hits > 0ULL);
  ASSERT_TRUE(st.cache_misses > 0ULL);
  ASSERT_TRUE(st.memory_bytes > 0ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_delete_batch_filter_search_batch_and_graph(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(3U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t ids[5] = {1ULL, 2ULL, 3ULL, 4ULL, 5ULL};
  float vecs[5 * 3] = {
      1.0f, 0.0f, 0.0f,
      0.95f, 0.05f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.96f, 0.04f,
      0.0f, 0.0f, 1.0f
  };
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 5U, 3U, 2U), NBASE_OK);

  for (uint32_t i = 0U; i < 5U; i++) {
    nbase_meta_field_t fld = {"tag", {.type = NBASE_META_STRING, .as = {.str = (i >= 2U && i <= 3U) ? "drop" : "keep"}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, ids[i], &fld, 1U), NBASE_OK);
  }

  /* Batch search across partitions */
  float bqueries[2 * 3] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;
  nbase_result_t bres[4];
  uint32_t bcnts[2] = {0U, 0U};
  ASSERT_STATUS(nbase_pdb_search_batch(pdb, bqueries, 2U, 3U, 2U, &sopts, bres, bcnts), NBASE_OK);
  ASSERT_EQ_U64(bcnts[0], 2ULL);
  ASSERT_EQ_U64(bcnts[1], 2ULL);
  ASSERT_EQ_U64(bres[0].id, 1ULL);
  ASSERT_EQ_U64(bres[2].id, 3ULL);

  /* Extract relationships across partitions (2<->1 in p0, 3<->4 straddling p1/p1) */
  nbase_edge_t *edges = NULL;
  uint64_t edge_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_extract_relationships(pdb, 2U, 0.25f, &sopts, &edges, &edge_cnt), NBASE_OK);
  ASSERT_TRUE(edge_cnt >= 2ULL && edges != NULL);
  nbase_free_edges(edges);

  /* Delete batch removes id 5 and ignores missing id 999 */
  uint64_t del_ids[2] = {5ULL, 999ULL};
  uint32_t deleted = 0U;
  ASSERT_STATUS(nbase_pdb_delete_batch(pdb, del_ids, 2U, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 1ULL);
  ASSERT_TRUE(!nbase_pdb_contains(pdb, 5ULL));

  /* Delete by metadata filter removes ids 3 and 4 across partitions */
  nbase_meta_cond_t cond = {"tag", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "drop"}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  ASSERT_STATUS(nbase_pdb_delete_by_filter(pdb, &flt, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 2ULL);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 2ULL);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Reopen verifies persisted post-delete manifest and vectors */
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 2ULL);
  ASSERT_TRUE(nbase_pdb_contains(pdb, 1ULL));
  ASSERT_TRUE(nbase_pdb_contains(pdb, 2ULL));
  ASSERT_TRUE(!nbase_pdb_contains(pdb, 3ULL));
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_upsert_batch_get_batch_and_rerank(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(3U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t init_ids[3] = {1ULL, 2ULL, 3ULL};
  float init_vecs[9] = {
      1.0f, 0.0f, 0.0f,
      0.99f, 0.01f, 0.0f,
      0.8f, 0.6f, 0.0f
  };
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, init_ids, init_vecs, 3U, 3U, 2U), NBASE_OK);

  /* Mixed upsert_batch updates IDs 2 & 3 across partitions and adds new ID 4 */
  uint64_t up_ids[3] = {2ULL, 3ULL, 4ULL};
  float up_vecs[9] = {
      0.98f, 0.02f, 0.0f,
      0.8f, 0.6f, 0.0f,
      0.0f, 1.0f, 0.0f
  };
  ASSERT_STATUS(nbase_pdb_upsert_batch(pdb, up_ids, up_vecs, 3U, 3U, 2U), NBASE_OK);

  nbase_meta_field_t f1 = {"rank_boost", {.type = NBASE_META_DOUBLE, .as = {.f64 = 0.0}}};
  nbase_meta_field_t f3 = {"rank_boost", {.type = NBASE_META_DOUBLE, .as = {.f64 = 2.0}}};
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 1ULL, &f1, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 3ULL, &f3, 1U), NBASE_OK);

  /* get_batch retrieves across partitions + flags missing ID 999 */
  uint64_t get_ids[4] = {1ULL, 999ULL, 2ULL, 4ULL};
  float out_vecs[12];
  bool found[4] = {false, false, false, false};
  ASSERT_STATUS(nbase_pdb_get_batch(pdb, get_ids, 4U, 3U, out_vecs, found), NBASE_OK);
  ASSERT_TRUE(found[0] && !found[1] && found[2] && found[3]);
  ASSERT_NEAR(out_vecs[0], 1.0, 1e-6, 0.0);
  ASSERT_NEAR(out_vecs[3], 0.0, 1e-6, 0.0);
  ASSERT_NEAR(out_vecs[6], 0.98, 1e-6, 0.0);
  ASSERT_NEAR(out_vecs[10], 1.0, 1e-6, 0.0);

  /* Search + MMR diversity rerank + Weighted rerank across partitions */
  float q[3] = {1.0f, 0.0f, 0.0f};
  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;
  nbase_result_t cands[4];
  uint32_t cand_cnt = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, q, 3U, 4U, &sopts, cands, &cand_cnt), NBASE_OK);
  ASSERT_EQ_U64(cand_cnt, 4ULL);

  nbase_result_t mmr_out[2];
  uint32_t mmr_cnt = 0U;
  ASSERT_STATUS(nbase_pdb_rerank_mmr(pdb, cands, cand_cnt, 2U, 0.2f, mmr_out, &mmr_cnt), NBASE_OK);
  ASSERT_EQ_U64(mmr_cnt, 2ULL);
  ASSERT_EQ_U64(mmr_out[0].id, 1ULL);
  ASSERT_TRUE(mmr_out[1].id == 4ULL || mmr_out[1].id == 3ULL);

  nbase_rerank_weight_t w = {"rank_boost", 1.0f};
  nbase_result_t w_out[2];
  uint32_t w_cnt = 0U;
  ASSERT_STATUS(nbase_pdb_rerank_weighted(pdb, cands, cand_cnt, &w, 1U, 2U, w_out, &w_cnt), NBASE_OK);
  ASSERT_EQ_U64(w_cnt, 2ULL);
  ASSERT_EQ_U64(w_out[0].id, 3ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_list_ids_and_search_radius(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(3U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t ids[5] = {50ULL, 10ULL, 30ULL, 20ULL, 40ULL};
  float vecs[15] = {
      1.0f, 0.0f, 0.0f,
      1.02f, 0.0f, 0.0f,
      1.15f, 0.0f, 0.0f,
      3.0f, 0.0f, 0.0f,
      4.0f, 0.0f, 0.0f
  };
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 5U, 3U, 2U), NBASE_OK);

  uint64_t page[2] = {0ULL, 0ULL};
  uint32_t cnt = 0U;
  uint64_t total = 0ULL;
  ASSERT_STATUS(nbase_pdb_list_ids(pdb, 2ULL, 2U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 5ULL);
  ASSERT_EQ_U64(cnt, 2ULL);
  ASSERT_EQ_U64(page[0], 30ULL);
  ASSERT_EQ_U64(page[1], 40ULL);

  float q[3] = {1.0f, 0.0f, 0.0f};
  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;
  nbase_result_t hits[5];
  ASSERT_STATUS(nbase_pdb_search_radius(pdb, q, 3U, 0.2f, 5U, &sopts, hits, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(hits[0].id, 50ULL);
  ASSERT_EQ_U64(hits[1].id, 10ULL);
  ASSERT_EQ_U64(hits[2].id, 30ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_meta_text_batch_and_filtered_relationships(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(3U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  /* Spans 3 partitions across 6 vectors; max_active_partitions=1 exercises LRU eviction. */
  uint64_t ids[6] = {101ULL, 102ULL, 201ULL, 202ULL, 301ULL, 302ULL};
  float vecs[18] = {
      1.0f, 0.00f, 0.0f,
      1.0f, 0.05f, 0.0f,
      1.0f, 0.10f, 0.0f,
      1.0f, 0.12f, 0.0f,
      1.0f, 0.15f, 0.0f,
      1.0f, 0.18f, 0.0f};
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 6U, 3U, 1U), NBASE_OK);

  nbase_meta_field_t f_keep[2] = {
      {"group", {.type = NBASE_META_STRING, .as = {.str = "keep"}}},
      {"rank", {.type = NBASE_META_INT64, .as = {.i64 = 1}}}};
  nbase_meta_field_t f_drop[2] = {
      {"group", {.type = NBASE_META_STRING, .as = {.str = "drop"}}},
      {"rank", {.type = NBASE_META_INT64, .as = {.i64 = 9}}}};

  /* Atomicity check on missing ID across partitions. */
  nbase_meta_batch_item_t bad_items[2] = {
      {101ULL, f_keep, 2U},
      {9999ULL, f_keep, 2U}};
  ASSERT_STATUS(nbase_pdb_set_meta_batch(pdb, bad_items, 2U), NBASE_ERR_NOT_FOUND);
  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 101ULL, "group", &mv, sbuf, sizeof(sbuf)), NBASE_ERR_NOT_FOUND);

  /* Interleaved IDs across partitions, including duplicate overwrite of 101 -> drop -> keep. */
  nbase_meta_batch_item_t set_items[7] = {
      {301ULL, f_keep, 2U},
      {101ULL, f_drop, 2U},
      {201ULL, f_keep, 2U},
      {102ULL, f_drop, 2U},
      {202ULL, f_drop, 2U},
      {302ULL, f_keep, 2U},
      {101ULL, f_keep, 2U}};
  ASSERT_STATUS(nbase_pdb_set_meta_batch(pdb, set_items, 7U), NBASE_OK);

  nbase_meta_field_t f_upd = {"rank", {.type = NBASE_META_INT64, .as = {.i64 = 77}}};
  nbase_meta_batch_item_t upd_items[2] = {
      {101ULL, &f_upd, 1U},
      {301ULL, &f_upd, 1U}};
  ASSERT_STATUS(nbase_pdb_update_meta_batch(pdb, upd_items, 2U), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 101ULL, "group", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "keep") == 0);
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 101ULL, "rank", &mv, NULL, 0U), NBASE_OK);
  ASSERT_EQ_U64((uint64_t)mv.as.i64, 77ULL);

  const char *texts[6] = {
      "alpha shard partition zero",
      "bravo shard zero",
      "alpha shard partition one",
      "delta noise one",
      "alpha shard partition two",
      "foxtrot noise two"};
  ASSERT_STATUS(nbase_pdb_set_text_batch(pdb, ids, texts, 6U), NBASE_OK);

  /* Save/reopen persistence check. */
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  nbase_meta_cond_t cond = {"group", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "keep"}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;
  sopts.search.meta_filter = &flt;

  /* Verify filtered graph extraction connects ONLY keep nodes {101, 201, 301, 302}. */
  nbase_edge_t *edges = NULL;
  uint64_t edge_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_extract_relationships(pdb, 3U, 0.5f, &sopts, &edges, &edge_cnt), NBASE_OK);
  ASSERT_TRUE(edge_cnt > 0ULL && edges != NULL);
  for (uint64_t e = 0ULL; e < edge_cnt; e++) {
    ASSERT_TRUE(edges[e].src_id != 102ULL && edges[e].dst_id != 102ULL);
    ASSERT_TRUE(edges[e].src_id != 202ULL && edges[e].dst_id != 202ULL);
  }
  nbase_free_edges(edges);

  nbase_scored_id_t thits[6];
  uint32_t tcnt = 0U;
  ASSERT_STATUS(nbase_pdb_search_text(pdb, "alpha shard", 6U, &sopts, thits, &tcnt), NBASE_OK);
  ASSERT_EQ_U64(tcnt, 3ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_count_filtered_and_unfiltered(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(3U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_count(pdb, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 0ULL);

  uint64_t ids[6] = {1ULL, 2ULL, 3ULL, 4ULL, 5ULL, 6ULL};
  float vecs[18];
  test_fill_vectors(vecs, 6U, 3U, 888ULL);
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 6U, 3U, 1U), NBASE_OK);

  nbase_meta_field_t f_keep = {"tier", {.type = NBASE_META_INT64, .as = {.i64 = 1}}};
  nbase_meta_field_t f_skip = {"tier", {.type = NBASE_META_INT64, .as = {.i64 = 2}}};
  nbase_meta_batch_item_t items[6] = {
      {1ULL, &f_keep, 1U}, {2ULL, &f_skip, 1U},
      {3ULL, &f_keep, 1U}, {4ULL, &f_skip, 1U},
      {5ULL, &f_keep, 1U}, {6ULL, &f_skip, 1U}};
  ASSERT_STATUS(nbase_pdb_set_meta_batch(pdb, items, 6U), NBASE_OK);

  /* O(1) unfiltered count does not trigger partition reload (cache_misses unchanged). */
  nbase_pdb_stats_t s0, s1;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &s0), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_count(pdb, NULL, &cnt), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &s1), NBASE_OK);
  ASSERT_EQ_U64(cnt, 6ULL);
  ASSERT_EQ_U64(s1.cache_misses, s0.cache_misses);

  nbase_meta_cond_t cond = {"tier", NBASE_OP_EQ, {.type = NBASE_META_INT64, .as = {.i64 = 1}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  ASSERT_STATUS(nbase_pdb_count(pdb, &flt, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_batch_delete_meta_text_and_search_text_hybrid_batch(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 3U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 3U;
  cfg.max_active_partitions = 2U;
  cfg.enable_hnsw = false;
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t ids[6] = {10ULL, 20ULL, 30ULL, 40ULL, 50ULL, 60ULL};
  float vecs[18] = {
      1.0f, 0.0f, 0.0f,
      0.9f, 0.1f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.9f, 0.1f,
      0.0f, 0.0f, 1.0f,
      0.1f, 0.0f, 0.9f};
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 6U, dim, 2U), NBASE_OK);

  nbase_meta_field_t fa = {"grp", {.type = NBASE_META_STRING, .as = {.str = "a"}}};
  nbase_meta_field_t fb = {"grp", {.type = NBASE_META_STRING, .as = {.str = "b"}}};
  nbase_meta_batch_item_t mitems[6] = {
      {10ULL, &fa, 1U}, {20ULL, &fb, 1U}, {30ULL, &fa, 1U},
      {40ULL, &fb, 1U}, {50ULL, &fa, 1U}, {60ULL, &fb, 1U}};
  ASSERT_STATUS(nbase_pdb_set_meta_batch(pdb, mitems, 6U), NBASE_OK);

  const char *texts[6] = {
      "simd hnsw kernel",
      "simd quantization sq8",
      "distributed raft storage",
      "raft wal durability",
      "hybrid bm25 rrf fusion",
      "bm25 sparse ranking"};
  ASSERT_STATUS(nbase_pdb_set_text_batch(pdb, ids, texts, 6U), NBASE_OK);

  const char *tqs[3] = {"simd kernel", "raft durability", "bm25 fusion"};
  nbase_pdb_search_opts_t popts = nbase_pdb_search_opts_default();
  popts.search_all_partitions = true;
  popts.search.num_threads = 2U;

  nbase_scored_id_t tb_res[6];
  uint32_t tb_cnts[3] = {0U, 0U, 0U};
  ASSERT_STATUS(nbase_pdb_search_text_batch(pdb, NULL, 0U, 2U, &popts, NULL, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_search_text_batch(pdb, tqs, 3U, 2U, &popts, tb_res, tb_cnts), NBASE_OK);
  for (uint32_t q = 0U; q < 3U; q++) {
    nbase_scored_id_t single[2];
    uint32_t sc = 0U;
    ASSERT_STATUS(nbase_pdb_search_text(pdb, tqs[q], 2U, &popts, single, &sc), NBASE_OK);
    ASSERT_EQ_U64(tb_cnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      ASSERT_EQ_U64(tb_res[(size_t)q * 2U + j].id, single[j].id);
      ASSERT_NEAR(tb_res[(size_t)q * 2U + j].score, single[j].score, 1e-6, 1e-6);
    }
  }

  float hq_vecs[9] = {
      1.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f,
      0.0f, 0.0f, 1.0f};
  nbase_scored_id_t hb_res[6];
  uint32_t hb_cnts[3] = {0U, 0U, 0U};
  ASSERT_STATUS(
      nbase_pdb_search_hybrid_batch(pdb, NULL, 0U, NULL, 0U, 2U, 0.5f, 60.0f, &popts, NULL, NULL),
      NBASE_OK);
  ASSERT_STATUS(
      nbase_pdb_search_hybrid_batch(pdb, hq_vecs, dim, tqs, 3U, 2U, 0.5f, 60.0f, &popts, hb_res, hb_cnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < 3U; q++) {
    nbase_scored_id_t single[2];
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search_hybrid(pdb, hq_vecs + (size_t)q * dim, dim, tqs[q], 2U, 0.5f, 60.0f, &popts, single, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(hb_cnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      ASSERT_EQ_U64(hb_res[(size_t)q * 2U + j].id, single[j].id);
      ASSERT_NEAR(hb_res[(size_t)q * 2U + j].score, single[j].score, 1e-6, 1e-6);
    }
  }
  ASSERT_STATUS(
      nbase_pdb_search_hybrid_batch(pdb, hq_vecs, dim + 1U, tqs, 3U, 2U, 0.5f, 60.0f, &popts, hb_res, hb_cnts),
      NBASE_ERR_DIM_MISMATCH);

  /* Batch delete meta & batch delete text across evicted/active partitions */
  uint64_t del_mids[3] = {10ULL, 999ULL, 50ULL};
  uint32_t del_m = 0U;
  ASSERT_STATUS(nbase_pdb_delete_meta_batch(pdb, del_mids, 3U, &del_m), NBASE_OK);
  ASSERT_EQ_U64(del_m, 2ULL);

  nbase_meta_cond_t ca = {"grp", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "a"}}};
  nbase_meta_filter_t fa_flt = {&ca, 1U};
  uint64_t grp_a_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_count(pdb, &fa_flt, &grp_a_cnt), NBASE_OK);
  ASSERT_EQ_U64(grp_a_cnt, 1ULL); /* only id 30 remains in grp=a */

  uint64_t del_tids[3] = {20ULL, 60ULL, 999ULL};
  uint32_t del_t = 0U;
  ASSERT_STATUS(nbase_pdb_delete_text_batch(pdb, del_tids, 3U, &del_t), NBASE_OK);
  ASSERT_EQ_U64(del_t, 2ULL);

  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  size_t len20 = 0U;
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 20ULL, NULL, 0U, &len20), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 10ULL, NULL, 0U, &len20), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_count(pdb, &fa_flt, &grp_a_cnt), NBASE_OK);
  ASSERT_EQ_U64(grp_a_cnt, 1ULL);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct pdb_text_batch_worker_ctx {
  nbase_pdb_t *pdb;
} pdb_text_batch_worker_ctx_t;

static void *pdb_text_batch_reader_worker(void *raw) {
  pdb_text_batch_worker_ctx_t *ctx = (pdb_text_batch_worker_ctx_t *)raw;
  static const uint64_t qids[8] = {50ULL, 20ULL, 10ULL, 999ULL, 50ULL, 40ULL, 30ULL, 60ULL};
  for (uint32_t it = 0U; it < 60U; it++) {
    char *texts[8] = {NULL};
    bool found[8] = {false};
    if (nbase_pdb_get_text_batch(ctx->pdb, qids, 8U, texts, found) != NBASE_OK) {
      return (void *)(uintptr_t)1U;
    }
    bool ok = !found[0] && texts[0] == NULL &&
              found[1] && texts[1] != NULL && strcmp(texts[1], "part text twenty") == 0 &&
              found[2] && texts[2] != NULL && strcmp(texts[2], "part text ten") == 0 &&
              !found[3] && texts[3] == NULL &&
              !found[4] && texts[4] == NULL &&
              found[5] && texts[5] != NULL && strcmp(texts[5], "part text forty") == 0 &&
              !found[6] && texts[6] == NULL &&
              found[7] && texts[7] != NULL && strcmp(texts[7], "part text sixty") == 0;
    nbase_free_texts(texts, 8U);
    if (!ok) {
      return (void *)(uintptr_t)1U;
    }
  }
  return NULL;
}

static void test_pdb_get_text_batch_multi_partition_and_eviction(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.seed = 4317ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[6 * 4];
  test_fill_vectors(vecs, 6U, 4U, 917ULL);
  uint64_t ids[6] = {10ULL, 20ULL, 30ULL, 40ULL, 50ULL, 60ULL};
  ASSERT_STATUS(nbase_pdb_add_batch(pdb, ids, vecs, 6U, 4U, 2U), NBASE_OK);

  uint64_t tids[4] = {10ULL, 20ULL, 40ULL, 60ULL};
  const char *tvals[4] = {
      "part text ten",
      "part text twenty",
      "part text forty",
      "part text sixty"};
  ASSERT_STATUS(nbase_pdb_set_text_batch(pdb, tids, tvals, 4U), NBASE_OK);

  char *bad_texts[2] = {NULL, NULL};
  bool bad_found[2] = {false, false};
  ASSERT_STATUS(nbase_pdb_get_text_batch(NULL, tids, 2U, bad_texts, bad_found), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_pdb_get_text_batch(pdb, NULL, 2U, bad_texts, bad_found), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_pdb_get_text_batch(pdb, tids, 2U, NULL, bad_found), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_pdb_get_text_batch(pdb, tids, 2U, bad_texts, NULL), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(nbase_pdb_get_text_batch(pdb, NULL, 0U, NULL, NULL), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  uint64_t qids[8] = {50ULL, 20ULL, 10ULL, 999ULL, 50ULL, 40ULL, 30ULL, 60ULL};
  char *out_texts[8] = {NULL};
  bool out_found[8] = {false};
  ASSERT_STATUS(nbase_pdb_get_text_batch(pdb, qids, 8U, out_texts, out_found), NBASE_OK);
  ASSERT_TRUE(!out_found[0] && out_texts[0] == NULL);
  ASSERT_TRUE(out_found[1] && out_texts[1] != NULL && strcmp(out_texts[1], "part text twenty") == 0);
  ASSERT_TRUE(out_found[2] && out_texts[2] != NULL && strcmp(out_texts[2], "part text ten") == 0);
  ASSERT_TRUE(!out_found[3] && out_texts[3] == NULL);
  ASSERT_TRUE(!out_found[4] && out_texts[4] == NULL);
  ASSERT_TRUE(out_found[5] && out_texts[5] != NULL && strcmp(out_texts[5], "part text forty") == 0);
  ASSERT_TRUE(!out_found[6] && out_texts[6] == NULL);
  ASSERT_TRUE(out_found[7] && out_texts[7] != NULL && strcmp(out_texts[7], "part text sixty") == 0);
  nbase_free_texts(out_texts, 8U);

  pdb_text_batch_worker_ctx_t ctx = {pdb};
  pthread_t th[4];
  for (uint32_t t = 0U; t < 4U; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_text_batch_reader_worker, &ctx) == 0);
  }
  for (uint32_t t = 0U; t < 4U; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct pdb_similar_batch_ctx {
  nbase_pdb_t *pdb;
  const uint64_t *ids;
  uint32_t qcnt;
  uint32_t k;
  uint32_t num_threads;
} pdb_similar_batch_ctx_t;

static void *pdb_find_similar_batch_worker(void *arg) {
  const pdb_similar_batch_ctx_t *ctx = (const pdb_similar_batch_ctx_t *)arg;
  nbase_pdb_search_opts_t opts = nbase_pdb_search_opts_default();
  opts.search_all_partitions = true;
  opts.search.num_threads = ctx->num_threads;
  nbase_result_t res[16];
  uint32_t cnts[4] = {0U, 0U, 0U, 0U};
  for (int it = 0; it < 4; it++) {
    if (nbase_pdb_find_similar_batch(ctx->pdb, ctx->ids, ctx->qcnt, ctx->k, &opts, res, cnts) !=
        NBASE_OK) {
      return (void *)1;
    }
    for (uint32_t q = 0U; q < ctx->qcnt; q++) {
      if (cnts[q] != ctx->k) {
        return (void *)1;
      }
      for (uint32_t j = 0U; j < cnts[q]; j++) {
        if (res[(size_t)q * (size_t)ctx->k + (size_t)j].id == ctx->ids[q]) {
          return (void *)1;
        }
      }
    }
  }
  return NULL;
}

static void test_pdb_find_similar_batch_multi_partition_and_tsan(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 8U;
  const uint32_t nvecs = 18U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 6U;
  cfg.max_active_partitions = 2U;
  cfg.seed = 4321ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[18U * 8U];
  test_fill_vectors(vecs, nvecs, dim, 5150ULL);
  for (uint32_t i = 0U; i < nvecs; i++) {
    uint64_t id = (uint64_t)i * 10ULL;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * (size_t)dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"even", {.type = NBASE_META_BOOL, .as = {.b = ((i % 2U) == 0U)}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
  }

  nbase_pdb_stats_t pst;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &pst), NBASE_OK);
  ASSERT_TRUE(pst.total_partitions >= 3ULL);
  ASSERT_TRUE(pst.eviction_count >= 1ULL);

  const uint64_t qids[4] = {0ULL, 70ULL, 130ULL, 160ULL};
  const uint32_t qcnt = 4U;
  const uint32_t k = 4U;
  nbase_result_t batch_res[4U * 4U];
  nbase_result_t single_res[4U];
  uint32_t bcnts[4] = {0};

  const uint64_t bad_qids[2] = {0ULL, 99999ULL};
  ASSERT_STATUS(nbase_pdb_find_similar_batch(pdb, bad_qids, 2U, k, NULL, batch_res, bcnts), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_pdb_find_similar_batch(pdb, NULL, 0U, k, NULL, NULL, NULL), NBASE_OK);
  uint32_t zcnt[2] = {7U, 7U};
  ASSERT_STATUS(nbase_pdb_find_similar_batch(pdb, qids, 2U, 0U, NULL, NULL, zcnt), NBASE_OK);
  ASSERT_EQ_U64(zcnt[0], 0ULL);
  ASSERT_EQ_U64(zcnt[1], 0ULL);
  ASSERT_STATUS(
      nbase_pdb_find_similar_batch(pdb, qids, 2U, 0U, NULL, NULL, NULL), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_batch(pdb, qids, 2U, k, NULL, NULL, bcnts), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_batch(pdb, bad_qids, 2U, 0U, NULL, NULL, zcnt), NBASE_ERR_NOT_FOUND);

  /* Filtered + metric override across resident and evicted partitions */
  nbase_meta_cond_t cond = {"even", NBASE_OP_EQ, {.type = NBASE_META_BOOL, .as = {.b = true}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  nbase_pdb_search_opts_t popts = nbase_pdb_search_opts_default();
  popts.search_all_partitions = true;
  popts.search.meta_filter = &flt;
  popts.search.metric = NBASE_METRIC_COSINE;
  popts.search.use_metric_override = true;
  popts.search.num_threads = 4U;

  ASSERT_STATUS(nbase_pdb_find_similar_batch(pdb, qids, qcnt, k, &popts, batch_res, bcnts), NBASE_OK);
  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t scnt = 0U;
    ASSERT_STATUS(nbase_pdb_find_similar(pdb, qids[q], k, &popts, single_res, &scnt), NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], scnt);
    for (uint32_t j = 0U; j < scnt; j++) {
      size_t idx = (size_t)q * (size_t)k + (size_t)j;
      ASSERT_TRUE(batch_res[idx].id != qids[q]);
      ASSERT_EQ_U64(batch_res[idx].id, single_res[j].id);
      ASSERT_NEAR(batch_res[idx].distance, single_res[j].distance, 1e-6, 1e-6);
      ASSERT_EQ_U64((batch_res[idx].id / 10ULL) % 2ULL, 0ULL);
    }
  }

  /* TSan concurrent multi-partition find_similar_batch reads */
  pdb_similar_batch_ctx_t wctx = {pdb, qids, qcnt, 4U, 2U};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_find_similar_batch_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct pdb_radius_batch_ctx {
  nbase_pdb_t *pdb;
  const float *queries;
  uint32_t qcnt;
  uint32_t dim;
  float max_distance;
  uint32_t max_results;
} pdb_radius_batch_ctx_t;

static void *pdb_search_radius_batch_worker(void *raw) {
  const pdb_radius_batch_ctx_t *ctx = (const pdb_radius_batch_ctx_t *)raw;
  nbase_pdb_search_opts_t opts = nbase_pdb_search_opts_default();
  opts.search_all_partitions = true;
  opts.search.mode = NBASE_SEARCH_EXACT;
  nbase_result_t res[18];
  uint32_t cnts[3] = {0};
  for (int it = 0; it < 4; it++) {
    if (nbase_pdb_search_radius_batch(
            ctx->pdb,
            ctx->queries,
            ctx->qcnt,
            ctx->dim,
            ctx->max_distance,
            ctx->max_results,
            &opts,
            res,
            cnts) != NBASE_OK) {
      return (void *)1;
    }
    for (uint32_t q = 0U; q < ctx->qcnt; q++) {
      for (uint32_t j = 0U; j < cnts[q]; j++) {
        if (res[(size_t)q * (size_t)ctx->max_results + (size_t)j].distance > ctx->max_distance) {
          return (void *)1;
        }
      }
    }
  }
  return NULL;
}

static void test_pdb_search_radius_batch_multi_partition_and_tsan(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 8U;
  const uint32_t nvecs = 18U;
  const uint32_t qcnt = 3U;
  const uint32_t max_res = 6U;

  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 6U;
  cfg.max_active_partitions = 2U;
  cfg.seed = 2125ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[18U * 8U];
  test_fill_vectors(vecs, nvecs, dim, 5250ULL);
  for (uint32_t i = 0U; i < nvecs; i++) {
    uint64_t id = (uint64_t)i * 10ULL;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * (size_t)dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"even", {.type = NBASE_META_BOOL, .as = {.b = ((i % 2U) == 0U)}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
  }

  float queries[3U * 8U];
  memcpy(queries, vecs, (size_t)dim * sizeof(float));
  memcpy(queries + (size_t)dim, vecs + (size_t)12U * (size_t)dim, (size_t)dim * sizeof(float));
  for (uint32_t d = 0U; d < dim; d++) {
    queries[2U * dim + d] = 0.0f;
  }

  nbase_result_t bres[3U * 6U];
  nbase_result_t sres[6U];
  uint32_t bcnts[3] = {0};

  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, NULL, 0U, dim, 1.0f, max_res, NULL, NULL, NULL),
      NBASE_OK);
  uint32_t zc[2] = {4U, 4U};
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, 1.0f, 0U, NULL, NULL, zc),
      NBASE_OK);
  ASSERT_EQ_U64(zc[0], 0ULL);
  ASSERT_EQ_U64(zc[1], 0ULL);
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim + 1U, 1.0f, max_res, NULL, bres, bcnts),
      NBASE_ERR_DIM_MISMATCH);
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, NAN, max_res, NULL, bres, bcnts),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, INFINITY, max_res, NULL, bres, bcnts),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, 1.0f, 0U, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, 1.0f, max_res, NULL, NULL, bcnts),
      NBASE_ERR_INVALID_ARG);
  queries[dim] = NAN;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, 1.0f, max_res, NULL, bres, bcnts),
      NBASE_ERR_INVALID_VECTOR);
  queries[dim] = -INFINITY;
  zc[0] = 3U;
  zc[1] = 4U;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, 1.0f, 0U, NULL, NULL, zc),
      NBASE_ERR_INVALID_VECTOR);
  ASSERT_EQ_U64(zc[0], 0ULL);
  ASSERT_EQ_U64(zc[1], 0ULL);
  memcpy(queries + (size_t)dim, vecs + (size_t)12U * (size_t)dim, (size_t)dim * sizeof(float));
  bcnts[0] = 9U;
  bcnts[1] = 8U;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, 2U, dim, -1.0f, max_res, NULL, bres, bcnts),
      NBASE_OK);
  ASSERT_EQ_U64(bcnts[0], 0ULL);
  ASSERT_EQ_U64(bcnts[1], 0ULL);

  nbase_meta_cond_t cond = {"even", NBASE_OP_EQ, {.type = NBASE_META_BOOL, .as = {.b = true}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  nbase_pdb_search_opts_t popts = nbase_pdb_search_opts_default();
  popts.search_all_partitions = true;
  popts.search.mode = NBASE_SEARCH_EXACT;
  popts.search.meta_filter = &flt;
  popts.search.metric = NBASE_METRIC_COSINE;
  popts.search.use_metric_override = true;

  const float max_dist = 0.65f;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, qcnt, dim, max_dist, max_res, &popts, bres, bcnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search_radius(
            pdb, queries + (size_t)q * (size_t)dim, dim, max_dist, max_res, &popts, sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * (size_t)max_res + (size_t)j;
      ASSERT_EQ_U64(bres[idx].id, sres[j].id);
      ASSERT_NEAR(bres[idx].distance, sres[j].distance, 1e-6, 1e-6);
      ASSERT_EQ_U64((bres[idx].id / 10ULL) % 2ULL, 0ULL);
      ASSERT_TRUE(bres[idx].distance <= max_dist);
    }
  }
  ASSERT_EQ_U64(bcnts[2], 0ULL);

  pdb_radius_batch_ctx_t wctx = {pdb, queries, qcnt, dim, 2.0f, max_res};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_search_radius_batch_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
  const nbase_meta_filter_t *filter;
} pdb_query_meta_tsan_ctx_t;

static void *pdb_query_meta_worker(void *arg) {
  pdb_query_meta_tsan_ctx_t *ctx = (pdb_query_meta_tsan_ctx_t *)arg;
  uint64_t ids[3];
  for (int it = 0; it < 15; it++) {
    uint32_t cnt = 0U;
    uint64_t total = 0ULL;
    if (nbase_pdb_query_meta_ex(ctx->pdb, ctx->filter, 2ULL, 3U, ids, &cnt, &total) != NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (total != 7ULL || cnt != 3U || ids[0] != 30ULL || ids[2] != 60ULL) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_query_meta_pagination_multi_partition_and_tsan(void) {
  const char *dir = "/tmp/nbase_test_pdb_query_meta_page";
  test_rm_rf(dir);

  const uint32_t dim = 4U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 4U;
  cfg.max_active_partitions = 2U;
  cfg.enable_hnsw = false;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const uint64_t ids[10] = {90ULL, 10ULL, 50ULL, 20ULL, 80ULL, 30ULL, 70ULL, 40ULL, 100ULL, 60ULL};
  float v[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  for (uint32_t i = 0U; i < 10U; i++) {
    v[0] = (float)(i + 1U);
    ASSERT_STATUS(nbase_pdb_add(pdb, ids[i], v, dim), NBASE_OK);
    const char *grp = (ids[i] == 50ULL || ids[i] == 80ULL || ids[i] == 100ULL) ? "beta" : "alpha";
    nbase_meta_field_t f;
    f.key = "group";
    f.value.type = NBASE_META_STRING;
    f.value.as.str = grp;
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, ids[i], &f, 1U), NBASE_OK);
  }

  nbase_meta_cond_t cond;
  cond.key = "group";
  cond.op = NBASE_OP_EQ;
  cond.value.type = NBASE_META_STRING;
  cond.value.as.str = "alpha";
  nbase_meta_filter_t flt = {&cond, 1U};

  uint32_t cnt = 99U;
  uint64_t total = 99ULL;
  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 0ULL, 0U, NULL, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(cnt, 0ULL);
  ASSERT_EQ_U64(total, 7ULL);

  uint64_t page[3];
  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 0ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 7ULL);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(page[0], 10ULL);
  ASSERT_EQ_U64(page[1], 20ULL);
  ASSERT_EQ_U64(page[2], 30ULL);

  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 3ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 7ULL);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(page[0], 40ULL);
  ASSERT_EQ_U64(page[1], 60ULL);
  ASSERT_EQ_U64(page[2], 70ULL);

  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 6ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 7ULL);
  ASSERT_EQ_U64(cnt, 1ULL);
  ASSERT_EQ_U64(page[0], 90ULL);

  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 7ULL, 3U, page, &cnt, &total), NBASE_OK);
  ASSERT_EQ_U64(total, 7ULL);
  ASSERT_EQ_U64(cnt, 0ULL);

  /* Fast-path with out_total == NULL */
  ASSERT_STATUS(nbase_pdb_query_meta_ex(pdb, &flt, 2ULL, 3U, page, &cnt, NULL), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(page[0], 30ULL);
  ASSERT_EQ_U64(page[1], 40ULL);
  ASSERT_EQ_U64(page[2], 60ULL);

  pdb_query_meta_tsan_ctx_t wctx = {pdb, &flt};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_query_meta_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
} pdb_batch_ex_tsan_ctx_t;

static void *pdb_batch_ex_reader(void *arg) {
  pdb_batch_ex_tsan_ctx_t *ctx = (pdb_batch_ex_tsan_ctx_t *)arg;
  const float q[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  nbase_pdb_search_opts_t opts = nbase_pdb_search_opts_default();
  opts.search_all_partitions = true;
  nbase_result_t res[4];
  for (int it = 0; it < 20; it++) {
    uint32_t cnt = 0U;
    if (nbase_pdb_search(ctx->pdb, q, 4U, 4U, &opts, res, &cnt) != NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
  }
  return NULL;
}

static void test_pdb_add_upsert_batch_ex_and_tsan(void) {
  const char *dir = "/tmp/nbase_test_pdb_batch_ex";
  test_rm_rf(dir);

  const uint32_t dim = 4U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 3U;
  cfg.max_active_partitions = 2U;
  cfg.enable_hnsw = false;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const uint64_t ids1[5] = {1ULL, 2ULL, 3ULL, 4ULL, 5ULL};
  float vecs1[5U * 4U];
  for (uint32_t i = 0U; i < 5U; i++) {
    vecs1[i * 4U + 0U] = (float)(i + 1U);
    vecs1[i * 4U + 1U] = 0.0f;
    vecs1[i * 4U + 2U] = 0.0f;
    vecs1[i * 4U + 3U] = 0.0f;
  }

  uint32_t added = 99U;
  ASSERT_STATUS(nbase_pdb_add_batch_ex(pdb, ids1, vecs1, 0U, dim, 2U, &added), NBASE_OK);
  ASSERT_EQ_U64(added, 0ULL);

  ASSERT_STATUS(nbase_pdb_add_batch_ex(pdb, ids1, vecs1, 5U, dim, 2U, &added), NBASE_OK);
  ASSERT_EQ_U64(added, 5ULL);

  /* Duplicate ID preflight fails cleanly with out_added == 0 */
  const uint64_t dup_ids[2] = {10ULL, 3ULL};
  float dup_vecs[8] = {1.0f};
  added = 99U;
  ASSERT_STATUS(
      nbase_pdb_add_batch_ex(pdb, dup_ids, dup_vecs, 2U, dim, 2U, &added),
      NBASE_ERR_ALREADY_EXISTS);
  ASSERT_EQ_U64(added, 0ULL);
  ASSERT_TRUE(!nbase_pdb_contains(pdb, 10ULL));

  /* Mixed existing (across partitions) + new IDs via upsert_batch_ex */
  const uint64_t uids[4] = {1ULL, 4ULL, 6ULL, 7ULL};
  float uvecs[4U * 4U] = {
      10.0f, 0.0f, 0.0f, 0.0f,
      40.0f, 0.0f, 0.0f, 0.0f,
      60.0f, 0.0f, 0.0f, 0.0f,
      70.0f, 0.0f, 0.0f, 0.0f};
  uint32_t applied = 99U;
  ASSERT_STATUS(nbase_pdb_upsert_batch_ex(pdb, uids, uvecs, 4U, dim, 2U, &applied), NBASE_OK);
  ASSERT_EQ_U64(applied, 4ULL);

  /* Invalid vector preflight sets out_applied == 0 */
  float bad_vec[4] = {NAN, 0.0f, 0.0f, 0.0f};
  const uint64_t bad_id = 99ULL;
  applied = 99U;
  ASSERT_STATUS(
      nbase_pdb_upsert_batch_ex(pdb, &bad_id, bad_vec, 1U, dim, 1U, &applied),
      NBASE_ERR_INVALID_VECTOR);
  ASSERT_EQ_U64(applied, 0ULL);

  /* Save, reopen, and verify persisted values */
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float got_v[4] = {0.0f};
  ASSERT_STATUS(nbase_pdb_get(pdb, 4ULL, got_v, dim), NBASE_OK);
  ASSERT_TRUE(fabsf(got_v[0] - 40.0f) < 1e-6f);
  ASSERT_STATUS(nbase_pdb_get(pdb, 7ULL, got_v, dim), NBASE_OK);
  ASSERT_TRUE(fabsf(got_v[0] - 70.0f) < 1e-6f);

  /* Concurrent TSan test: readers + upsert_batch_ex */
  pdb_batch_ex_tsan_ctx_t rctx = {pdb};
  pthread_t th[2];
  for (int t = 0; t < 2; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_batch_ex_reader, &rctx) == 0);
  }
  for (uint32_t step = 0U; step < 8U; step++) {
    uint64_t step_ids[2] = {2ULL, 8ULL + step};
    float step_vecs[8] = {(float)(step + 1U), 1.0f, 0.0f, 0.0f, (float)(step + 2U), 0.0f, 1.0f, 0.0f};
    uint32_t step_app = 0U;
    ASSERT_STATUS(
        nbase_pdb_upsert_batch_ex(pdb, step_ids, step_vecs, 2U, dim, 2U, &step_app), NBASE_OK);
    ASSERT_EQ_U64(step_app, 2ULL);
  }
  for (int t = 0; t < 2; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
} pdb_contains_batch_tsan_ctx_t;

static void *pdb_contains_batch_worker(void *arg) {
  pdb_contains_batch_tsan_ctx_t *ctx = (pdb_contains_batch_tsan_ctx_t *)arg;
  const uint64_t qids[4] = {1ULL, 99ULL, 5ULL, 77ULL};
  bool found[4] = {false};
  for (int it = 0; it < 25; it++) {
    uint32_t ex_cnt = 0U;
    if (nbase_pdb_contains_batch(ctx->pdb, qids, 4U, found, &ex_cnt) != NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (ex_cnt != 2U || !found[0] || found[1] || !found[2] || found[3]) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_contains_batch_and_tsan(void) {
  const char *dir = "/tmp/nbase_test_pdb_contains_batch";
  test_rm_rf(dir);

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const float v[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  for (uint64_t id = 1ULL; id <= 6ULL; id++) {
    ASSERT_STATUS(nbase_pdb_add(pdb, id, v, 4U), NBASE_OK);
  }
  ASSERT_STATUS(nbase_pdb_delete(pdb, 3ULL), NBASE_OK);

  uint32_t ex_cnt = 99U;
  ASSERT_STATUS(nbase_pdb_contains_batch(pdb, NULL, 0U, NULL, &ex_cnt), NBASE_OK);
  ASSERT_EQ_U64(ex_cnt, 0ULL);
  ASSERT_STATUS(nbase_pdb_contains_batch(pdb, NULL, 1U, NULL, &ex_cnt), NBASE_ERR_INVALID_ARG);

  /* Query across evicted and loaded partitions without loading partitions */
  const uint64_t qids[5] = {1ULL, 3ULL, 5ULL, 6ULL, 999ULL};
  bool found[5] = {false};
  ASSERT_STATUS(nbase_pdb_contains_batch(pdb, qids, 5U, found, &ex_cnt), NBASE_OK);
  ASSERT_EQ_U64(ex_cnt, 3ULL);
  ASSERT_TRUE(found[0]);
  ASSERT_TRUE(!found[1]);
  ASSERT_TRUE(found[2]);
  ASSERT_TRUE(found[3]);
  ASSERT_TRUE(!found[4]);

  pdb_contains_batch_tsan_ctx_t wctx = {pdb};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_contains_batch_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
} pdb_sim_rad_tsan_ctx_t;

static void *pdb_sim_rad_worker(void *arg) {
  pdb_sim_rad_tsan_ctx_t *ctx = (pdb_sim_rad_tsan_ctx_t *)arg;
  nbase_result_t res[4];
  for (int it = 0; it < 15; it++) {
    uint32_t cnt = 0U;
    if (nbase_pdb_find_similar_radius(ctx->pdb, 1ULL, 0.35f, 4U, NULL, res, &cnt) != NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (cnt != 2U || res[0].id != 2ULL || res[1].id != 3ULL) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_find_similar_radius_multi_partition_and_tsan(void) {
  const char *dir = "/tmp/nbase_test_pdb_sim_radius";
  test_rm_rf(dir);

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const float v1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  const float v2[4] = {0.1f, 0.0f, 0.0f, 0.0f};
  const float v3[4] = {0.3f, 0.0f, 0.0f, 0.0f};
  const float v4[4] = {3.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_pdb_add(pdb, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 4ULL, v4, 4U), NBASE_OK);

  nbase_result_t res[4];
  uint32_t cnt = 99U;
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius(pdb, 999ULL, 1.0f, 4U, NULL, res, &cnt), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius(pdb, 1ULL, NAN, 4U, NULL, res, &cnt), NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius(pdb, 1ULL, 0.5f, 0U, NULL, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 0ULL);

  ASSERT_STATUS(
      nbase_pdb_find_similar_radius(pdb, 1ULL, 0.35f, 4U, NULL, res, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 2ULL);
  ASSERT_EQ_U64(res[0].id, 2ULL);
  ASSERT_EQ_U64(res[1].id, 3ULL);

  pdb_sim_rad_tsan_ctx_t wctx = {pdb};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_sim_rad_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
} pdb_sim_rad_batch_tsan_ctx_t;

static void *pdb_sim_rad_batch_worker(void *arg) {
  pdb_sim_rad_batch_tsan_ctx_t *ctx = (pdb_sim_rad_batch_tsan_ctx_t *)arg;
  const uint64_t qids[2] = {1ULL, 4ULL};
  nbase_result_t res[8];
  uint32_t cnts[2];
  for (int it = 0; it < 15; it++) {
    if (nbase_pdb_find_similar_radius_batch(ctx->pdb, qids, 2U, 0.35f, 4U, NULL, res, cnts) !=
        NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (cnts[0] != 2U || res[0].id != 2ULL || res[1].id != 3ULL || cnts[1] != 0U) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_find_similar_radius_batch_multi_partition_and_tsan(void) {
  const char *dir = "/tmp/nbase_test_pdb_sim_rad_batch";
  test_rm_rf(dir);

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.enable_hnsw = false;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const float v1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  const float v2[4] = {0.1f, 0.0f, 0.0f, 0.0f};
  const float v3[4] = {0.3f, 0.0f, 0.0f, 0.0f};
  const float v4[4] = {3.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_pdb_add(pdb, 1ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 2ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 4ULL, v4, 4U), NBASE_OK);

  const uint64_t qids[2] = {1ULL, 4ULL};
  const uint64_t bad_ids[2] = {1ULL, 999ULL};
  nbase_result_t res[8];
  uint32_t cnts[2] = {0};

  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, NULL, 0U, 0.5f, 4U, NULL, NULL, NULL), NBASE_OK);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, 0.5f, 0U, NULL, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, 0.5f, 4U, NULL, NULL, cnts),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, bad_ids, 2U, 0.5f, 4U, NULL, res, cnts),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, bad_ids, 2U, 0.5f, 0U, NULL, NULL, cnts),
      NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, NAN, 4U, NULL, res, cnts),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, INFINITY, 4U, NULL, res, cnts),
      NBASE_ERR_INVALID_ARG);
  cnts[0] = 7U;
  cnts[1] = 8U;
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, 0.5f, 0U, NULL, NULL, cnts), NBASE_OK);
  ASSERT_EQ_U64(cnts[0], 0ULL);
  ASSERT_EQ_U64(cnts[1], 0ULL);
  cnts[0] = 5U;
  cnts[1] = 6U;
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, -1.0f, 4U, NULL, res, cnts), NBASE_OK);
  ASSERT_EQ_U64(cnts[0], 0ULL);
  ASSERT_EQ_U64(cnts[1], 0ULL);

  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(pdb, qids, 2U, 0.35f, 4U, NULL, res, cnts), NBASE_OK);
  ASSERT_EQ_U64(cnts[0], 2ULL);
  ASSERT_EQ_U64(res[0].id, 2ULL);
  ASSERT_EQ_U64(res[1].id, 3ULL);
  ASSERT_EQ_U64(cnts[1], 0ULL);

  pdb_sim_rad_batch_tsan_ctx_t wctx = {pdb};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_sim_rad_batch_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_io_errors_corrupt_partition_and_recovery(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 1U;
  cfg.seed = 6161ULL;

  /* 1. Eviction & save I/O error preservation + recovery. */
  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  float v4[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  float v1_upd[4] = {2.0f, 0.0f, 0.0f, 0.0f};
  float v2_upd[4] = {0.0f, 2.0f, 0.0f, 0.0f};

  ASSERT_STATUS(nbase_pdb_add(pdb, 1ULL, v1, 4U), NBASE_OK);

  /* Obstruct p_0 directory creation with a regular file so pdb_save_part fails with NBASE_ERR_IO. */
  char p0_dir[256];
  snprintf(p0_dir, sizeof(p0_dir), "%s/p_0", dir);
  test_rm_rf(p0_dir);
  FILE *blocker = fopen(p0_dir, "wb");
  ASSERT_TRUE(blocker != NULL);
  ASSERT_TRUE(fputc('x', blocker) != EOF);
  fclose(blocker);

  /* Adding {2, 3, 4}: id=2 fills part_000000, then rollover to part_000001 fails on eviction save. */
  const uint64_t add_ids[3] = {2ULL, 3ULL, 4ULL};
  float add_vecs[3 * 4];
  memcpy(add_vecs + 0U, v2, sizeof(v2));
  memcpy(add_vecs + 4U, v3, sizeof(v3));
  memcpy(add_vecs + 8U, v4, sizeof(v4));
  uint32_t added = 99U;
  ASSERT_STATUS(nbase_pdb_add_batch_ex(pdb, add_ids, add_vecs, 3U, 4U, 2U, &added), NBASE_ERR_IO);
  ASSERT_EQ_U64(added, 1ULL);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 2ULL);
  ASSERT_EQ_U64(st.total_partitions, 1ULL);
  ASSERT_EQ_U64(st.loaded_partitions, 1ULL);
  ASSERT_EQ_U64(st.eviction_count, 0ULL);

  const uint64_t check_ids[4] = {1ULL, 2ULL, 3ULL, 4ULL};
  bool found[4] = {false};
  uint32_t found_cnt = 0U;
  ASSERT_STATUS(nbase_pdb_contains_batch(pdb, check_ids, 4U, found, &found_cnt), NBASE_OK);
  ASSERT_EQ_U64(found_cnt, 2ULL);
  ASSERT_TRUE(found[0] && found[1] && !found[2] && !found[3]);

  /* Upsert {1, 2, 3}: updates 1 & 2 in part_000000, then fails adding 3 on eviction save. */
  const uint64_t ups_ids[3] = {1ULL, 2ULL, 3ULL};
  float ups_vecs[3 * 4];
  memcpy(ups_vecs + 0U, v1_upd, sizeof(v1_upd));
  memcpy(ups_vecs + 4U, v2_upd, sizeof(v2_upd));
  memcpy(ups_vecs + 8U, v3, sizeof(v3));
  uint32_t applied = 99U;
  ASSERT_STATUS(nbase_pdb_upsert_batch_ex(pdb, ups_ids, ups_vecs, 3U, 4U, 2U, &applied), NBASE_ERR_IO);
  ASSERT_EQ_U64(applied, 2ULL);
  uint64_t total_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_count(pdb, NULL, &total_cnt), NBASE_OK);
  ASSERT_EQ_U64(total_cnt, 2ULL);

  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_ERR_IO);

  /* Remove the obstructing file -> save & subsequent rollover recover cleanly. */
  ASSERT_TRUE(unlink(p0_dir) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 3ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 3ULL);
  ASSERT_EQ_U64(st.total_partitions, 2ULL);
  ASSERT_TRUE(st.eviction_count >= 1ULL);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* 2. Corrupt partition vectors.nbv -> accessing evicted partition returns NBASE_ERR_CORRUPT. */
  char snap_dir[128];
  ASSERT_TRUE(test_make_tmpdir(snap_dir, sizeof(snap_dir)));
  char p0_vec[512];
  snprintf(p0_vec, sizeof(p0_vec), "%s/vectors.nbv", p0_dir);

  ASSERT_TRUE(test_flip_file_byte(p0_vec, 16L));
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  float out_v[4] = {0};
  ASSERT_STATUS(nbase_pdb_get(pdb, 1ULL, out_v, 4U), NBASE_ERR_CORRUPT);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  ASSERT_TRUE(test_flip_file_byte(p0_vec, 16L));

  /* 3. Missing partition directory when active_vectors > 0 -> NBASE_ERR_CORRUPT (never silent empty DB). */
  test_rm_rf(p0_dir);
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_get(pdb, 1ULL, out_v, 4U), NBASE_ERR_CORRUPT);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Missing active partition directory on open -> nbase_pdb_open fails with NBASE_ERR_CORRUPT. */
  char p1_dir[256];
  snprintf(p1_dir, sizeof(p1_dir), "%s/p_1", dir);
  test_rm_rf(p1_dir);
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_ERR_CORRUPT);

  /* 4. Partition count mismatch vs manifest.nbp -> NBASE_ERR_CORRUPT. */
  nbase_pdb_t *pdb2 = NULL;
  ASSERT_STATUS(nbase_pdb_open(snap_dir, &cfg, &pdb2), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb2, 10ULL, v1, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_save(pdb2), NBASE_OK);
  /* Save a stale 1-vector copy of p_0/vectors.nbv, then add id=11 and id=12 (rolling to p_1). */
  char snap_p0[256], snap_p0_vec[512], stale_vec[256];
  snprintf(snap_p0, sizeof(snap_p0), "%s/p_0", snap_dir);
  snprintf(snap_p0_vec, sizeof(snap_p0_vec), "%s/vectors.nbv", snap_p0);
  snprintf(stale_vec, sizeof(stale_vec), "%s/stale_vectors.nbv", snap_dir);
  FILE *src = fopen(snap_p0_vec, "rb");
  FILE *dst = fopen(stale_vec, "wb");
  ASSERT_TRUE(src != NULL && dst != NULL);
  int ch = 0;
  while ((ch = fgetc(src)) != EOF) {
    ASSERT_TRUE(fputc(ch, dst) != EOF);
  }
  fclose(src);
  fclose(dst);

  ASSERT_STATUS(nbase_pdb_add(pdb2, 11ULL, v2, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb2, 12ULL, v3, 4U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb2), NBASE_OK);

  /* Replace part_000000/vectors.nbv with the stale 1-vector file (manifest expects 2). */
  src = fopen(stale_vec, "rb");
  dst = fopen(snap_p0_vec, "wb");
  ASSERT_TRUE(src != NULL && dst != NULL);
  while ((ch = fgetc(src)) != EOF) {
    ASSERT_TRUE(fputc(ch, dst) != EOF);
  }
  fclose(src);
  fclose(dst);

  ASSERT_STATUS(nbase_pdb_open(snap_dir, &cfg, &pdb2), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_get(pdb2, 10ULL, out_v, 4U), NBASE_ERR_CORRUPT);
  ASSERT_STATUS(nbase_pdb_close(pdb2), NBASE_OK);

  test_rm_rf(snap_dir);
  test_rm_rf(dir);
}

typedef struct {
  nbase_pdb_t *pdb;
  const float *queries;
  uint32_t qcnt;
  uint32_t dim;
  const uint64_t *sim_ids;
  uint32_t sim_cnt;
} pdb_heavy_rad_tsan_ctx_t;

static void *pdb_heavy_rad_tsan_worker(void *raw) {
  const pdb_heavy_rad_tsan_ctx_t *ctx = (const pdb_heavy_rad_tsan_ctx_t *)raw;
  nbase_result_t sres[16U * 8U];
  uint32_t scnts[16];
  nbase_result_t fres[8U * 6U];
  uint32_t fcnts[8];

  nbase_pdb_search_opts_t opts = nbase_pdb_search_opts_default();
  opts.search_all_partitions = true;
  opts.search.mode = NBASE_SEARCH_EXACT;
  opts.search.num_threads = 2U;

  for (int it = 0; it < 4; it++) {
    if (nbase_pdb_search_radius_batch(
            ctx->pdb, ctx->queries, ctx->qcnt, ctx->dim, 0.75f, 8U, &opts, sres, scnts) !=
        NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (nbase_pdb_find_similar_radius_batch(
            ctx->pdb, ctx->sim_ids, ctx->sim_cnt, 0.75f, 6U, &opts, fres, fcnts) != NBASE_OK) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_radius_batch_heavy_lru_eviction_and_tsan(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 8U;
  const uint32_t nvecs = 32U; /* 8 partitions of capacity 4 */
  const uint32_t qcnt = 12U;
  const uint32_t max_res = 8U;

  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 4U;
  cfg.max_active_partitions = 2U;
  cfg.seed = 8088ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[32U * 8U];
  test_fill_vectors(vecs, nvecs, dim, 9911ULL);
  for (uint32_t i = 0U; i < nvecs; i++) {
    uint64_t id = (uint64_t)i * 3ULL + 1ULL;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * (size_t)dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"bucket", {.type = NBASE_META_INT64, .as = {.i64 = (int64_t)(i % 3U)}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
  }

  /* Update an evicted partition (id=1 in p_0) and delete another (id=10 in p_2) so dirty
   * partitions must flush cleanly on subsequent LRU evictions. */
  float upd_vec[8] = {0.25f, 0.25f, 0.25f, 0.25f, 0.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_pdb_upsert(pdb, 1ULL, upd_vec, dim), NBASE_OK);
  memcpy(vecs, upd_vec, sizeof(upd_vec));
  ASSERT_STATUS(nbase_pdb_delete(pdb, 10ULL), NBASE_OK);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_partitions, 8ULL);
  ASSERT_EQ_U64(st.total_vectors, 31ULL);
  ASSERT_TRUE(st.loaded_partitions <= 2ULL);

  /* Prepare 12 queries spanning vectors from across all 8 partitions. */
  float queries[12U * 8U];
  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t vidx = (q * 3U) % nvecs;
    if (vidx == 3U) {
      vidx = 4U; /* skip deleted id=10 */
    }
    memcpy(queries + (size_t)q * (size_t)dim, vecs + (size_t)vidx * (size_t)dim, (size_t)dim * sizeof(float));
  }

  nbase_meta_cond_t cond = {"bucket", NBASE_OP_NE, {.type = NBASE_META_INT64, .as = {.i64 = 1}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  nbase_pdb_search_opts_t popts = nbase_pdb_search_opts_default();
  popts.search_all_partitions = true;
  popts.search.mode = NBASE_SEARCH_EXACT;
  popts.search.meta_filter = &flt;
  popts.search.metric = NBASE_METRIC_COSINE;
  popts.search.use_metric_override = true;
  popts.search.num_threads = 4U;

  nbase_result_t bres[12U * 8U];
  nbase_result_t sres[8U];
  uint32_t bcnts[12] = {0};

  uint64_t ev_before = st.eviction_count;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, queries, qcnt, dim, 0.75f, max_res, &popts, bres, bcnts),
      NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_TRUE(st.loaded_partitions <= 2ULL);
  /* Batch traversal loads each of the 8 partitions once in a single chunk instead of 12 * 8 times. */
  ASSERT_TRUE(st.eviction_count - ev_before <= 10ULL);

  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search_radius(
            pdb, queries + (size_t)q * (size_t)dim, dim, 0.75f, max_res, &popts, sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * (size_t)max_res + (size_t)j;
      ASSERT_EQ_U64(bres[idx].id, sres[j].id);
      ASSERT_NEAR(bres[idx].distance, sres[j].distance, 1e-6, 1e-6);
    }
  }

  /* Test search_all_partitions = false (only loaded partitions) and partition_ids subset. */
  nbase_pdb_search_opts_t active_only = popts;
  active_only.search_all_partitions = false;
  uint64_t ev_active0 = 0ULL;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ev_active0 = st.eviction_count;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(
          pdb, queries, qcnt, dim, 0.75f, max_res, &active_only, bres, bcnts),
      NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.eviction_count, ev_active0);

  uint32_t sub_pids[3] = {0U, 4U, 7U};
  nbase_pdb_search_opts_t sub_opts = popts;
  sub_opts.search_all_partitions = false;
  sub_opts.partition_ids = sub_pids;
  sub_opts.partition_id_count = 3U;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(
          pdb, queries, 4U, dim, 0.75f, max_res, &sub_opts, bres, bcnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < 4U; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search_radius(
            pdb, queries + (size_t)q * (size_t)dim, dim, 0.75f, max_res, &sub_opts, sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      ASSERT_EQ_U64(bres[(size_t)q * (size_t)max_res + (size_t)j].id, sres[j].id);
    }
  }

  /* Verify UINT32_MAX max_results caps internal partition buffer cleanly without NOMEM. */
  nbase_result_t all_res[32];
  uint32_t all_cnt = 0U;
  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(
          pdb, queries, 1U, dim, 2.0f, UINT32_MAX, &popts, all_res, &all_cnt),
      NBASE_OK);
  ASSERT_TRUE(all_cnt > 0U && all_cnt <= 31U);

  /* Test find_similar_radius_batch with out-of-order & duplicate IDs across all 8 partitions. */
  const uint64_t sim_ids[8] = {94ULL, 1ULL, 52ULL, 16ULL, 94ULL, 76ULL, 28ULL, 40ULL};
  nbase_result_t sim_bres[8U * 6U];
  nbase_result_t sim_sres[6U];
  uint32_t sim_bcnts[8] = {0};
  ASSERT_STATUS(
      nbase_pdb_find_similar_radius_batch(
          pdb, sim_ids, 8U, 0.75f, 6U, &popts, sim_bres, sim_bcnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < 8U; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_find_similar_radius(pdb, sim_ids[q], 0.75f, 6U, &popts, sim_sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(sim_bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * 6U + (size_t)j;
      ASSERT_TRUE(sim_bres[idx].id != sim_ids[q]);
      ASSERT_EQ_U64(sim_bres[idx].id, sim_sres[j].id);
      ASSERT_NEAR(sim_bres[idx].distance, sim_sres[j].distance, 1e-6, 1e-6);
    }
  }

  /* Close & reopen to verify dirty evicted partitions persisted properly, then run under TSan. */
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_TRUE(nbase_pdb_contains(pdb, 1ULL) && !nbase_pdb_contains(pdb, 10ULL));

  pdb_heavy_rad_tsan_ctx_t wctx = {pdb, queries, qcnt, dim, sim_ids, 8U};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_heavy_rad_tsan_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void *pdb_heavy_search_tsan_worker(void *raw) {
  const pdb_heavy_rad_tsan_ctx_t *ctx = (const pdb_heavy_rad_tsan_ctx_t *)raw;
  nbase_result_t sres[16U * 8U];
  uint32_t scnts[16];
  nbase_result_t fres[8U * 6U];
  uint32_t fcnts[8];

  nbase_pdb_search_opts_t opts = nbase_pdb_search_opts_default();
  opts.search_all_partitions = true;
  opts.search.mode = NBASE_SEARCH_EXACT;
  opts.search.num_threads = 2U;

  for (int it = 0; it < 4; it++) {
    if (nbase_pdb_search_batch(ctx->pdb, ctx->queries, ctx->qcnt, ctx->dim, 8U, &opts, sres, scnts) !=
        NBASE_OK) {
      return (void *)(uintptr_t)1;
    }
    if (nbase_pdb_find_similar_batch(
            ctx->pdb, ctx->sim_ids, ctx->sim_cnt, 6U, &opts, fres, fcnts) != NBASE_OK) {
      return (void *)(uintptr_t)2;
    }
  }
  return NULL;
}

static void test_pdb_search_batch_heavy_lru_eviction_and_tsan(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 8U;
  const uint32_t nvecs = 32U; /* 8 partitions of capacity 4 */
  const uint32_t qcnt = 12U;
  const uint32_t k = 6U;

  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 4U;
  cfg.max_active_partitions = 2U;
  cfg.seed = 8199ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[32U * 8U];
  test_fill_vectors(vecs, nvecs, dim, 7711ULL);
  for (uint32_t i = 0U; i < nvecs; i++) {
    uint64_t id = (uint64_t)i * 3ULL + 1ULL;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * (size_t)dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"bucket", {.type = NBASE_META_INT64, .as = {.i64 = (int64_t)(i % 3U)}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
  }

  /* Update an evicted partition (id=1 in p_0) and delete another (id=10 in p_2). */
  float upd_vec[8] = {0.35f, 0.25f, 0.15f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_pdb_upsert(pdb, 1ULL, upd_vec, dim), NBASE_OK);
  memcpy(vecs, upd_vec, sizeof(upd_vec));
  ASSERT_STATUS(nbase_pdb_delete(pdb, 10ULL), NBASE_OK);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_partitions, 8ULL);
  ASSERT_EQ_U64(st.total_vectors, 31ULL);
  ASSERT_TRUE(st.loaded_partitions <= 2ULL);

  float queries[12U * 8U];
  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t vidx = (q * 3U) % nvecs;
    if (vidx == 3U) {
      vidx = 4U; /* skip deleted id=10 */
    }
    memcpy(queries + (size_t)q * (size_t)dim, vecs + (size_t)vidx * (size_t)dim, (size_t)dim * sizeof(float));
  }

  nbase_meta_cond_t cond = {"bucket", NBASE_OP_NE, {.type = NBASE_META_INT64, .as = {.i64 = 1}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  nbase_pdb_search_opts_t popts = nbase_pdb_search_opts_default();
  popts.search_all_partitions = true;
  popts.search.mode = NBASE_SEARCH_EXACT;
  popts.search.meta_filter = &flt;
  popts.search.metric = NBASE_METRIC_COSINE;
  popts.search.use_metric_override = true;
  popts.search.num_threads = 4U;

  nbase_result_t bres[12U * 6U];
  nbase_result_t sres[6U];
  uint32_t bcnts[12] = {0};

  uint64_t ev_before = st.eviction_count;
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, qcnt, dim, k, &popts, bres, bcnts),
      NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_TRUE(st.loaded_partitions <= 2ULL);
  ASSERT_TRUE(st.eviction_count - ev_before <= 10ULL);

  for (uint32_t q = 0U; q < qcnt; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search(pdb, queries + (size_t)q * (size_t)dim, dim, k, &popts, sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * (size_t)k + (size_t)j;
      ASSERT_EQ_U64(bres[idx].id, sres[j].id);
      ASSERT_NEAR(bres[idx].distance, sres[j].distance, 1e-6, 1e-6);
    }
  }

  /* Verify search_all_partitions = false does not evict, and partition_ids subset matches single search. */
  nbase_pdb_search_opts_t active_only = popts;
  active_only.search_all_partitions = false;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  uint64_t ev_active0 = st.eviction_count;
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, qcnt, dim, k, &active_only, bres, bcnts),
      NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.eviction_count, ev_active0);

  uint32_t sub_pids[3] = {0U, 4U, 7U};
  nbase_pdb_search_opts_t sub_opts = popts;
  sub_opts.search_all_partitions = false;
  sub_opts.partition_ids = sub_pids;
  sub_opts.partition_id_count = 3U;
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, 4U, dim, k, &sub_opts, bres, bcnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < 4U; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_search(pdb, queries + (size_t)q * (size_t)dim, dim, k, &sub_opts, sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      ASSERT_EQ_U64(bres[(size_t)q * (size_t)k + (size_t)j].id, sres[j].id);
    }
  }

  /* Verify UINT32_MAX k caps internal partition buffer cleanly without NOMEM. */
  nbase_result_t all_res[32];
  uint32_t all_cnt = 0U;
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, 1U, dim, UINT32_MAX, &popts, all_res, &all_cnt),
      NBASE_OK);
  ASSERT_TRUE(all_cnt > 0U && all_cnt <= 31U);

  /* Verify non-finite query validation even when k == 0 and missing ID rejection for k == 0. */
  uint32_t zcnts[2] = {99U, 88U};
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, 2U, dim, 0U, &popts, NULL, zcnts), NBASE_OK);
  ASSERT_EQ_U64(zcnts[0], 0ULL);
  ASSERT_EQ_U64(zcnts[1], 0ULL);
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, 2U, dim, 0U, &popts, NULL, NULL),
      NBASE_ERR_INVALID_ARG);
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, queries, 2U, dim, k, &popts, NULL, zcnts),
      NBASE_ERR_INVALID_ARG);
  float bad_q[8] = {0};
  bad_q[0] = NAN;
  uint32_t zcnt = 99U;
  ASSERT_STATUS(nbase_pdb_search_batch(pdb, bad_q, 1U, dim, 0U, &popts, NULL, &zcnt), NBASE_ERR_INVALID_VECTOR);
  ASSERT_EQ_U64(zcnt, 0ULL);
  bad_q[0] = -INFINITY;
  ASSERT_STATUS(
      nbase_pdb_search_batch(pdb, bad_q, 1U, dim, k, &popts, bres, &zcnt),
      NBASE_ERR_INVALID_VECTOR);
  uint64_t missing_id = 999999ULL;
  ASSERT_STATUS(nbase_pdb_find_similar_batch(pdb, &missing_id, 1U, 0U, &popts, NULL, &zcnt), NBASE_ERR_NOT_FOUND);

  /* Test find_similar_batch with out-of-order & duplicate IDs across all 8 partitions. */
  const uint64_t sim_ids[8] = {94ULL, 1ULL, 52ULL, 16ULL, 94ULL, 76ULL, 28ULL, 40ULL};
  nbase_result_t sim_bres[8U * 6U];
  nbase_result_t sim_sres[6U];
  uint32_t sim_bcnts[8] = {0};
  ASSERT_STATUS(
      nbase_pdb_find_similar_batch(pdb, sim_ids, 8U, 6U, &popts, sim_bres, sim_bcnts),
      NBASE_OK);
  for (uint32_t q = 0U; q < 8U; q++) {
    uint32_t sc = 0U;
    ASSERT_STATUS(
        nbase_pdb_find_similar(pdb, sim_ids[q], 6U, &popts, sim_sres, &sc),
        NBASE_OK);
    ASSERT_EQ_U64(sim_bcnts[q], sc);
    for (uint32_t j = 0U; j < sc; j++) {
      size_t idx = (size_t)q * 6U + (size_t)j;
      ASSERT_TRUE(sim_bres[idx].id != sim_ids[q]);
      ASSERT_EQ_U64(sim_bres[idx].id, sim_sres[j].id);
      ASSERT_NEAR(sim_bres[idx].distance, sim_sres[j].distance, 1e-6, 1e-6);
    }
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_TRUE(nbase_pdb_contains(pdb, 1ULL) && !nbase_pdb_contains(pdb, 10ULL));

  pdb_heavy_rad_tsan_ctx_t wctx = {pdb, queries, qcnt, dim, sim_ids, 8U};
  pthread_t th[3];
  for (int t = 0; t < 3; t++) {
    ASSERT_TRUE(pthread_create(&th[t], NULL, pdb_heavy_search_tsan_worker, &wctx) == 0);
  }
  for (int t = 0; t < 3; t++) {
    void *ret = NULL;
    ASSERT_TRUE(pthread_join(th[t], &ret) == 0);
    ASSERT_TRUE(ret == NULL);
  }

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_meta_text_save_io_fault_and_corrupt_recovery(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 2U;
  cfg.max_active_partitions = 2U;
  cfg.seed = 9301ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[5U * 4U];
  test_fill_vectors(vecs, 5U, dim, 3141ULL);
  for (uint32_t i = 0U; i < 4U; i++) {
    uint64_t id = (uint64_t)i + 1ULL;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"tier", {.type = NBASE_META_STRING, .as = {.str = "v1"}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
    char txt[32];
    snprintf(txt, sizeof(txt), "baseline doc %u", i + 1U);
    ASSERT_STATUS(nbase_pdb_set_text(pdb, id, txt), NBASE_OK);
  }
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);

  /* Touch id=1 in p_0 so p_0 is loaded and marked dirty for both meta and text. */
  nbase_meta_field_t mf_v2 = {"tier", {.type = NBASE_META_STRING, .as = {.str = "v2"}}};
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 1ULL, &mf_v2, 1U), NBASE_OK);

  char meta_tmp[256];
  char bm25_tmp[256];
  char man_tmp[256];
  snprintf(meta_tmp, sizeof(meta_tmp), "%s/p_0/meta.nbm.tmp", dir);
  snprintf(bm25_tmp, sizeof(bm25_tmp), "%s/p_0/bm25.nbbm.tmp", dir);
  snprintf(man_tmp, sizeof(man_tmp), "%s/manifest.nbp.tmp", dir);

  /* 1. Obstruct p_0/meta.nbm.tmp -> save fails with NBASE_ERR_IO, in-memory state stays v2 & dirty. */
  ASSERT_TRUE(mkdir(meta_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(meta_tmp) == 0);

  nbase_meta_value_t mv;
  char sbuf[64];
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 1ULL, "tier", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(mv.type == NBASE_META_STRING && strcmp(mv.as.str, "v2") == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);

  /* 2. Obstruct p_0/bm25.nbbm.tmp -> save fails with NBASE_ERR_IO, recovers cleanly once cleared. */
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 1ULL, "updated bm25 alpha"), NBASE_OK);
  ASSERT_TRUE(mkdir(bm25_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(bm25_tmp) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);

  /* 3. Roll over to p_2 (id=5) and obstruct manifest.nbp.tmp -> save fails, then recovers. */
  ASSERT_STATUS(nbase_pdb_add(pdb, 5ULL, vecs + 4U * dim, dim), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 5ULL, &mf_v2, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 5ULL, "updated bm25 fifth"), NBASE_OK);
  ASSERT_TRUE(mkdir(man_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(man_tmp) == 0);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* 4. Corrupt p_0/meta.nbm -> lazy-load on id=1 returns NBASE_ERR_CORRUPT, then recovers. */
  char p0_meta[256];
  char p0_bm25[256];
  snprintf(p0_meta, sizeof(p0_meta), "%s/p_0/meta.nbm", dir);
  snprintf(p0_bm25, sizeof(p0_bm25), "%s/p_0/bm25.nbbm", dir);

  ASSERT_TRUE(test_flip_file_byte(p0_meta, 16L));
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 1ULL, "tier", &mv, sbuf, sizeof(sbuf)), NBASE_ERR_CORRUPT);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  ASSERT_TRUE(test_flip_file_byte(p0_meta, 16L));

  /* 5. Corrupt p_0/bm25.nbbm -> lazy-load on id=1 returns NBASE_ERR_CORRUPT, then recovers. */
  ASSERT_TRUE(test_flip_file_byte(p0_bm25, 16L));
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 1ULL, sbuf, sizeof(sbuf), &tlen), NBASE_ERR_CORRUPT);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  ASSERT_TRUE(test_flip_file_byte(p0_bm25, 16L));

  /* 6. Clean reopen confirms persisted v2 metadata, updated BM25 text, and all 5 vectors. */
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_partitions, 3ULL);
  ASSERT_EQ_U64(st.total_vectors, 5ULL);
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 1ULL, "tier", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(mv.type == NBASE_META_STRING && strcmp(mv.as.str, "v2") == 0);
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 1ULL, sbuf, sizeof(sbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(sbuf, "updated bm25 alpha") == 0);
  nbase_scored_id_t thits[4];
  uint32_t thcnt = 0U;
  nbase_pdb_search_opts_t topts = nbase_pdb_search_opts_default();
  topts.search_all_partitions = true;
  ASSERT_STATUS(nbase_pdb_search_text(pdb, "updated bm25", 4U, &topts, thits, &thcnt), NBASE_OK);
  ASSERT_EQ_U64(thcnt, 2ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_empty_partition_shrink_and_lru_eviction(void) {
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.partition_capacity = 3U;
  cfg.max_active_partitions = 2U;
  cfg.enable_hnsw = true;
  cfg.seed = 9401ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  float vecs[13U * 4U];
  test_fill_vectors(vecs, 13U, dim, 5151ULL);

  const char *part_tags[4] = {"p0", "p1", "p2", "p3"};
  const char *part_texts[4] = {
      "alpha delta zero",
      "alpha delta one",
      "alpha gamma two",
      "alpha gamma three",
  };
  for (uint32_t i = 0U; i < 12U; i++) {
    uint64_t id = (uint64_t)i + 1ULL;
    uint32_t pid = i / 3U;
    ASSERT_STATUS(nbase_pdb_add(pdb, id, vecs + (size_t)i * dim, dim), NBASE_OK);
    nbase_meta_field_t mf = {"part", {.type = NBASE_META_STRING, .as = {.str = part_tags[pid]}}};
    ASSERT_STATUS(nbase_pdb_set_meta(pdb, id, &mf, 1U), NBASE_OK);
    ASSERT_STATUS(nbase_pdb_set_text(pdb, id, part_texts[pid]), NBASE_OK);
  }
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);

  /* 1. Drain p_0 completely via delete_batch, then touch p_2 and p_3 to force dirty LRU eviction. */
  uint64_t p0_ids[3] = {1ULL, 2ULL, 3ULL};
  uint32_t deleted = 0U;
  ASSERT_STATUS(nbase_pdb_delete_batch(pdb, p0_ids, 3U, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 3ULL);

  nbase_meta_value_t mv;
  char sbuf[64];
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, 7ULL, "part", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(mv.type == NBASE_META_STRING && strcmp(mv.as.str, "p2") == 0);
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_pdb_get_text(pdb, 10ULL, sbuf, sizeof(sbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(sbuf, "alpha gamma three") == 0);

  /* 2. Drain p_1 completely via delete_by_filter, save, close, and reopen. */
  nbase_meta_cond_t p1_cond = {"part", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "p1"}}};
  nbase_meta_filter_t p1_flt = {&p1_cond, 1U};
  ASSERT_STATUS(nbase_pdb_delete_by_filter(pdb, &p1_flt, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 3ULL);

  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_partitions, 4ULL);
  ASSERT_EQ_U64(st.total_vectors, 6ULL);
  ASSERT_TRUE(st.eviction_count >= 1ULL);

  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_partitions, 4ULL);
  ASSERT_EQ_U64(st.total_vectors, 6ULL);

  uint64_t listed[12];
  uint32_t lcnt = 0U;
  uint64_t ltotal = 0ULL;
  ASSERT_STATUS(nbase_pdb_list_ids(pdb, 0ULL, 12U, listed, &lcnt, &ltotal), NBASE_OK);
  ASSERT_EQ_U64(ltotal, 6ULL);
  ASSERT_EQ_U64(lcnt, 6ULL);
  for (uint32_t i = 0U; i < lcnt; i++) {
    ASSERT_EQ_U64(listed[i], (uint64_t)i + 7ULL);
  }

  /* Compact and rebuild HNSW across all partitions (including empty p_0 and p_1 under LRU). */
  ASSERT_STATUS(nbase_pdb_compact(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_mt(pdb, 2U), NBASE_OK);

  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;

  nbase_result_t sres[6];
  uint32_t scnt = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, vecs + 6U * dim, dim, 6U, &sopts, sres, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 6ULL);
  ASSERT_EQ_U64(sres[0].id, 7ULL);
  for (uint32_t i = 0U; i < scnt; i++) {
    ASSERT_TRUE(sres[i].id >= 7ULL && sres[i].id <= 12ULL);
  }

  float bq[2U * 4U];
  memcpy(bq, vecs + 6U * dim, (size_t)dim * sizeof(float));
  memcpy(bq + dim, vecs + 9U * dim, (size_t)dim * sizeof(float));
  nbase_result_t bres[2U * 4U];
  uint32_t bcnt[2] = {0U, 0U};
  ASSERT_STATUS(nbase_pdb_search_batch(pdb, bq, 2U, dim, 4U, &sopts, bres, bcnt), NBASE_OK);
  ASSERT_EQ_U64(bcnt[0], 4ULL);
  ASSERT_EQ_U64(bcnt[1], 4ULL);
  ASSERT_EQ_U64(bres[0].id, 7ULL);
  ASSERT_EQ_U64(bres[4].id, 10ULL);

  ASSERT_STATUS(
      nbase_pdb_search_radius_batch(pdb, bq, 2U, dim, 0.05f, 4U, &sopts, bres, bcnt), NBASE_OK);
  ASSERT_TRUE(bcnt[0] >= 1ULL && bres[0].id == 7ULL);
  ASSERT_TRUE(bcnt[1] >= 1ULL && bres[4].id == 10ULL);

  nbase_scored_id_t thits[8];
  uint32_t tcnt = 0U;
  ASSERT_STATUS(nbase_pdb_search_text(pdb, "alpha", 8U, &sopts, thits, &tcnt), NBASE_OK);
  ASSERT_EQ_U64(tcnt, 6ULL);
  ASSERT_STATUS(
      nbase_pdb_search_hybrid(pdb, bq, dim, "gamma", 4U, 0.5f, 60.0f, &sopts, thits, &tcnt),
      NBASE_OK);
  ASSERT_EQ_U64(tcnt, 4ULL);

  /* 3. Add a fresh vector after earlier partitions were drained, then drain entire DB to 0. */
  ASSERT_STATUS(nbase_pdb_add(pdb, 13ULL, vecs + 12U * dim, dim), NBASE_OK);
  nbase_meta_field_t mf13 = {"part", {.type = NBASE_META_STRING, .as = {.str = "p4"}}};
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 13ULL, &mf13, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 13ULL, "alpha delta new"), NBASE_OK);
  uint64_t total_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_count(pdb, NULL, &total_cnt), NBASE_OK);
  ASSERT_EQ_U64(total_cnt, 7ULL);

  uint64_t rem_ids[7] = {7ULL, 8ULL, 9ULL, 10ULL, 11ULL, 12ULL, 13ULL};
  ASSERT_STATUS(nbase_pdb_delete_batch(pdb, rem_ids, 7U, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 7ULL);
  ASSERT_STATUS(nbase_pdb_compact(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_delete_by_filter(pdb, &p1_flt, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 0ULL);
  ASSERT_STATUS(nbase_pdb_search_batch(pdb, bq, 2U, dim, 4U, &sopts, bres, bcnt), NBASE_OK);
  ASSERT_EQ_U64(bcnt[0], 0ULL);
  ASSERT_EQ_U64(bcnt[1], 0ULL);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Reopen empty 0-vector multi-partition DB and insert fresh record cleanly. */
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 0ULL);
  ASSERT_STATUS(nbase_pdb_list_ids(pdb, 0ULL, 10U, listed, &lcnt, &ltotal), NBASE_OK);
  ASSERT_EQ_U64(ltotal, 0ULL);
  ASSERT_EQ_U64(lcnt, 0ULL);
  ASSERT_STATUS(nbase_pdb_add(pdb, 100ULL, vecs, dim), NBASE_OK);
  ASSERT_TRUE(nbase_pdb_contains(pdb, 100ULL));
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Ensure no partition triggered spurious corrupt-HNSW rebuild backups across all-tombstone saves. */
  for (uint32_t pid = 0U; pid <= 4U; pid++) {
    char corrupt_path[256];
    snprintf(corrupt_path, sizeof(corrupt_path), "%s/p_%u/hnsw.nbi.corrupt.%ld.0", dir, pid, (long)getpid());
    ASSERT_TRUE(access(corrupt_path, F_OK) != 0);
  }
  test_rm_rf(dir);
}

static void test_pdb_uint64_boundary_ids_eviction_and_reopen(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 3U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.seed = 4242ULL;
  cfg.partition_capacity = 2ULL;
  cfg.max_active_partitions = 1U;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);

  const uint64_t umax_m1 = UINT64_MAX - 1ULL;
  const uint64_t umax = UINT64_MAX;
  float v0[3] = {1.0f, 0.0f, 0.0f};
  float v10[3] = {0.0f, 1.0f, 0.0f};
  float vmm1[3] = {0.5f, 0.5f, 0.0f};
  float vmax[3] = {0.99f, 0.01f, 0.0f};
  float vmax_upd[3] = {0.95f, 0.05f, 0.0f};

  ASSERT_STATUS(nbase_pdb_add(pdb, 0ULL, v0, dim), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, 10ULL, v10, dim), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, umax_m1, vmm1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_add(pdb, umax, vmax, dim), NBASE_OK);

  nbase_meta_field_t mf_edge[2] = {
      {"tier", {.type = NBASE_META_STRING, .as = {.str = "edge"}}},
      {"keep", {.type = NBASE_META_BOOL, .as = {.b = true}}},
  };
  nbase_meta_field_t mf_mid = {"tier", {.type = NBASE_META_STRING, .as = {.str = "mid"}}};
  nbase_meta_field_t mf_drop = {"tier", {.type = NBASE_META_STRING, .as = {.str = "drop"}}};
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 0ULL, mf_edge, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, 10ULL, &mf_mid, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, umax_m1, &mf_drop, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_meta(pdb, umax, mf_edge, 2U), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_set_text(pdb, 0ULL, "boundary zero consensus"), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, 10ULL, "middle vector"), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, umax_m1, "drop near max"), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_set_text(pdb, umax, "boundary max consensus"), NBASE_OK);

  /* Upsert UINT64_MAX and exercise queries across evicted partitions before save/reopen. */
  ASSERT_STATUS(nbase_pdb_upsert(pdb, umax, vmax_upd, dim), NBASE_OK);

  uint64_t listed[8] = {0ULL};
  uint32_t lcnt = 0U;
  uint64_t ltotal = 0ULL;
  ASSERT_STATUS(nbase_pdb_list_ids(pdb, 0ULL, 8U, listed, &lcnt, &ltotal), NBASE_OK);
  ASSERT_EQ_U64(ltotal, 4ULL);
  ASSERT_EQ_U64(lcnt, 4ULL);
  ASSERT_EQ_U64(listed[0], 0ULL);
  ASSERT_EQ_U64(listed[1], 10ULL);
  ASSERT_EQ_U64(listed[2], umax_m1);
  ASSERT_EQ_U64(listed[3], umax);

  uint64_t qids[3] = {0ULL, umax, 999ULL};
  bool found[3] = {false, false, true};
  uint32_t found_cnt = 0U;
  ASSERT_STATUS(nbase_pdb_contains_batch(pdb, qids, 3U, found, &found_cnt), NBASE_OK);
  ASSERT_EQ_U64(found_cnt, 2ULL);
  ASSERT_TRUE(found[0] && found[1] && !found[2]);

  float got_pair[6] = {0};
  bool got_found[2] = {false, false};
  ASSERT_STATUS(nbase_pdb_get_batch(pdb, qids, 2U, dim, got_pair, got_found), NBASE_OK);
  ASSERT_TRUE(got_found[0] && got_found[1]);
  ASSERT_TRUE(fabsf(got_pair[0] - 1.0f) < 1e-6f);
  ASSERT_TRUE(fabsf(got_pair[3] - 0.95f) < 1e-5f);

  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;

  nbase_result_t sres[2];
  uint32_t scnt = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, v0, dim, 2U, &sopts, sres, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 2ULL);
  ASSERT_EQ_U64(sres[0].id, 0ULL);
  ASSERT_EQ_U64(sres[1].id, umax);

  nbase_result_t sim[2];
  ASSERT_STATUS(nbase_pdb_find_similar(pdb, umax, 2U, &sopts, sim, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 2ULL);
  ASSERT_EQ_U64(sim[0].id, 0ULL);

  nbase_scored_id_t thits[4];
  ASSERT_STATUS(nbase_pdb_search_text(pdb, "consensus", 4U, &sopts, thits, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 2ULL);
  ASSERT_TRUE((thits[0].id == 0ULL && thits[1].id == umax) ||
              (thits[0].id == umax && thits[1].id == 0ULL));

  ASSERT_STATUS(nbase_pdb_search_hybrid(pdb, v0, dim, "consensus", 2U, 0.5f, 60.0f, &sopts, thits, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 2ULL);
  ASSERT_EQ_U64(thits[0].id, 0ULL);
  ASSERT_EQ_U64(thits[1].id, umax);

  nbase_meta_cond_t edge_cond = {"tier", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "edge"}}};
  nbase_meta_filter_t edge_flt = {&edge_cond, 1U};
  nbase_pdb_search_opts_t edge_opts = nbase_pdb_search_opts_default();
  edge_opts.search_all_partitions = true;
  edge_opts.search.meta_filter = &edge_flt;
  nbase_edge_t *edges = NULL;
  uint64_t edge_cnt = 0ULL;
  ASSERT_STATUS(nbase_pdb_extract_relationships(pdb, 1U, 0.25f, &edge_opts, &edges, &edge_cnt), NBASE_OK);
  ASSERT_EQ_U64(edge_cnt, 1ULL);
  ASSERT_TRUE((edges[0].src_id == 0ULL && edges[0].dst_id == umax) ||
              (edges[0].src_id == umax && edges[0].dst_id == 0ULL));
  nbase_free_edges(edges);

  /* Save, close, reopen, then prune via delete-by-filter and delete-batch keeping UINT64_MAX. */
  nbase_pdb_stats_t st;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_TRUE(st.eviction_count >= 1ULL);
  ASSERT_EQ_U64(st.total_partitions, 2ULL);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  nbase_meta_cond_t drop_cond = {"tier", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "drop"}}};
  nbase_meta_filter_t drop_flt = {&drop_cond, 1U};
  uint32_t deleted = 0U;
  ASSERT_STATUS(nbase_pdb_delete_by_filter(pdb, &drop_flt, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 1ULL);

  uint64_t del_pair[2] = {0ULL, 10ULL};
  ASSERT_STATUS(nbase_pdb_delete_batch(pdb, del_pair, 2U, &deleted), NBASE_OK);
  ASSERT_EQ_U64(deleted, 2ULL);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_stats(pdb, &st), NBASE_OK);
  ASSERT_EQ_U64(st.total_vectors, 1ULL);
  ASSERT_TRUE(st.eviction_count >= 1ULL || st.loaded_partitions <= 1U);
  ASSERT_TRUE(nbase_pdb_contains(pdb, umax));
  ASSERT_TRUE(!nbase_pdb_contains(pdb, 0ULL));
  ASSERT_TRUE(!nbase_pdb_contains(pdb, umax_m1));

  nbase_meta_value_t mv;
  ASSERT_STATUS(nbase_pdb_get_meta(pdb, umax, "keep", &mv, NULL, 0U), NBASE_OK);
  ASSERT_TRUE(mv.as.b);
  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_pdb_get_text(pdb, umax, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "boundary max consensus") == 0);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

static void test_pdb_rebuild_hnsw_ex_and_ef_construction(void) {
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(NULL), 0ULL);
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(NULL, 2U, 64U), NBASE_ERR_INVALID_ARG);

  char no_hnsw_dir[256];
  ASSERT_TRUE(test_make_tmpdir(no_hnsw_dir, sizeof(no_hnsw_dir)));
  nbase_pdb_config_t no_hnsw_cfg = nbase_pdb_config_default(4U);
  no_hnsw_cfg.enable_hnsw = false;
  nbase_pdb_t *no_hnsw = NULL;
  ASSERT_STATUS(nbase_pdb_open(no_hnsw_dir, &no_hnsw_cfg, &no_hnsw), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(no_hnsw), 0ULL);
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(no_hnsw, 2U, 64U), NBASE_ERR_UNSUPPORTED);
  ASSERT_STATUS(nbase_pdb_close(no_hnsw), NBASE_OK);
  test_rm_rf(no_hnsw_dir);

  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.partition_capacity = 3U;
  cfg.max_active_partitions = 1U;
  cfg.hnsw_m = 8U;
  cfg.hnsw_ef_construction = 48U;
  cfg.hnsw_ef_search = 24U;
  cfg.seed = 20261227ULL;

  nbase_pdb_t *pdb = NULL;
  ASSERT_STATUS(nbase_pdb_open(dir, &cfg, &pdb), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 48ULL);

  for (uint32_t i = 0U; i < 7U; i++) {
    float v[4] = {(float)(i + 1U), (float)((i * 3U) % 5U), 1.0f, 0.25f * (float)i};
    ASSERT_STATUS(nbase_pdb_add(pdb, (uint64_t)(i + 1U), v, dim), NBASE_OK);
  }

  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(pdb, 2U, 96U), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 96ULL);

  /* Rollover into new partition p_3 and verify it inherits ef_construction == 96 */
  for (uint32_t i = 7U; i < 11U; i++) {
    float v[4] = {(float)(i + 1U), (float)((i * 3U) % 5U), 1.0f, 0.25f * (float)i};
    ASSERT_STATUS(nbase_pdb_add(pdb, (uint64_t)(i + 1U), v, dim), NBASE_OK);
  }

  nbase_pdb_stats_t pstats;
  ASSERT_STATUS(nbase_pdb_stats(pdb, &pstats), NBASE_OK);
  ASSERT_EQ_U64(pstats.total_vectors, 11ULL);
  ASSERT_EQ_U64(pstats.total_partitions, 4ULL);
  ASSERT_TRUE(pstats.eviction_count >= 1ULL);

  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  /* Verify underlying partitions (both rebuilt p_0 and rolled-over p_3) persisted ef_construction == 96 */
  for (uint32_t pid = 0U; pid < 4U; pid++) {
    char part_dir[320];
    snprintf(part_dir, sizeof(part_dir), "%s/p_%u", dir, pid);
    nbase_db_t *part_db = NULL;
    ASSERT_STATUS(nbase_open(part_dir, &part_db), NBASE_OK);
    ASSERT_EQ_U64(nbase_hnsw_ef_construction(part_db), 96ULL);
    nbase_close(part_db);
  }

  /* Reopen partitioned DB and verify manifest persistence + ef_construction == 0 preservation + search */
  nbase_pdb_config_t reopen_cfg = nbase_pdb_config_default(dim);
  ASSERT_STATUS(nbase_pdb_open(dir, &reopen_cfg, &pdb), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 96ULL);

  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(pdb, 2U, 0U), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 96ULL);

  /* Switch ef_construction across single-threaded and 4-threaded rebuilds, then verify persistence */
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(pdb, 1U, 128U), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 128ULL);
  ASSERT_STATUS(nbase_pdb_rebuild_hnsw_ex(pdb, 4U, 64U), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 64ULL);
  ASSERT_STATUS(nbase_pdb_save(pdb), NBASE_OK);
  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);

  ASSERT_STATUS(nbase_pdb_open(dir, &reopen_cfg, &pdb), NBASE_OK);
  ASSERT_EQ_U64(nbase_pdb_hnsw_ef_construction(pdb), 64ULL);
  for (uint32_t pid = 0U; pid < 4U; pid++) {
    char part_dir[320];
    snprintf(part_dir, sizeof(part_dir), "%s/p_%u", dir, pid);
    nbase_db_t *part_db = NULL;
    ASSERT_STATUS(nbase_open(part_dir, &part_db), NBASE_OK);
    ASSERT_EQ_U64(nbase_hnsw_ef_construction(part_db), 64ULL);
    nbase_close(part_db);
  }

  float q[4] = {10.0f, (float)((9U * 3U) % 5U), 1.0f, 0.25f * 9.0f};
  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search.mode = NBASE_SEARCH_HNSW;
  sopts.search_all_partitions = true;
  nbase_result_t hits[3];
  uint32_t cnt = 0U;
  ASSERT_STATUS(nbase_pdb_search(pdb, q, dim, 3U, &sopts, hits, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, 3ULL);
  ASSERT_EQ_U64(hits[0].id, 10ULL);

  ASSERT_STATUS(nbase_pdb_close(pdb), NBASE_OK);
  test_rm_rf(dir);
}

void test_partitioned_run(void) {
  RUN_TEST(test_pdb_durable_eviction_and_partition_ids);
  RUN_TEST(test_pdb_batch_text_hybrid_and_cache_stats);
  RUN_TEST(test_pdb_delete_batch_filter_search_batch_and_graph);
  RUN_TEST(test_pdb_upsert_batch_get_batch_and_rerank);
  RUN_TEST(test_pdb_list_ids_and_search_radius);
  RUN_TEST(test_pdb_meta_text_batch_and_filtered_relationships);
  RUN_TEST(test_pdb_count_filtered_and_unfiltered);
  RUN_TEST(test_pdb_batch_delete_meta_text_and_search_text_hybrid_batch);
  RUN_TEST(test_pdb_get_text_batch_multi_partition_and_eviction);
  RUN_TEST(test_pdb_find_similar_batch_multi_partition_and_tsan);
  RUN_TEST(test_pdb_search_radius_batch_multi_partition_and_tsan);
  RUN_TEST(test_pdb_query_meta_pagination_multi_partition_and_tsan);
  RUN_TEST(test_pdb_add_upsert_batch_ex_and_tsan);
  RUN_TEST(test_pdb_contains_batch_and_tsan);
  RUN_TEST(test_pdb_find_similar_radius_multi_partition_and_tsan);
  RUN_TEST(test_pdb_find_similar_radius_batch_multi_partition_and_tsan);
  RUN_TEST(test_pdb_io_errors_corrupt_partition_and_recovery);
  RUN_TEST(test_pdb_radius_batch_heavy_lru_eviction_and_tsan);
  RUN_TEST(test_pdb_search_batch_heavy_lru_eviction_and_tsan);
  RUN_TEST(test_pdb_meta_text_save_io_fault_and_corrupt_recovery);
  RUN_TEST(test_pdb_empty_partition_shrink_and_lru_eviction);
  RUN_TEST(test_pdb_uint64_boundary_ids_eviction_and_reopen);
  RUN_TEST(test_pdb_rebuild_hnsw_ex_and_ef_construction);
}
