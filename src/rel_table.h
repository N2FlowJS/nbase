#ifndef NBASE_REL_TABLE_H
#define NBASE_REL_TABLE_H

#include "nbase.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NBASE_REL_PK_MAX 256U
#define NBASE_REL_KEY_MAX 256U

typedef struct nbase_rel_table nbase_rel_table_t;

typedef struct nbase_rel_row {
  char *pk;
  int64_t created_ms;
  int64_t updated_ms;
  int64_t expires_at_ms; /* 0 = persistent */
  nbase_meta_field_t *fields;
  uint32_t field_count;
  char **owned_strs;
  uint32_t owned_str_count;
} nbase_rel_row_t;

typedef struct nbase_rel_upsert_opts {
  int64_t ttl_sec; /* >0: expires in ttl_sec; 0: persistent; <0: keep existing expiry */
  bool if_absent;
  const char *if_match_key;
  nbase_meta_value_t if_match_val;
  const nbase_meta_field_t *inc_fields;
  uint32_t inc_count;
  bool replace_all; /* false = merge supplied fields into existing row */
} nbase_rel_upsert_opts_t;

typedef struct nbase_rel_table_stats {
  uint64_t active_rows;
  uint64_t total_slots;
  uint64_t tombstones;
  uint64_t memory_bytes;
} nbase_rel_table_stats_t;

nbase_status_t nbase_rel_table_open(const char *dir_path, nbase_rel_table_t **out_tbl);
void nbase_rel_table_close(nbase_rel_table_t *tbl);

nbase_status_t nbase_rel_table_upsert(
    nbase_rel_table_t *tbl,
    const char *pk,
    const nbase_meta_field_t *fields,
    uint32_t field_count,
    const nbase_rel_upsert_opts_t *opts,
    int64_t now_ms,
    bool *out_created);

nbase_status_t nbase_rel_table_get(
    nbase_rel_table_t *tbl,
    const char *pk,
    int64_t now_ms,
    nbase_rel_row_t *out_row);

nbase_status_t nbase_rel_table_delete(
    nbase_rel_table_t *tbl,
    const char *pk,
    int64_t now_ms);

nbase_status_t nbase_rel_table_query(
    nbase_rel_table_t *tbl,
    const nbase_meta_filter_t *filter,
    const char *sort_key,
    bool sort_desc,
    uint32_t limit,
    uint32_t offset,
    int64_t now_ms,
    nbase_rel_row_t **out_rows,
    uint32_t *out_count,
    uint64_t *out_total);

void nbase_rel_row_free(nbase_rel_row_t *row);
void nbase_rel_rows_free(nbase_rel_row_t *rows, uint32_t count);

uint32_t nbase_rel_table_sweep_expired(nbase_rel_table_t *tbl, int64_t now_ms, uint32_t max_scan);
nbase_status_t nbase_rel_table_checkpoint(nbase_rel_table_t *tbl);
nbase_status_t nbase_rel_table_compact(nbase_rel_table_t *tbl, int64_t now_ms);
void nbase_rel_table_stats(nbase_rel_table_t *tbl, int64_t now_ms, nbase_rel_table_stats_t *out_stats);
uint64_t nbase_rel_table_memory_bytes(nbase_rel_table_t *tbl);

int64_t nbase_rel_now_ms(void);

/* Internal test hook (thread-local). */
void nbase_rel_table_test_set_wal_append_fail(bool enabled);

#endif /* NBASE_REL_TABLE_H */
