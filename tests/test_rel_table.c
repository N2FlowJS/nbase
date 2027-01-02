#include "test_common.h"
#include "nbase_internal.h"
#include "rel_table.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void test_rel_table_crud_cas_atomic_inc(void) {
  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(NULL, &tbl), NBASE_OK);
  ASSERT_TRUE(tbl != NULL);

  int64_t t0 = 1000000LL;
  bool created = false;

  /* 1. if_absent insert */
  nbase_meta_field_t f1[3];
  memset(f1, 0, sizeof(f1));
  f1[0].key = "status";
  f1[0].value.type = NBASE_META_STRING;
  f1[0].value.as.str = "open";
  f1[1].key = "version";
  f1[1].value.type = NBASE_META_INT64;
  f1[1].value.as.i64 = 1LL;
  f1[2].key = "score";
  f1[2].value.type = NBASE_META_DOUBLE;
  f1[2].value.as.f64 = 1.5;

  nbase_rel_upsert_opts_t opts;
  memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = 0LL;
  opts.if_absent = true;

  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "user:1", f1, 3U, &opts, t0, &created), NBASE_OK);
  ASSERT_TRUE(created);

  /* Duplicate insert with if_absent must fail with NBASE_ERR_ALREADY_EXISTS */
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "user:1", f1, 3U, &opts, t0 + 10LL, &created), NBASE_ERR_ALREADY_EXISTS);

  /* 2. CAS if_match failure then success + atomic_inc */
  memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = -1LL;
  opts.if_match_key = "version";
  opts.if_match_val.type = NBASE_META_INT64;
  opts.if_match_val.as.i64 = 99LL;

  nbase_meta_field_t f_upd[1];
  memset(f_upd, 0, sizeof(f_upd));
  f_upd[0].key = "status";
  f_upd[0].value.type = NBASE_META_STRING;
  f_upd[0].value.as.str = "closed";

  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "user:1", f_upd, 1U, &opts, t0 + 20LL, &created), NBASE_ERR_ALREADY_EXISTS);

  opts.if_match_val.as.i64 = 1LL;
  nbase_meta_field_t inc[2];
  memset(inc, 0, sizeof(inc));
  inc[0].key = "version";
  inc[0].value.type = NBASE_META_INT64;
  inc[0].value.as.i64 = 1LL;
  inc[1].key = "score";
  inc[1].value.type = NBASE_META_DOUBLE;
  inc[1].value.as.f64 = 2.5;
  opts.inc_fields = inc;
  opts.inc_count = 2U;

  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "user:1", f_upd, 1U, &opts, t0 + 30LL, &created), NBASE_OK);
  ASSERT_TRUE(!created);

  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "user:1", t0 + 40LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.created_ms, t0);
  ASSERT_EQ_I64(row.updated_ms, t0 + 30LL);
  ASSERT_EQ_U64(row.field_count, 3U);

  bool saw_status = false, saw_ver = false, saw_score = false;
  for (uint32_t i = 0U; i < row.field_count; i++) {
    if (strcmp(row.fields[i].key, "status") == 0) {
      ASSERT_EQ_I64(row.fields[i].value.type, NBASE_META_STRING);
      ASSERT_TRUE(strcmp(row.fields[i].value.as.str, "closed") == 0);
      saw_status = true;
    } else if (strcmp(row.fields[i].key, "version") == 0) {
      ASSERT_EQ_I64(row.fields[i].value.type, NBASE_META_INT64);
      ASSERT_EQ_I64(row.fields[i].value.as.i64, 2LL);
      saw_ver = true;
    } else if (strcmp(row.fields[i].key, "score") == 0) {
      ASSERT_EQ_I64(row.fields[i].value.type, NBASE_META_DOUBLE);
      ASSERT_NEAR(row.fields[i].value.as.f64, 4.0, 1e-9, 1e-9);
      saw_score = true;
    }
  }
  ASSERT_TRUE(saw_status && saw_ver && saw_score);
  nbase_rel_row_free(&row);

  /* 3. replace_all replaces previous fields instead of merging */
  memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = -1LL;
  opts.replace_all = true;
  nbase_meta_field_t f_rep[1];
  memset(f_rep, 0, sizeof(f_rep));
  f_rep[0].key = "only";
  f_rep[0].value.type = NBASE_META_BOOL;
  f_rep[0].value.as.b = true;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "user:1", f_rep, 1U, &opts, t0 + 50LL, &created), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "user:1", t0 + 60LL, &row), NBASE_OK);
  ASSERT_EQ_U64(row.field_count, 1U);
  ASSERT_TRUE(strcmp(row.fields[0].key, "only") == 0 && row.fields[0].value.as.b);
  nbase_rel_row_free(&row);

  /* 4. Delete row and verify NOT_FOUND */
  ASSERT_STATUS(nbase_rel_table_delete(tbl, "user:1", t0 + 70LL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "user:1", t0 + 80LL, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_delete(tbl, "user:1", t0 + 90LL), NBASE_ERR_NOT_FOUND);

  nbase_rel_table_close(tbl);
}

static void test_rel_table_ttl_and_sweep(void) {
  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(NULL, &tbl), NBASE_OK);

  int64_t t0 = 5000000LL;
  nbase_rel_upsert_opts_t opts;
  memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = 5LL;

  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "token";
  f[0].value.type = NBASE_META_STRING;
  f[0].value.as.str = "abc";

  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "sess:1", f, 1U, &opts, t0, NULL), NBASE_OK);
  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "sess:1", t0 + 4999LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.expires_at_ms, t0 + 5000LL);
  nbase_rel_row_free(&row);

  /* Keep existing TTL when ttl_sec == -1 */
  opts.ttl_sec = -1LL;
  f[0].value.as.str = "def";
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "sess:1", f, 1U, &opts, t0 + 1000LL, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "sess:1", t0 + 1000LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.expires_at_ms, t0 + 5000LL);
  nbase_rel_row_free(&row);

  /* At expiry: invisible to get & insertable again with if_absent */
  ASSERT_STATUS(nbase_rel_table_get(tbl, "sess:1", t0 + 5000LL, &row), NBASE_ERR_NOT_FOUND);
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t0 + 5000LL, &st);
  ASSERT_EQ_U64(st.active_rows, 0ULL);

  opts.if_absent = true;
  opts.ttl_sec = 0LL; /* persistent */
  bool created = false;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "sess:1", f, 1U, &opts, t0 + 5001LL, &created), NBASE_OK);
  ASSERT_TRUE(created);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "sess:1", t0 + 9999999LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.expires_at_ms, 0LL);
  nbase_rel_row_free(&row);

  /* Insert 20 short-lived rows and verify sweep cleans them up */
  opts.if_absent = false;
  opts.ttl_sec = 2LL;
  for (int i = 0; i < 20; i++) {
    char pk[32];
    snprintf(pk, sizeof(pk), "ephem:%d", i);
    ASSERT_STATUS(nbase_rel_table_upsert(tbl, pk, f, 1U, &opts, t0, NULL), NBASE_OK);
  }
  uint32_t swept = nbase_rel_table_sweep_expired(tbl, t0 + 3000LL, 0U);
  ASSERT_EQ_U64(swept, 20ULL);
  nbase_rel_table_stats(tbl, t0 + 3000LL, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);

  nbase_rel_table_close(tbl);
}

static void test_rel_table_query_rehash_and_persistence(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 2000000LL;
  /* Insert 150 rows to exercise hash table auto-rehash & dense slots */
  for (int i = 0; i < 150; i++) {
    char pk[32];
    char role[32];
    snprintf(pk, sizeof(pk), "r_%03d", i);
    snprintf(role, sizeof(role), (i % 2 == 0) ? "admin" : "guest");

    nbase_meta_field_t fields[3];
    memset(fields, 0, sizeof(fields));
    fields[0].key = "role";
    fields[0].value.type = NBASE_META_STRING;
    fields[0].value.as.str = role;
    fields[1].key = "priority";
    fields[1].value.type = NBASE_META_INT64;
    fields[1].value.as.i64 = (int64_t)i;
    fields[2].key = "active";
    fields[2].value.type = NBASE_META_BOOL;
    fields[2].value.as.b = (i >= 100);

    ASSERT_STATUS(nbase_rel_table_upsert(tbl, pk, fields, 3U, NULL, t0 + i, NULL), NBASE_OK);
  }
  /* Delete 20 rows */
  for (int i = 100; i < 120; i++) {
    char pk[32];
    snprintf(pk, sizeof(pk), "r_%03d", i);
    ASSERT_STATUS(nbase_rel_table_delete(tbl, pk, t0 + 500), NBASE_OK);
  }

  /* Query: role == "admin" AND priority >= 120, sorted descending by priority, limit 5 offset 2 */
  nbase_meta_cond_t conds[2];
  memset(conds, 0, sizeof(conds));
  conds[0].key = "role";
  conds[0].op = NBASE_OP_EQ;
  conds[0].value.type = NBASE_META_STRING;
  conds[0].value.as.str = "admin";
  conds[1].key = "priority";
  conds[1].op = NBASE_OP_GTE;
  conds[1].value.type = NBASE_META_INT64;
  conds[1].value.as.i64 = 120LL;
  nbase_meta_filter_t flt = {conds, 2U};

  nbase_rel_row_t *qrows = NULL;
  uint32_t qcnt = 0U;
  uint64_t qtotal = 0ULL;
  ASSERT_STATUS(nbase_rel_table_query(tbl, &flt, "priority", true, 5U, 2U, t0 + 600, &qrows, &qcnt, &qtotal), NBASE_OK);
  /* Evens in 120..149: 15 rows total (148 down to 120); skip 148,146 -> 144,142,140,138,136 */
  ASSERT_EQ_U64(qtotal, 15ULL);
  ASSERT_EQ_U64(qcnt, 5ULL);
  ASSERT_TRUE(strcmp(qrows[0].pk, "r_144") == 0);
  ASSERT_TRUE(strcmp(qrows[4].pk, "r_136") == 0);
  nbase_rel_rows_free(qrows, qcnt);

  /* Close WITHOUT checkpoint and reopen to test WAL replay */
  nbase_rel_table_close(tbl);
  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t0 + 600, &st);
  ASSERT_EQ_U64(st.active_rows, 130ULL);

  nbase_rel_row_t got;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "r_105", t0 + 600, &got), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "r_148", t0 + 600, &got), NBASE_OK);
  nbase_rel_row_free(&got);

  /* Compact (writes snapshot, shrinks tombstones & truncates WAL), close and reopen */
  ASSERT_STATUS(nbase_rel_table_compact(tbl, t0 + 700), NBASE_OK);
  nbase_rel_table_stats(tbl, t0 + 700, &st);
  ASSERT_EQ_U64(st.active_rows, 130ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);
  nbase_rel_table_close(tbl);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats(tbl, t0 + 700, &st);
  ASSERT_EQ_U64(st.active_rows, 130ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "r_000", t0 + 700, &got), NBASE_OK);
  nbase_rel_row_free(&got);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_partial_wal_recovery_and_append(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 3000000LL;
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 1LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0, NULL), NBASE_OK);
  f[0].value.as.i64 = 2LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k2", f, 1U, NULL, t0 + 1, NULL), NBASE_OK);
  nbase_rel_table_close(tbl);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);
  struct stat st_clean;
  ASSERT_EQ_I64(stat(wal_path, &st_clean), 0);

  FILE *fp = fopen(wal_path, "ab");
  ASSERT_TRUE(fp != NULL);
  const uint8_t partial[7] = {0x46, 0x52, 0x42, 0x4E, 0x01, 0x00, 0x00};
  ASSERT_EQ_U64(fwrite(partial, 1U, sizeof(partial), fp), sizeof(partial));
  fclose(fp);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  struct stat st_repaired;
  ASSERT_EQ_I64(stat(wal_path, &st_repaired), 0);
  ASSERT_EQ_I64((int64_t)st_repaired.st_size, (int64_t)st_clean.st_size);

  f[0].value.as.i64 = 3LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k3", f, 1U, NULL, t0 + 2, NULL), NBASE_OK);
  nbase_rel_table_close(tbl);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t0 + 3, &st);
  ASSERT_EQ_U64(st.active_rows, 3ULL);
  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k3", t0 + 3, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 3LL);
  nbase_rel_row_free(&row);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_disk_headroom_guard(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 4000000LL;
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 10LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_checkpoint(tbl), NBASE_OK);

  f[0].value.as.i64 = 20LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k2", f, 1U, NULL, t0 + 1, NULL), NBASE_OK);

  nbase_test_set_disk_free_override(true, 1024ULL);
  ASSERT_STATUS(nbase_rel_table_checkpoint(tbl), NBASE_ERR_IO);
  nbase_test_set_disk_free_override(false, 0ULL);

  char tmp_path[300];
  snprintf(tmp_path, sizeof(tmp_path), "%s/table.nbt.tmp", dir);
  struct stat st_chk;
  ASSERT_TRUE(stat(tmp_path, &st_chk) != 0);

  nbase_rel_table_close(tbl);
  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t0 + 2, &st);
  ASSERT_EQ_U64(st.active_rows, 2ULL); /* k1 from snapshot + k2 preserved in WAL */
  ASSERT_STATUS(nbase_rel_table_checkpoint(tbl), NBASE_OK);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_compact_disk_headroom_guard(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 5000000LL;
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;

  /* Seed snapshot with k1, then mutate in WAL: insert k2, delete k3, expire k_exp. */
  f[0].value.as.i64 = 100LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0, NULL), NBASE_OK);
  f[0].value.as.i64 = 300LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k3", f, 1U, NULL, t0, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_checkpoint(tbl), NBASE_OK);

  char snap_path[300];
  char wal_path[300];
  char tmp_path[300];
  snprintf(snap_path, sizeof(snap_path), "%s/table.nbt", dir);
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);
  snprintf(tmp_path, sizeof(tmp_path), "%s/table.nbt.tmp", dir);

  f[0].value.as.i64 = 200LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k2", f, 1U, NULL, t0 + 1, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_delete(tbl, "k3", t0 + 1), NBASE_OK);
  nbase_rel_upsert_opts_t exp_opts;
  memset(&exp_opts, 0, sizeof(exp_opts));
  exp_opts.ttl_sec = 5;
  f[0].value.as.i64 = 400LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k_exp", f, 1U, &exp_opts, t0 + 2, NULL), NBASE_OK);

  struct stat snap_before;
  struct stat wal_before;
  ASSERT_EQ_I64(stat(snap_path, &snap_before), 0);
  ASSERT_EQ_I64(stat(wal_path, &wal_before), 0);
  ASSERT_TRUE(wal_before.st_size > 0);

  int64_t t_compact = t0 + 10000LL; /* k_exp expired (ttl_sec=5 -> 5000 ms) */
  nbase_test_set_disk_free_override(true, 1024ULL);
  ASSERT_STATUS(nbase_rel_table_compact(tbl, t_compact), NBASE_ERR_IO);
  nbase_test_set_disk_free_override(false, 0ULL);

  /* No leftover .tmp, existing table.nbt and table.nbwt untouched. */
  struct stat tmp_chk;
  struct stat snap_after;
  struct stat wal_after;
  ASSERT_TRUE(stat(tmp_path, &tmp_chk) != 0);
  ASSERT_EQ_I64(stat(snap_path, &snap_after), 0);
  ASSERT_EQ_I64(stat(wal_path, &wal_after), 0);
  ASSERT_EQ_I64((int64_t)snap_after.st_size, (int64_t)snap_before.st_size);
  ASSERT_EQ_I64((int64_t)wal_after.st_size, (int64_t)wal_before.st_size);

  /* In-memory state stays consistent after failed snapshot write. */
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t_compact, &st);
  ASSERT_EQ_U64(st.active_rows, 2ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);
  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k1", t_compact, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 100LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t_compact, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 200LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k3", t_compact, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k_exp", t_compact, &row), NBASE_ERR_NOT_FOUND);

  /* Close & reopen recovers all persisted state from table.nbt + table.nbwt. */
  nbase_rel_table_close(tbl);
  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats(tbl, t_compact, &st);
  ASSERT_EQ_U64(st.active_rows, 2ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k1", t_compact, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 100LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t_compact, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 200LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k3", t_compact, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k_exp", t_compact, &row), NBASE_ERR_NOT_FOUND);

  /* Clean compact succeeds once disk space is restored and truncates WAL. */
  ASSERT_STATUS(nbase_rel_table_compact(tbl, t_compact), NBASE_OK);
  ASSERT_TRUE(stat(tmp_path, &tmp_chk) != 0);
  struct stat wal_final;
  ASSERT_EQ_I64(stat(wal_path, &wal_final), 0);
  ASSERT_TRUE(wal_final.st_size < wal_before.st_size);
  nbase_rel_table_stats(tbl, t_compact, &st);
  ASSERT_EQ_U64(st.active_rows, 2ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);
  nbase_rel_table_close(tbl);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats(tbl, t_compact, &st);
  ASSERT_EQ_U64(st.active_rows, 2ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t_compact, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 200LL);
  nbase_rel_row_free(&row);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_sweep_preserves_rows_on_wal_failure(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 6000000LL;
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;

  f[0].value.as.i64 = 1LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "keep", f, 1U, NULL, t0, NULL), NBASE_OK);

  nbase_rel_upsert_opts_t exp_opts;
  memset(&exp_opts, 0, sizeof(exp_opts));
  exp_opts.ttl_sec = 5;
  f[0].value.as.i64 = 2LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "exp1", f, 1U, &exp_opts, t0, NULL), NBASE_OK);
  f[0].value.as.i64 = 3LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "exp2", f, 1U, &exp_opts, t0, NULL), NBASE_OK);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);
  struct stat wal_before;
  ASSERT_EQ_I64(stat(wal_path, &wal_before), 0);

  int64_t t_exp = t0 + 10000LL;
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t_exp, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.total_slots, 3ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);

  /* Simulate WAL append failure during sweep: expired rows must remain intact in memory. */
  nbase_rel_table_test_set_wal_append_fail(true);
  uint32_t swept = nbase_rel_table_sweep_expired(tbl, t_exp, 0U);
  nbase_rel_table_test_set_wal_append_fail(false);
  ASSERT_EQ_U64(swept, 0ULL);

  struct stat wal_after_fail;
  ASSERT_EQ_I64(stat(wal_path, &wal_after_fail), 0);
  ASSERT_EQ_I64((int64_t)wal_after_fail.st_size, (int64_t)wal_before.st_size);

  nbase_rel_table_stats(tbl, t_exp, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.total_slots, 3ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);

  /* Confirm row slots and hash entries were preserved (still visible before expiry). */
  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp1", t0 + 1000LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 2LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp2", t0 + 1000LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 3LL);
  nbase_rel_row_free(&row);

  /* Once WAL persistence recovers, sweep removes both expired rows and appends tombstones. */
  swept = nbase_rel_table_sweep_expired(tbl, t_exp, 0U);
  ASSERT_EQ_U64(swept, 2ULL);

  struct stat wal_after_ok;
  ASSERT_EQ_I64(stat(wal_path, &wal_after_ok), 0);
  ASSERT_TRUE(wal_after_ok.st_size > wal_before.st_size);

  nbase_rel_table_stats(tbl, t_exp, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.total_slots, 3ULL);
  ASSERT_EQ_U64(st.tombstones, 2ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp1", t0 + 1000LL, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp2", t0 + 1000LL, &row), NBASE_ERR_NOT_FOUND);

  nbase_rel_table_close(tbl);
  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats(tbl, t_exp, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "keep", t_exp, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 1LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp1", t0 + 1000LL, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "exp2", t0 + 1000LL, &row), NBASE_ERR_NOT_FOUND);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_upsert_delete_wal_failure(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);

  int64_t t0 = 7000000LL;
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 10LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0, NULL), NBASE_OK);

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);
  struct stat wal_before;
  ASSERT_EQ_I64(stat(wal_path, &wal_before), 0);

  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, t0 + 1, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);

  /* Simulate WAL append failure for insert, update, and delete. */
  nbase_rel_table_test_set_wal_append_fail(true);
  f[0].value.as.i64 = 20LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k2", f, 1U, NULL, t0 + 2, NULL), NBASE_ERR_IO);
  f[0].value.as.i64 = 99LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0 + 3, NULL), NBASE_ERR_IO);
  ASSERT_STATUS(nbase_rel_table_delete(tbl, "k1", t0 + 4), NBASE_ERR_IO);
  nbase_rel_table_test_set_wal_append_fail(false);

  /* table.nbwt and in-memory state must remain untouched. */
  struct stat wal_after_fail;
  ASSERT_EQ_I64(stat(wal_path, &wal_after_fail), 0);
  ASSERT_EQ_I64((int64_t)wal_after_fail.st_size, (int64_t)wal_before.st_size);

  nbase_rel_table_stats(tbl, t0 + 5, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.tombstones, 0ULL);

  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k1", t0 + 5, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 10LL);
  nbase_rel_row_free(&row);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t0 + 5, &row), NBASE_ERR_NOT_FOUND);

  /* Once WAL writes succeed again, insert, update, and delete commit cleanly. */
  f[0].value.as.i64 = 20LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k2", f, 1U, NULL, t0 + 6, NULL), NBASE_OK);
  f[0].value.as.i64 = 99LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k1", f, 1U, NULL, t0 + 7, NULL), NBASE_OK);
  ASSERT_STATUS(nbase_rel_table_delete(tbl, "k1", t0 + 8), NBASE_OK);

  struct stat wal_after_ok;
  ASSERT_EQ_I64(stat(wal_path, &wal_after_ok), 0);
  ASSERT_TRUE(wal_after_ok.st_size > wal_before.st_size);

  nbase_rel_table_stats(tbl, t0 + 9, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_EQ_U64(st.tombstones, 1ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k1", t0 + 9, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t0 + 9, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 20LL);
  nbase_rel_row_free(&row);

  nbase_rel_table_close(tbl);
  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_table_stats(tbl, t0 + 9, &st);
  ASSERT_EQ_U64(st.active_rows, 1ULL);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k1", t0 + 9, &row), NBASE_ERR_NOT_FOUND);
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k2", t0 + 9, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 20LL);
  nbase_rel_row_free(&row);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_init_wal_failure_cleanup(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));

  char wal_path[300];
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);

  /* Simulated I/O failure during brand-new table.nbwt header write must not leave a corrupt 0B/partial file. */
  nbase_rel_table_test_set_wal_append_fail(true);
  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_ERR_IO);
  ASSERT_TRUE(tbl == NULL);
  nbase_rel_table_test_set_wal_append_fail(false);

  struct stat wal_chk;
  ASSERT_TRUE(stat(wal_path, &wal_chk) != 0);

  /* Subsequent open recovers cleanly without NBASE_ERR_CORRUPT and persists writes. */
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 77LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "k_ok", f, 1U, NULL, 7000000LL, NULL), NBASE_OK);
  nbase_rel_table_close(tbl);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "k_ok", 7000000LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 77LL);
  nbase_rel_row_free(&row);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

static void test_rel_table_ttl_overflow_and_corrupt_empty_snapshot(void) {
  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(NULL, &tbl), NBASE_OK);

  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 1LL;

  nbase_rel_upsert_opts_t opts;
  memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = INT64_MAX;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "ovf1", f, 1U, &opts, 1000000LL, NULL), NBASE_ERR_INVALID_ARG);
  opts.ttl_sec = INT64_MAX / 1000LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "ovf2", f, 1U, &opts, 5000000LL, NULL), NBASE_ERR_INVALID_ARG);

  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, 1000000LL, &st);
  ASSERT_EQ_U64(st.active_rows, 0ULL);
  nbase_rel_table_close(tbl);

  /* Corrupt snapshot with active_rows > 0 and payload_bytes == 0 must fail with NBASE_ERR_CORRUPT. */
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char snap_path[300];
  snprintf(snap_path, sizeof(snap_path), "%s/table.nbt", dir);

#pragma pack(push, 1)
  typedef struct {
    uint8_t magic[8];
    uint32_t version;
    uint32_t reserved;
    uint64_t active_rows;
    uint64_t payload_bytes;
    uint32_t payload_crc32;
    uint32_t header_crc32;
  } bad_snap_hdr_t;
#pragma pack(pop)
  bad_snap_hdr_t bad_hdr;
  memset(&bad_hdr, 0, sizeof(bad_hdr));
  memcpy(bad_hdr.magic, "NBASETB1", 8U);
  bad_hdr.version = 1U;
  bad_hdr.active_rows = 3ULL;
  bad_hdr.payload_bytes = 0ULL;
  bad_hdr.header_crc32 = nbase_crc32(&bad_hdr, sizeof(bad_hdr) - sizeof(uint32_t));

  FILE *fp = fopen(snap_path, "wb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_EQ_U64(fwrite(&bad_hdr, 1U, sizeof(bad_hdr), fp), (uint64_t)sizeof(bad_hdr));
  fclose(fp);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_ERR_CORRUPT);
  ASSERT_TRUE(tbl == NULL);
  test_rm_rf(dir);
}

static void test_rel_table_rejects_oversized_snapshot_and_wal_frame(void) {
  char dir[256];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  char snap_path[300];
  char wal_path[300];
  snprintf(snap_path, sizeof(snap_path), "%s/table.nbt", dir);
  snprintf(wal_path, sizeof(wal_path), "%s/table.nbwt", dir);

#pragma pack(push, 1)
  typedef struct {
    uint8_t magic[8];
    uint32_t version;
    uint32_t reserved;
    uint64_t active_rows;
    uint64_t payload_bytes;
    uint32_t payload_crc32;
    uint32_t header_crc32;
  } test_snap_hdr_t;
  typedef struct {
    uint32_t magic;
    uint32_t op;
    uint32_t payload_len;
    uint32_t crc32;
  } test_wal_frame_hdr_t;
#pragma pack(pop)

  /* 1. Crafted snapshot header declaring 512 MiB payload on a 40-byte file must fail fast. */
  test_snap_hdr_t bad_hdr;
  memset(&bad_hdr, 0, sizeof(bad_hdr));
  memcpy(bad_hdr.magic, "NBASETB1", 8U);
  bad_hdr.version = 1U;
  bad_hdr.active_rows = 1ULL;
  bad_hdr.payload_bytes = 512ULL * 1024ULL * 1024ULL;
  bad_hdr.header_crc32 = nbase_crc32(&bad_hdr, sizeof(bad_hdr) - sizeof(uint32_t));

  FILE *fp = fopen(snap_path, "wb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_EQ_U64(fwrite(&bad_hdr, 1U, sizeof(bad_hdr), fp), (uint64_t)sizeof(bad_hdr));
  fclose(fp);

  nbase_rel_table_t *tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_ERR_CORRUPT);
  ASSERT_TRUE(tbl == NULL);

  /* 2. Empty valid snapshot with trailing garbage byte must be rejected. */
  memset(&bad_hdr, 0, sizeof(bad_hdr));
  memcpy(bad_hdr.magic, "NBASETB1", 8U);
  bad_hdr.version = 1U;
  bad_hdr.active_rows = 0ULL;
  bad_hdr.payload_bytes = 0ULL;
  bad_hdr.header_crc32 = nbase_crc32(&bad_hdr, sizeof(bad_hdr) - sizeof(uint32_t));

  fp = fopen(snap_path, "wb");
  ASSERT_TRUE(fp != NULL);
  ASSERT_EQ_U64(fwrite(&bad_hdr, 1U, sizeof(bad_hdr), fp), (uint64_t)sizeof(bad_hdr));
  const uint8_t extra = 0xAAU;
  ASSERT_EQ_U64(fwrite(&extra, 1U, 1U, fp), 1ULL);
  fclose(fp);

  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_ERR_CORRUPT);
  ASSERT_TRUE(tbl == NULL);
  ASSERT_EQ_I64(remove(snap_path), 0);

  /* 3. Valid table + truncated WAL tail frame declaring 32 MiB must recover safely. */
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  nbase_meta_field_t f[1];
  memset(f, 0, sizeof(f));
  f[0].key = "v";
  f[0].value.type = NBASE_META_INT64;
  f[0].value.as.i64 = 42LL;
  ASSERT_STATUS(nbase_rel_table_upsert(tbl, "ok", f, 1U, NULL, 1000000LL, NULL), NBASE_OK);
  nbase_rel_table_close(tbl);

  struct stat wal_before;
  ASSERT_EQ_I64(stat(wal_path, &wal_before), 0);

  test_wal_frame_hdr_t bogus_fh;
  memset(&bogus_fh, 0, sizeof(bogus_fh));
  bogus_fh.magic = 0x4E425246U; /* "NBRF" */
  bogus_fh.op = 1U;
  bogus_fh.payload_len = 32U * 1024U * 1024U;
  fp = fopen(wal_path, "ab");
  ASSERT_TRUE(fp != NULL);
  ASSERT_EQ_U64(fwrite(&bogus_fh, 1U, sizeof(bogus_fh), fp), (uint64_t)sizeof(bogus_fh));
  fclose(fp);

  tbl = NULL;
  ASSERT_STATUS(nbase_rel_table_open(dir, &tbl), NBASE_OK);
  struct stat wal_after;
  ASSERT_EQ_I64(stat(wal_path, &wal_after), 0);
  ASSERT_EQ_I64((int64_t)wal_after.st_size, (int64_t)wal_before.st_size);

  nbase_rel_row_t row;
  ASSERT_STATUS(nbase_rel_table_get(tbl, "ok", 1000000LL, &row), NBASE_OK);
  ASSERT_EQ_I64(row.fields[0].value.as.i64, 42LL);
  nbase_rel_row_free(&row);
  nbase_rel_table_close(tbl);

  test_rm_rf(dir);
}

void test_rel_table_run(void) {
  RUN_TEST(test_rel_table_crud_cas_atomic_inc);
  RUN_TEST(test_rel_table_ttl_and_sweep);
  RUN_TEST(test_rel_table_query_rehash_and_persistence);
  RUN_TEST(test_rel_table_partial_wal_recovery_and_append);
  RUN_TEST(test_rel_table_disk_headroom_guard);
  RUN_TEST(test_rel_table_compact_disk_headroom_guard);
  RUN_TEST(test_rel_table_sweep_preserves_rows_on_wal_failure);
  RUN_TEST(test_rel_table_upsert_delete_wal_failure);
  RUN_TEST(test_rel_table_init_wal_failure_cleanup);
  RUN_TEST(test_rel_table_ttl_overflow_and_corrupt_empty_snapshot);
  RUN_TEST(test_rel_table_rejects_oversized_snapshot_and_wal_frame);
}
