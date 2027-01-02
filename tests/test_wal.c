#include "test_common.h"
#include "nbase_internal.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_wal_enable_add_upsert_delete_meta_and_crash_recovery(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 8U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 42ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[8] = {1, 0, 0, 0, 0, 0, 0, 0};
  float v2[8] = {0, 1, 0, 0, 0, 0, 0, 0};
  float v3[8] = {0, 0, 1, 0, 0, 0, 0, 0};
  float v3_new[8] = {0.5f, 0.5f, 0, 0, 0, 0, 0, 0};

  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_ERR_ALREADY_EXISTS);

  /* Mutate without calling nbase_save or checkpoint; close to simulate crash. */
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, dim), NBASE_OK);
  ASSERT_STATUS(nbase_upsert(db, 3ULL, v3_new, dim), NBASE_OK);

  nbase_meta_field_t mf1[2] = {
      {"tag", {.type = NBASE_META_STRING, .as = {.str = "alpha"}}},
      {"rank", {.type = NBASE_META_INT64, .as = {.i64 = 10}}},
  };
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, mf1, 2U), NBASE_OK);
  nbase_meta_field_t mf_upd = {"rank", {.type = NBASE_META_INT64, .as = {.i64 = 99}}};
  ASSERT_STATUS(nbase_update_meta(db, 2ULL, &mf_upd, 1U), NBASE_OK);

  nbase_meta_field_t mf3 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "temp"}}};
  ASSERT_STATUS(nbase_set_meta(db, 3ULL, &mf3, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_delete_meta(db, 3ULL), NBASE_OK);

  uint64_t batch_ids[3] = {10ULL, 11ULL, 12ULL};
  float batch_vecs[3 * 8];
  test_fill_vectors(batch_vecs, 3U, dim, 515ULL);
  ASSERT_STATUS(nbase_add_batch(db, batch_ids, batch_vecs, 3U, dim, 2U), NBASE_OK);

  ASSERT_STATUS(nbase_delete(db, 1ULL), NBASE_OK);
  ASSERT_STATUS(nbase_compact(db), NBASE_OK);

  nbase_close(db);

  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &reopened), NBASE_OK);

  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(reopened, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 5ULL);
  ASSERT_TRUE(!nbase_contains(reopened, 1ULL));
  ASSERT_TRUE(nbase_contains(reopened, 2ULL));
  ASSERT_TRUE(nbase_contains(reopened, 3ULL));
  ASSERT_TRUE(nbase_contains(reopened, 11ULL));

  float out_v[8];
  ASSERT_STATUS(nbase_get(reopened, 3ULL, out_v, dim), NBASE_OK);
  ASSERT_TRUE(fabsf(out_v[0] - 0.5f) < 1e-6f);
  ASSERT_TRUE(fabsf(out_v[1] - 0.5f) < 1e-6f);

  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(reopened, 2ULL, "tag", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_EQ_I64((int64_t)mv.type, (int64_t)NBASE_META_STRING);
  ASSERT_TRUE(strcmp(mv.as.str, "alpha") == 0);
  ASSERT_STATUS(nbase_get_meta(reopened, 2ULL, "rank", &mv, NULL, 0U), NBASE_OK);
  ASSERT_EQ_I64((int64_t)mv.type, (int64_t)NBASE_META_INT64);
  ASSERT_EQ_I64(mv.as.i64, 99LL);
  ASSERT_STATUS(nbase_get_meta(reopened, 3ULL, "tag", &mv, sbuf, sizeof(sbuf)), NBASE_ERR_NOT_FOUND);

  nbase_close(reopened);
  test_rm_rf(dir);
}

static void test_wal_torn_tail_truncation_and_checkpoint(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  float v[4] = {1.0f, 2.0f, 3.0f, 4.0f};
  ASSERT_STATUS(nbase_add(db, 100ULL, v, dim), NBASE_OK);
  v[0] = 5.0f;
  ASSERT_STATUS(nbase_add(db, 200ULL, v, dim), NBASE_OK);
  nbase_close(db);

  /* Append incomplete torn tail frame (9 bytes < 16-byte frame header). */
  FILE *fp = fopen(wal_path, "ab");
  ASSERT_TRUE(fp != NULL);
  const uint8_t garbage[9] = {0xAA, 0xBB, 0xCC, 1, 2, 3, 4, 5, 6};
  ASSERT_TRUE(fwrite(garbage, 1, sizeof(garbage), fp) == sizeof(garbage));
  fclose(fp);

  struct stat st_before;
  ASSERT_TRUE(stat(wal_path, &st_before) == 0);

  nbase_db_t *rec = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &rec), NBASE_OK);
  ASSERT_TRUE(nbase_contains(rec, 100ULL));
  ASSERT_TRUE(nbase_contains(rec, 200ULL));

  struct stat st_after_replay;
  ASSERT_TRUE(stat(wal_path, &st_after_replay) == 0);
  ASSERT_EQ_I64((int64_t)st_after_replay.st_size, (int64_t)st_before.st_size - 9LL);

  /* Append after torn-tail truncation + checkpoint truncation back to 64-byte header. */
  v[0] = 9.0f;
  ASSERT_STATUS(nbase_add(rec, 300ULL, v, dim), NBASE_OK);
  ASSERT_STATUS(nbase_wal_checkpoint(rec), NBASE_OK);

  struct stat st_ckpt;
  ASSERT_TRUE(stat(wal_path, &st_ckpt) == 0);
  ASSERT_EQ_I64((int64_t)st_ckpt.st_size, 64LL);
  nbase_close(rec);

  nbase_db_t *final_db = NULL;
  ASSERT_STATUS(nbase_open(dir, &final_db), NBASE_OK);
  ASSERT_TRUE(nbase_contains(final_db, 100ULL));
  ASSERT_TRUE(nbase_contains(final_db, 200ULL));
  ASSERT_TRUE(nbase_contains(final_db, 300ULL));
  nbase_close(final_db);

  /* Corrupt WAL header must be rejected. */
  ASSERT_TRUE(test_flip_file_byte(wal_path, 4L));
  nbase_db_t *bad_db = NULL;
  ASSERT_STATUS(nbase_open(dir, &bad_db), NBASE_ERR_CORRUPT);

  test_rm_rf(dir);
}

static void test_wal_batch_meta_and_text_crash_recovery(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 77ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  uint64_t ids[3] = {11ULL, 22ULL, 33ULL};
  float vecs[12] = {
      1, 0, 0, 0,
      0, 1, 0, 0,
      0, 0, 1, 0};
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 3U, dim, 1U), NBASE_OK);

  nbase_meta_field_t f1[2] = {
      {"env", {.type = NBASE_META_STRING, .as = {.str = "prod"}}},
      {"ver", {.type = NBASE_META_INT64, .as = {.i64 = 1}}}};
  nbase_meta_field_t f2[2] = {
      {"env", {.type = NBASE_META_STRING, .as = {.str = "staging"}}},
      {"ver", {.type = NBASE_META_INT64, .as = {.i64 = 2}}}};
  nbase_meta_batch_item_t mitems[2] = {
      {11ULL, f1, 2U},
      {22ULL, f2, 2U}};
  ASSERT_STATUS(nbase_set_meta_batch(db, mitems, 2U), NBASE_OK);

  nbase_meta_field_t fupd = {"ver", {.type = NBASE_META_INT64, .as = {.i64 = 9}}};
  nbase_meta_batch_item_t uitems[2] = {
      {11ULL, &fupd, 1U},
      {33ULL, f1, 2U}};
  ASSERT_STATUS(nbase_update_meta_batch(db, uitems, 2U), NBASE_OK);

  const char *texts[3] = {
      "wal durability single fsync meta batch",
      "secondary doc staging",
      "third prod vector record"};
  ASSERT_STATUS(nbase_set_text_batch(db, ids, texts, 3U), NBASE_OK);

  /* Close without save to force WAL replay upon reopen. */
  nbase_close(db);
  db = NULL;

  ASSERT_STATUS(nbase_open(dir, &db), NBASE_OK);
  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(db, 11ULL, "env", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "prod") == 0);
  ASSERT_STATUS(nbase_get_meta(db, 11ULL, "ver", &mv, NULL, 0U), NBASE_OK);
  ASSERT_EQ_U64((uint64_t)mv.as.i64, 9ULL);
  ASSERT_STATUS(nbase_get_meta(db, 22ULL, "env", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "staging") == 0);
  ASSERT_STATUS(nbase_get_meta(db, 33ULL, "ver", &mv, NULL, 0U), NBASE_OK);
  ASSERT_EQ_U64((uint64_t)mv.as.i64, 1ULL);

  nbase_scored_id_t thits[3];
  uint32_t tcnt = 0U;
  ASSERT_STATUS(nbase_search_text(db, "single fsync", 3U, NULL, thits, &tcnt), NBASE_OK);
  ASSERT_EQ_U64(tcnt, 1ULL);
  ASSERT_EQ_U64(thits[0].id, 11ULL);

  nbase_close(db);
  test_rm_rf(dir);
}

static void test_wal_fuzz_truncation_and_crc_recovery(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 909ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v0[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v0, dim), NBASE_OK);
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  for (uint64_t i = 2ULL; i <= 5ULL; i++) {
    float v[4] = {(float)i, 0.5f, 0.25f, 0.0f};
    ASSERT_STATUS(nbase_add(db, i, v, dim), NBASE_OK);
  }
  ASSERT_STATUS(nbase_upsert(db, 3ULL, v0, dim), NBASE_OK);
  ASSERT_STATUS(nbase_delete(db, 4ULL), NBASE_OK);
  nbase_meta_field_t mf = {"k", {.type = NBASE_META_STRING, .as = {.str = "wal_fuzz"}}};
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &mf, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 5ULL, "wal fuzz durable text"), NBASE_OK);
  nbase_close(db);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  FILE *fp = fopen(wal_path, "rb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_TRUE(fseek(fp, 0L, SEEK_END) == 0);
  long sz = ftell(fp);
  ASSERT_TRUE(sz > 64L);
  rewind(fp);
  uint8_t *wal_bytes = malloc((size_t)sz);
  ASSERT_TRUE(wal_bytes != NULL);
  ASSERT_TRUE(fread(wal_bytes, 1U, (size_t)sz, fp) == (size_t)sz);
  fclose(fp);

  /* Sweep truncation cut lengths across header+frame boundaries without crashing or leaking */
  for (long cut = 64L; cut <= sz; cut += 19L) {
    FILE *wfp = fopen(wal_path, "wb");
    ASSERT_TRUE(wfp != NULL);
    ASSERT_TRUE(fwrite(wal_bytes, 1U, (size_t)cut, wfp) == (size_t)cut);
    fclose(wfp);

    nbase_db_t *rec = NULL;
    ASSERT_STATUS(nbase_open_wal(dir, &rec), NBASE_OK);
    ASSERT_TRUE(nbase_contains(rec, 1ULL));
    nbase_stats_t st;
    ASSERT_STATUS(nbase_stats(rec, &st), NBASE_OK);
    ASSERT_TRUE(st.active_vectors >= 1ULL && st.active_vectors <= 5ULL);
    nbase_close(rec);
  }

  /* Full WAL intact recovery */
  FILE *wfp = fopen(wal_path, "wb");
  ASSERT_TRUE(wfp != NULL);
  ASSERT_TRUE(fwrite(wal_bytes, 1U, (size_t)sz, wfp) == (size_t)sz);
  fclose(wfp);

  /* Deterministic frame CRC bitflips in payload must cleanly truncate torn frame */
  for (long off = 72L; off < sz; off += 41L) {
    FILE *bfp = fopen(wal_path, "wb");
    ASSERT_TRUE(bfp != NULL);
    ASSERT_TRUE(fwrite(wal_bytes, 1U, (size_t)sz, bfp) == (size_t)sz);
    fclose(bfp);
    ASSERT_TRUE(test_flip_file_byte(wal_path, off));

    nbase_db_t *rec = NULL;
    ASSERT_STATUS(nbase_open_wal(dir, &rec), NBASE_OK);
    ASSERT_TRUE(nbase_contains(rec, 1ULL));
    nbase_close(rec);
  }

  free(wal_bytes);
  test_rm_rf(dir);
}

static void test_wal_delete_batch_filter_compact_and_meta_text_delete_recovery(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.seed = 4242ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  /* Batch add 8 vectors */
  uint64_t ids[8] = {1ULL, 2ULL, 3ULL, 4ULL, 5ULL, 6ULL, 7ULL, 8ULL};
  float vecs[32];
  for (uint32_t i = 0U; i < 8U; i++) {
    vecs[i * 4U + 0U] = (float)(i + 1U);
    vecs[i * 4U + 1U] = 0.0f;
    vecs[i * 4U + 2U] = 0.0f;
    vecs[i * 4U + 3U] = 0.0f;
  }
  ASSERT_STATUS(nbase_add_batch(db, ids, vecs, 8U, dim, 2U), NBASE_OK);

  /* Batch upsert IDs 2 and 3 */
  uint64_t up_ids[2] = {2ULL, 3ULL};
  float up_vecs[8] = {2.5f, 0.0f, 0.0f, 0.0f, 3.5f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_upsert_batch(db, up_ids, up_vecs, 2U, dim, 2U), NBASE_OK);

  /* Set and update metadata, then delete metadata batch */
  nbase_meta_field_t f_keep[2] = {
      {.key = "group", .value = {.type = NBASE_META_STRING, .as = {.str = "keep"}}},
      {.key = "score", .value = {.type = NBASE_META_INT64, .as = {.i64 = 10}}},
  };
  nbase_meta_field_t f_drop[2] = {
      {.key = "group", .value = {.type = NBASE_META_STRING, .as = {.str = "drop_by_filter"}}},
      {.key = "score", .value = {.type = NBASE_META_INT64, .as = {.i64 = 20}}},
  };
  nbase_meta_field_t f_upd = {
      .key = "score", .value = {.type = NBASE_META_INT64, .as = {.i64 = 99}}};
  nbase_meta_batch_item_t mitems[6] = {
      {1ULL, f_keep, 2U},
      {2ULL, f_keep, 2U},
      {3ULL, f_drop, 2U},
      {4ULL, f_drop, 2U},
      {5ULL, f_keep, 2U},
      {6ULL, f_keep, 2U},
  };
  ASSERT_STATUS(nbase_set_meta_batch(db, mitems, 6U), NBASE_OK);

  nbase_meta_batch_item_t uitems[2] = {
      {1ULL, &f_upd, 1U},
      {2ULL, &f_upd, 1U},
  };
  ASSERT_STATUS(nbase_update_meta_batch(db, uitems, 2U), NBASE_OK);

  uint64_t del_meta_ids[2] = {5ULL, 999ULL};
  uint32_t del_meta_cnt = 0U;
  ASSERT_STATUS(nbase_delete_meta_batch(db, del_meta_ids, 2U, &del_meta_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_meta_cnt, 1ULL);

  /* Set text batch, then delete text batch */
  const char *texts[4] = {"alpha doc", "beta doc", "gamma doc", "delta doc"};
  uint64_t tids[4] = {1ULL, 2ULL, 5ULL, 6ULL};
  ASSERT_STATUS(nbase_set_text_batch(db, tids, texts, 4U), NBASE_OK);
  uint64_t del_text_ids[2] = {5ULL, 999ULL};
  uint32_t del_text_cnt = 0U;
  ASSERT_STATUS(nbase_delete_text_batch(db, del_text_ids, 2U, &del_text_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_text_cnt, 1ULL);

  /* Delete batch (7, 8), delete by filter (group == "drop_by_filter" -> 3, 4), and compact */
  uint64_t del_vec_ids[2] = {7ULL, 8ULL};
  uint32_t del_vec_cnt = 0U;
  ASSERT_STATUS(nbase_delete_batch(db, del_vec_ids, 2U, &del_vec_cnt), NBASE_OK);
  ASSERT_EQ_U64(del_vec_cnt, 2ULL);

  nbase_meta_cond_t cond = {
      "group", NBASE_OP_EQ, {.type = NBASE_META_STRING, .as = {.str = "drop_by_filter"}}};
  nbase_meta_filter_t flt = {&cond, 1U};
  uint32_t flt_del = 0U;
  ASSERT_STATUS(nbase_delete_by_filter(db, &flt, &flt_del), NBASE_OK);
  ASSERT_EQ_U64(flt_del, 2ULL);

  ASSERT_STATUS(nbase_compact(db), NBASE_OK);
  /* Close without save/checkpoint to simulate crash before checkpoint */
  nbase_close(db);

  nbase_db_t *rec = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &rec), NBASE_OK);

  nbase_stats_t st;
  ASSERT_STATUS(nbase_stats(rec, &st), NBASE_OK);
  ASSERT_EQ_U64(st.active_vectors, 4ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);
  ASSERT_TRUE(nbase_contains(rec, 1ULL));
  ASSERT_TRUE(nbase_contains(rec, 2ULL));
  ASSERT_TRUE(nbase_contains(rec, 5ULL));
  ASSERT_TRUE(nbase_contains(rec, 6ULL));
  ASSERT_TRUE(!nbase_contains(rec, 3ULL));
  ASSERT_TRUE(!nbase_contains(rec, 4ULL));
  ASSERT_TRUE(!nbase_contains(rec, 7ULL));
  ASSERT_TRUE(!nbase_contains(rec, 8ULL));

  float got_vec[4] = {0};
  ASSERT_STATUS(nbase_get(rec, 2ULL, got_vec, dim), NBASE_OK);
  ASSERT_NEAR(got_vec[0], 2.5, 1e-6, 0.0);

  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(rec, 1ULL, "score", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_EQ_I64(mv.as.i64, 99);
  ASSERT_STATUS(nbase_get_meta(rec, 1ULL, "group", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "keep") == 0);
  ASSERT_STATUS(nbase_get_meta(rec, 5ULL, "group", &mv, sbuf, sizeof(sbuf)), NBASE_ERR_NOT_FOUND);

  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_get_text(rec, 1ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "alpha doc") == 0);
  ASSERT_STATUS(nbase_get_text(rec, 5ULL, tbuf, sizeof(tbuf), &tlen), NBASE_ERR_NOT_FOUND);

  nbase_result_t sres[4];
  uint32_t scnt = 0U;
  float q[4] = {2.4f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_search(rec, q, dim, 2U, NULL, sres, &scnt), NBASE_OK);
  ASSERT_EQ_U64(scnt, 2ULL);
  ASSERT_EQ_U64(sres[0].id, 2ULL);

  nbase_close(rec);
  test_rm_rf(dir);
}

static void test_wal_checkpoint_io_fault_preserves_wal_and_recovers(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.seed = 9091ULL;

  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  float v4[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  nbase_meta_field_t f_init = {"stage", {.type = NBASE_META_STRING, .as = {.str = "base"}}};
  ASSERT_STATUS(nbase_set_meta(db, 1ULL, &f_init, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &f_init, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "baseline doc one"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "baseline doc two"), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  /* Mutate vectors, metadata, and text in WAL after baseline checkpoint. */
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, dim), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 4ULL, v4, dim), NBASE_OK);
  nbase_meta_field_t f_new = {"stage", {.type = NBASE_META_STRING, .as = {.str = "updated"}}};
  ASSERT_STATUS(nbase_set_meta(db, 3ULL, &f_new, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_update_meta(db, 1ULL, &f_new, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 3ULL, "updated doc three"), NBASE_OK);
  ASSERT_STATUS(nbase_delete_text(db, 2ULL), NBASE_OK);
  ASSERT_STATUS(nbase_delete_meta(db, 2ULL), NBASE_OK);
  ASSERT_STATUS(nbase_delete(db, 2ULL), NBASE_OK);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st_wal_before;
  ASSERT_TRUE(stat(wal_path, &st_wal_before) == 0);
  ASSERT_TRUE(st_wal_before.st_size > 64L);

  /* 1. Fail at vectors.nbv.tmp -> checkpoint returns NBASE_ERR_IO and keeps WAL intact. */
  char vec_tmp[300];
  snprintf(vec_tmp, sizeof(vec_tmp), "%s/vectors.nbv.tmp", dir);
  ASSERT_TRUE(mkdir(vec_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(vec_tmp) == 0);

  struct stat st_wal_after_vfail;
  ASSERT_TRUE(stat(wal_path, &st_wal_after_vfail) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_after_vfail.st_size, (int64_t)st_wal_before.st_size);

  /* 2. Fail mid-checkpoint at meta.nbm.tmp AFTER vectors.nbv and hnsw.nbi were updated. */
  char meta_tmp[300];
  snprintf(meta_tmp, sizeof(meta_tmp), "%s/meta.nbm.tmp", dir);
  ASSERT_TRUE(mkdir(meta_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(meta_tmp) == 0);

  struct stat st_wal_after_mfail;
  ASSERT_TRUE(stat(wal_path, &st_wal_after_mfail) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_after_mfail.st_size, (int64_t)st_wal_before.st_size);

  /* Simulate crash before another checkpoint; idempotent WAL replay must recover cleanly. */
  nbase_close(db);

  nbase_db_t *rec = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &rec), NBASE_OK);
  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(rec, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 3ULL);
  ASSERT_TRUE(nbase_contains(rec, 1ULL));
  ASSERT_TRUE(!nbase_contains(rec, 2ULL));
  ASSERT_TRUE(nbase_contains(rec, 3ULL));
  ASSERT_TRUE(nbase_contains(rec, 4ULL));

  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(rec, 1ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "updated") == 0);
  ASSERT_STATUS(nbase_get_meta(rec, 3ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "updated") == 0);
  ASSERT_STATUS(nbase_get_meta(rec, 2ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_ERR_NOT_FOUND);

  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_get_text(rec, 3ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "updated doc three") == 0);
  ASSERT_STATUS(nbase_get_text(rec, 2ULL, tbuf, sizeof(tbuf), &tlen), NBASE_ERR_NOT_FOUND);

  /* Subsequent checkpoint succeeds and truncates WAL back to 64-byte header. */
  ASSERT_STATUS(nbase_wal_checkpoint(rec), NBASE_OK);
  struct stat st_wal_ckpt;
  ASSERT_TRUE(stat(wal_path, &st_wal_ckpt) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_ckpt.st_size, 64L);

  nbase_close(rec);
  test_rm_rf(dir);
}

static uint64_t read_wal_header_next_seq(const char *wal_path) {
  FILE *fp = fopen(wal_path, "rb");
  if (!fp) {
    return 0ULL;
  }
  uint8_t hdr[28];
  size_t n = fread(hdr, 1U, sizeof(hdr), fp);
  fclose(fp);
  if (n != sizeof(hdr)) {
    return 0ULL;
  }
  uint64_t next_seq = 0ULL;
  memcpy(&next_seq, hdr + 16U, sizeof(next_seq));
  return next_seq;
}

static void test_wal_save_without_handle_resets_superseded_wal(void) {
  char dir[256];
  char backup_dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  ASSERT_TRUE(test_make_tmpdir(backup_dir, sizeof(backup_dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 2025ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v1_snap[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  float v3[4] = {0.0f, 0.0f, 0.0f, 1.0f};

  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  nbase_meta_field_t mf1 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "initial"}}};
  ASSERT_STATUS(nbase_set_meta(db, 1ULL, &mf1, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "wal initial"), NBASE_OK);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_OK);

  char wal_path[300];
  char backup_wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  snprintf(backup_wal_path, sizeof(backup_wal_path), "%s/wal.nbw", backup_dir);

  uint64_t next_seq_ckpt = read_wal_header_next_seq(wal_path);
  ASSERT_TRUE(next_seq_ckpt > 1ULL);

  /* Append uncheckpointed WAL mutations, then verify nbase_save on an active WAL
   * handle writing to a separate backup dir does not touch or create wal.nbw. */
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  nbase_meta_field_t mf2 = {"tag", {.type = NBASE_META_STRING, .as = {.str = "wal2"}}};
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &mf2, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "wal two"), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "wal overwritten"), NBASE_OK);
  ASSERT_STATUS(nbase_save(db, backup_dir), NBASE_OK);

  struct stat st_buf;
  ASSERT_TRUE(stat(backup_wal_path, &st_buf) != 0);
  ASSERT_TRUE(stat(wal_path, &st_buf) == 0);
  ASSERT_TRUE(st_buf.st_size > 64L);
  nbase_close(db);

  /* Open without WAL handle, overwrite/clear/delete replayed items, and save back to dir. */
  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open(dir, &reopened), NBASE_OK);
  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(reopened, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 2ULL);

  ASSERT_STATUS(nbase_upsert(reopened, 1ULL, v1_snap, dim), NBASE_OK);
  nbase_meta_field_t mf1_snap = {"tag", {.type = NBASE_META_STRING, .as = {.str = "snapshot"}}};
  ASSERT_STATUS(nbase_set_meta(reopened, 1ULL, &mf1_snap, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_delete_text(reopened, 1ULL), NBASE_OK);
  ASSERT_STATUS(nbase_delete(reopened, 2ULL), NBASE_OK);

  ASSERT_STATUS(nbase_save(reopened, dir), NBASE_OK);
  nbase_close(reopened);

  ASSERT_TRUE(stat(wal_path, &st_buf) == 0);
  ASSERT_EQ_I64((int64_t)st_buf.st_size, 64L);
  ASSERT_EQ_U64(read_wal_header_next_seq(wal_path), next_seq_ckpt);

  /* Reopening with WAL must not replay superseded frames over newer snapshot updates. */
  nbase_db_t *after_save = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &after_save), NBASE_OK);
  ASSERT_STATUS(nbase_stats(after_save, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 1ULL);
  ASSERT_TRUE(nbase_contains(after_save, 1ULL));
  ASSERT_TRUE(!nbase_contains(after_save, 2ULL));

  float got_v1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_get(after_save, 1ULL, got_v1, dim), NBASE_OK);
  ASSERT_TRUE(fabsf(got_v1[0]) < 1e-6f && fabsf(got_v1[2] - 1.0f) < 1e-6f);

  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(after_save, 1ULL, "tag", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "snapshot") == 0);

  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_get_text(after_save, 1ULL, tbuf, sizeof(tbuf), &tlen), NBASE_ERR_NOT_FOUND);

  /* New WAL mutations append cleanly after reset and replay on next open. */
  ASSERT_STATUS(nbase_add(after_save, 3ULL, v3, dim), NBASE_OK);
  nbase_close(after_save);

  nbase_db_t *final_db = NULL;
  ASSERT_STATUS(nbase_open(dir, &final_db), NBASE_OK);
  ASSERT_STATUS(nbase_stats(final_db, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 2ULL);
  ASSERT_TRUE(nbase_contains(final_db, 1ULL));
  ASSERT_TRUE(nbase_contains(final_db, 3ULL));
  ASSERT_TRUE(!nbase_contains(final_db, 2ULL));
  nbase_close(final_db);

  test_rm_rf(dir);
  test_rm_rf(backup_dir);
}

static void test_wal_save_io_fault_preserves_uncheckpointed_wal(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 31337ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  float v3[4] = {0.0f, 0.0f, 1.0f, 0.0f};
  nbase_meta_field_t f_base = {"stage", {.type = NBASE_META_STRING, .as = {.str = "base"}}};
  nbase_meta_field_t f_wal = {"stage", {.type = NBASE_META_STRING, .as = {.str = "wal"}}};
  nbase_meta_field_t f_snap = {"stage", {.type = NBASE_META_STRING, .as = {.str = "snap"}}};

  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 1ULL, &f_base, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 1ULL, "base doc"), NBASE_OK);
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  /* Append uncheckpointed WAL entries and close without checkpoint. */
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(db, 2ULL, &f_wal, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "wal doc two"), NBASE_OK);
  nbase_close(db);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st_wal_before;
  ASSERT_TRUE(stat(wal_path, &st_wal_before) == 0);
  ASSERT_TRUE(st_wal_before.st_size > 64L);

  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open(dir, &reopened), NBASE_OK);
  ASSERT_STATUS(nbase_add(reopened, 3ULL, v3, dim), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(reopened, 3ULL, &f_snap, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(reopened, 3ULL, "snap doc three"), NBASE_OK);

  /* 1. Fail at vectors.nbv.tmp -> nbase_save returns NBASE_ERR_IO without resetting WAL. */
  char vec_tmp[300];
  snprintf(vec_tmp, sizeof(vec_tmp), "%s/vectors.nbv.tmp", dir);
  ASSERT_TRUE(mkdir(vec_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_save(reopened, dir), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(vec_tmp) == 0);

  struct stat st_wal_after;
  ASSERT_TRUE(stat(wal_path, &st_wal_after) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_after.st_size, (int64_t)st_wal_before.st_size);

  /* 2. Fail mid-save at meta.nbm.tmp -> WAL still remains intact for recovery. */
  char meta_tmp[300];
  snprintf(meta_tmp, sizeof(meta_tmp), "%s/meta.nbm.tmp", dir);
  ASSERT_TRUE(mkdir(meta_tmp, 0755) == 0);
  ASSERT_STATUS(nbase_save(reopened, dir), NBASE_ERR_IO);
  ASSERT_TRUE(rmdir(meta_tmp) == 0);

  ASSERT_TRUE(stat(wal_path, &st_wal_after) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_after.st_size, (int64_t)st_wal_before.st_size);
  nbase_close(reopened);

  /* Reopen recovers ID 2's metadata and text from the preserved WAL. */
  nbase_db_t *recovered = NULL;
  ASSERT_STATUS(nbase_open(dir, &recovered), NBASE_OK);
  ASSERT_TRUE(nbase_contains(recovered, 1ULL));
  ASSERT_TRUE(nbase_contains(recovered, 2ULL));

  nbase_meta_value_t mv;
  char sbuf[32];
  ASSERT_STATUS(nbase_get_meta(recovered, 2ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "wal") == 0);

  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_get_text(recovered, 2ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "wal doc two") == 0);

  /* Complete metadata/text for ID 3 and save cleanly -> now wal.nbw resets to 64 bytes. */
  ASSERT_STATUS(nbase_upsert(recovered, 3ULL, v3, dim), NBASE_OK);
  ASSERT_STATUS(nbase_set_meta(recovered, 3ULL, &f_snap, 1U), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(recovered, 3ULL, "snap doc three"), NBASE_OK);
  ASSERT_STATUS(nbase_save(recovered, dir), NBASE_OK);
  nbase_close(recovered);

  ASSERT_TRUE(stat(wal_path, &st_wal_after) == 0);
  ASSERT_EQ_I64((int64_t)st_wal_after.st_size, 64L);

  nbase_db_t *final_db = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &final_db), NBASE_OK);
  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(final_db, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 3ULL);
  ASSERT_STATUS(nbase_get_meta(final_db, 2ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "wal") == 0);
  ASSERT_STATUS(nbase_get_meta(final_db, 3ULL, "stage", &mv, sbuf, sizeof(sbuf)), NBASE_OK);
  ASSERT_TRUE(strcmp(mv.as.str, "snap") == 0);
  ASSERT_STATUS(nbase_get_text(final_db, 2ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "wal doc two") == 0);
  ASSERT_STATUS(nbase_get_text(final_db, 3ULL, tbuf, sizeof(tbuf), &tlen), NBASE_OK);
  ASSERT_TRUE(strcmp(tbuf, "snap doc three") == 0);
  nbase_close(final_db);

  test_rm_rf(dir);
}

typedef struct wal_stage_ctx {
  uint32_t calls;
  bool saw_stage1;
  bool saw_stage2;
} wal_stage_ctx_t;

static void wal_test_stage_cb(const char *stage, void *ctx) {
  wal_stage_ctx_t *s = (wal_stage_ctx_t *)ctx;
  if (!s || !stage) {
    return;
  }
  s->calls++;
  if (strstr(stage, "1/4") != NULL) {
    s->saw_stage1 = true;
  }
  if (strstr(stage, "2/4") != NULL) {
    s->saw_stage2 = true;
  }
}

static void test_wal_open_fast_deferred_hnsw_and_stage_cb(void) {
  const char *dir = "/tmp/nbase_test_wal_fast";
  test_rm_rf(dir);
  const uint32_t dim = 1024U;
  const uint32_t n_unique = 16U;
  const uint32_t reps = 66U; /* 66 * 16 * 4KiB > 4 MiB WAL */

  nbase_config_t cfg = nbase_config_default(dim);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float *vecs = calloc((size_t)n_unique * dim, sizeof(float));
  uint64_t *ids = calloc(n_unique, sizeof(uint64_t));
  ASSERT_TRUE(vecs != NULL && ids != NULL);
  for (uint32_t i = 0U; i < n_unique; i++) {
    ids[i] = (uint64_t)i + 1ULL;
    vecs[(size_t)i * dim + (size_t)i] = 1.0f;
  }

  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);
  /* Checkpoint 4 base vectors so snapshot hnsw.nbi exists cleanly, then add < 4 MiB WAL */
  ASSERT_STATUS(nbase_upsert_batch(db, ids, vecs, 4U, dim, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_OK);
  ASSERT_STATUS(nbase_upsert_batch(db, ids, vecs, 8U, dim, 2U), NBASE_OK);
  nbase_close(db);
  db = NULL;

  bool needs_rebuild = true;
  ASSERT_STATUS(nbase_open_wal_fast(dir, &db, &needs_rebuild), NBASE_OK);
  ASSERT_TRUE(!needs_rebuild);

  /* 2. Append >= 4 MiB of uncheckpointed WAL frames across the 16 unique IDs */
  for (uint32_t r = 0U; r < reps; r++) {
    ASSERT_STATUS(nbase_upsert_batch(db, ids, vecs, n_unique, dim, 2U), NBASE_OK);
  }
  nbase_close(db);
  db = NULL;

  char wal_path[128];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st_wal;
  ASSERT_TRUE(stat(wal_path, &st_wal) == 0);
  ASSERT_TRUE(st_wal.st_size >= (off_t)(4U * 1024U * 1024U));

  /* 3. Verify nbase_open_wal_fast invokes startup stage callback & defers HNSW rebuild */
  wal_stage_ctx_t sctx = {0U, false, false};
  nbase_set_startup_stage_cb(wal_test_stage_cb, &sctx);
  needs_rebuild = false;
  ASSERT_STATUS(nbase_open_wal_fast(dir, &db, &needs_rebuild), NBASE_OK);
  nbase_set_startup_stage_cb(NULL, NULL);

  ASSERT_TRUE(sctx.calls >= 1U && sctx.saw_stage2 && !sctx.saw_stage1);
  ASSERT_TRUE(needs_rebuild);
  uint64_t cnt = 0ULL;
  ASSERT_STATUS(nbase_count(db, NULL, &cnt), NBASE_OK);
  ASSERT_EQ_U64(cnt, (uint64_t)n_unique);

  nbase_stats_t st_before;
  ASSERT_STATUS(nbase_stats(db, &st_before), NBASE_OK);
  ASSERT_EQ_U64(st_before.active_vectors, (uint64_t)n_unique);
  ASSERT_TRUE(st_before.hnsw_active_nodes < n_unique);

  /* Exact search still works immediately before HNSW rebuild completes */
  float *q = calloc(dim, sizeof(float));
  ASSERT_TRUE(q != NULL);
  q[n_unique - 1U] = 1.0f;
  nbase_search_opts_t opts = nbase_search_opts_default();
  opts.mode = NBASE_SEARCH_EXACT;
  nbase_result_t hits[4];
  uint32_t hcount = 0U;
  ASSERT_STATUS(nbase_search(db, q, dim, 1U, &opts, hits, &hcount), NBASE_OK);
  ASSERT_EQ_U64(hcount, 1ULL);
  ASSERT_EQ_U64(hits[0].id, (uint64_t)n_unique);

  /* 4. Background-style HNSW rebuild + checkpoint clears deferred state on reopen */
  ASSERT_STATUS(nbase_rebuild_hnsw_mt(db, 2U), NBASE_OK);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_OK);
  nbase_close(db);
  db = NULL;

  needs_rebuild = true;
  ASSERT_STATUS(nbase_open_wal_fast(dir, &db, &needs_rebuild), NBASE_OK);
  ASSERT_TRUE(!needs_rebuild);
  nbase_stats_t st_after;
  ASSERT_STATUS(nbase_stats(db, &st_after), NBASE_OK);
  ASSERT_EQ_U64(st_after.hnsw_active_nodes, (uint64_t)n_unique);

  opts.mode = NBASE_SEARCH_HNSW;
  hcount = 0U;
  ASSERT_STATUS(nbase_search(db, q, dim, 1U, &opts, hits, &hcount), NBASE_OK);
  ASSERT_EQ_U64(hcount, 1ULL);
  ASSERT_EQ_U64(hits[0].id, (uint64_t)n_unique);

  nbase_close(db);
  free(q);
  free(vecs);
  free(ids);
  test_rm_rf(dir);
}

static void test_wal_partial_tail_truncation_and_append(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  float v1[4] = {1, 0, 0, 0};
  float v2[4] = {0, 1, 0, 0};
  float v3[4] = {0, 0, 1, 0};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  nbase_close(db);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st_clean;
  ASSERT_EQ_I64(stat(wal_path, &st_clean), 0);

  FILE *fp = fopen(wal_path, "ab");
  ASSERT_TRUE(fp != NULL);
  const uint8_t partial_garbage[9] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99};
  ASSERT_EQ_U64(fwrite(partial_garbage, 1U, sizeof(partial_garbage), fp), sizeof(partial_garbage));
  fclose(fp);

  db = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &db), NBASE_OK);
  struct stat st_repaired;
  ASSERT_EQ_I64(stat(wal_path, &st_repaired), 0);
  ASSERT_EQ_I64((int64_t)st_repaired.st_size, (int64_t)st_clean.st_size);

  ASSERT_STATUS(nbase_add(db, 3ULL, v3, dim), NBASE_OK);
  nbase_close(db);

  db = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &db), NBASE_OK);
  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(db, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 3ULL);
  ASSERT_TRUE(nbase_contains(db, 1ULL) && nbase_contains(db, 2ULL) && nbase_contains(db, 3ULL));
  nbase_close(db);
  test_rm_rf(dir);
}

static void test_wal_checkpoint_disk_headroom_guard(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  const uint32_t dim = 4U;
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.seed = 9001ULL;
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);

  float v1[4] = {1, 0, 0, 0};
  float v2[4] = {0, 1, 0, 0};
  float v3[4] = {0, 0, 1, 0};
  ASSERT_STATUS(nbase_add(db, 1ULL, v1, dim), NBASE_OK);
  ASSERT_STATUS(nbase_wal_enable(db, dir), NBASE_OK);

  ASSERT_STATUS(nbase_add(db, 2ULL, v2, dim), NBASE_OK);
  ASSERT_STATUS(nbase_add(db, 3ULL, v3, dim), NBASE_OK);
  ASSERT_STATUS(nbase_set_text(db, 2ULL, "wal headroom check"), NBASE_OK);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st_wal_before;
  ASSERT_EQ_I64(stat(wal_path, &st_wal_before), 0);
  ASSERT_TRUE(st_wal_before.st_size > 64L);

  /* Low disk headroom: checkpoint MUST fail fast without truncating WAL or creating .tmp files. */
  nbase_test_set_disk_free_override(true, 1024ULL);
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_ERR_IO);
  nbase_test_set_disk_free_override(false, 0ULL);

  struct stat st_wal_after;
  ASSERT_EQ_I64(stat(wal_path, &st_wal_after), 0);
  ASSERT_EQ_I64((int64_t)st_wal_after.st_size, (int64_t)st_wal_before.st_size);

  char vtmp[300], htmp[300], mtmp[300], btmp[300];
  snprintf(vtmp, sizeof(vtmp), "%s/vectors.nbv.tmp", dir);
  snprintf(htmp, sizeof(htmp), "%s/hnsw.nbi.tmp", dir);
  snprintf(mtmp, sizeof(mtmp), "%s/meta.nbm.tmp", dir);
  snprintf(btmp, sizeof(btmp), "%s/bm25.nbbm.tmp", dir);
  struct stat st_chk;
  ASSERT_TRUE(stat(vtmp, &st_chk) != 0);
  ASSERT_TRUE(stat(htmp, &st_chk) != 0);
  ASSERT_TRUE(stat(mtmp, &st_chk) != 0);
  ASSERT_TRUE(stat(btmp, &st_chk) != 0);

  /* With normal headroom, checkpoint succeeds and resets WAL to its 64-byte header. */
  ASSERT_STATUS(nbase_wal_checkpoint(db), NBASE_OK);
  struct stat st_wal_ckpt;
  ASSERT_EQ_I64(stat(wal_path, &st_wal_ckpt), 0);
  ASSERT_EQ_I64((int64_t)st_wal_ckpt.st_size, 64L);
  nbase_close(db);

  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open_wal(dir, &reopened), NBASE_OK);
  nbase_stats_t stats;
  ASSERT_STATUS(nbase_stats(reopened, &stats), NBASE_OK);
  ASSERT_EQ_U64(stats.active_vectors, 3ULL);
  ASSERT_TRUE(nbase_contains(reopened, 1ULL) && nbase_contains(reopened, 2ULL) && nbase_contains(reopened, 3ULL));
  nbase_close(reopened);
  test_rm_rf(dir);
}

static void test_wal_batch_append_rollback_on_failure(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);

  nbase_wal_t *wal = NULL;
  ASSERT_STATUS(nbase_wal_open(wal_path, &wal), NBASE_OK);

  /* Seed one valid vector frame so rollback preserves existing content. */
  float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  ASSERT_STATUS(nbase_wal_append_vec(wal, NBASE_WAL_OP_ADD, 1ULL, v1, 4U), NBASE_OK);
  struct stat st_base;
  ASSERT_EQ_I64(stat(wal_path, &st_base), 0);

  /* Meta batch: item 0 is valid, item 1 has an empty key -> must roll back item 0. */
  nbase_meta_field_t good_field = {"tag", {.type = NBASE_META_STRING, .as = {.str = "ok"}}};
  nbase_meta_field_t bad_field = {"", {.type = NBASE_META_STRING, .as = {.str = "bad"}}};
  nbase_meta_batch_item_t meta_items[2] = {
      {.id = 1ULL, .fields = &good_field, .field_count = 1U},
      {.id = 2ULL, .fields = &bad_field, .field_count = 1U},
  };
  ASSERT_STATUS(
      nbase_wal_append_meta_batch(wal, NBASE_WAL_OP_SET_META, meta_items, 2U),
      NBASE_ERR_INVALID_ARG);
  struct stat st_after_meta;
  ASSERT_EQ_I64(stat(wal_path, &st_after_meta), 0);
  ASSERT_EQ_I64((int64_t)st_after_meta.st_size, (int64_t)st_base.st_size);

  /* Text batch: item 0 is valid, item 1 is NULL -> must roll back item 0. */
  uint64_t text_ids[2] = {1ULL, 2ULL};
  const char *texts[2] = {"hello world", NULL};
  ASSERT_STATUS(nbase_wal_append_text_batch(wal, text_ids, texts, 2U), NBASE_ERR_INVALID_ARG);
  struct stat st_after_text;
  ASSERT_EQ_I64(stat(wal_path, &st_after_text), 0);
  ASSERT_EQ_I64((int64_t)st_after_text.st_size, (int64_t)st_base.st_size);

  /* Replay onto a fresh DB must see only the original vector frame (no leaked meta/text). */
  nbase_config_t cfg = nbase_config_default(4U);
  nbase_db_t *db = NULL;
  ASSERT_STATUS(nbase_create(&cfg, &db), NBASE_OK);
  uint64_t applied = 0ULL;
  ASSERT_STATUS(nbase_wal_replay(wal, db, &applied), NBASE_OK);
  ASSERT_EQ_U64(applied, 1ULL);
  ASSERT_TRUE(nbase_contains(db, 1ULL));

  nbase_meta_value_t mv;
  char mbuf[64];
  ASSERT_STATUS(nbase_get_meta(db, 1ULL, "tag", &mv, mbuf, sizeof(mbuf)), NBASE_ERR_NOT_FOUND);
  char tbuf[64];
  size_t tlen = 0U;
  ASSERT_STATUS(nbase_get_text(db, 1ULL, tbuf, sizeof(tbuf), &tlen), NBASE_ERR_NOT_FOUND);

  nbase_close(db);
  nbase_wal_close(wal);
  test_rm_rf(dir);
}

void test_wal_run(void) {
  RUN_TEST(test_wal_enable_add_upsert_delete_meta_and_crash_recovery);
  RUN_TEST(test_wal_torn_tail_truncation_and_checkpoint);
  RUN_TEST(test_wal_batch_meta_and_text_crash_recovery);
  RUN_TEST(test_wal_fuzz_truncation_and_crc_recovery);
  RUN_TEST(test_wal_delete_batch_filter_compact_and_meta_text_delete_recovery);
  RUN_TEST(test_wal_checkpoint_io_fault_preserves_wal_and_recovers);
  RUN_TEST(test_wal_save_without_handle_resets_superseded_wal);
  RUN_TEST(test_wal_save_io_fault_preserves_uncheckpointed_wal);
  RUN_TEST(test_wal_open_fast_deferred_hnsw_and_stage_cb);
  RUN_TEST(test_wal_partial_tail_truncation_and_append);
  RUN_TEST(test_wal_checkpoint_disk_headroom_guard);
  RUN_TEST(test_wal_batch_append_rollback_on_failure);
}
