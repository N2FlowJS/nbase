#include "rel_table.h"
#include "nbase_internal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#define REL_PK_MAX 256U
#define REL_SNAP_MAGIC "NBASETB1"
#define REL_WAL_MAGIC "NBASETW1"
#define REL_FORMAT_VER 1U

#define REL_HASH_EMPTY UINT32_MAX
#define REL_HASH_TOMB (UINT32_MAX - 1U)

#define REL_WAL_OP_UPSERT 1U
#define REL_WAL_OP_DELETE 2U

typedef struct rel_stored_field {
  char key[NBASE_REL_KEY_MAX];
  nbase_meta_type_t type;
  int64_t i64;
  double f64;
  bool b;
  char *str;
} rel_stored_field_t;

typedef struct rel_row_slot {
  uint8_t state; /* NBASE_SLOT_EMPTY / ACTIVE / TOMBSTONE */
  char *pk;
  uint64_t hash;
  int64_t created_ms;
  int64_t updated_ms;
  int64_t expires_at_ms;
  rel_stored_field_t *fields;
  uint32_t field_count;
  uint32_t field_cap;
  uint64_t heap_bytes;
} rel_row_slot_t;

struct nbase_rel_table {
  pthread_rwlock_t rwlock;
  rel_row_slot_t *rows;
  uint32_t row_count;
  uint32_t row_cap;
  uint64_t active_rows;
  uint64_t tombstones;
  uint64_t heap_bytes;

  uint32_t *hash_slots;
  uint32_t hash_cap;
  uint32_t hash_used;
  uint32_t hash_tombs;

  uint32_t *free_slots;
  uint32_t free_count;
  uint32_t free_cap;

  uint32_t sweep_cursor;

  char *dir_path;
  char *snap_path;
  char *wal_path;
  int wal_fd;
};

#pragma pack(push, 1)
typedef struct rel_snap_hdr {
  uint8_t magic[8];
  uint32_t version;
  uint32_t reserved;
  uint64_t active_rows;
  uint64_t payload_bytes;
  uint32_t payload_crc32;
  uint32_t header_crc32;
} rel_snap_hdr_t;

typedef struct rel_wal_hdr {
  uint8_t magic[8];
  uint32_t version;
  uint32_t header_crc32;
} rel_wal_hdr_t;

typedef struct rel_wal_frame_hdr {
  uint32_t magic;
  uint32_t op;
  uint32_t payload_len;
  uint32_t crc32;
} rel_wal_frame_hdr_t;
#pragma pack(pop)

#define REL_FRAME_MAGIC 0x4E425246U /* "NBRF" */

int64_t nbase_rel_now_ms(void) {
#ifdef _WIN32
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER uli;
  uli.LowPart = ft.dwLowDateTime;
  uli.HighPart = ft.dwHighDateTime;
  return (int64_t)((uli.QuadPart - 116444736000000000ULL) / 10000ULL);
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
    return (int64_t)time(NULL) * 1000LL;
  }
  return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
#endif
}

static char *rel_strdup(const char *s, size_t *out_len) {
  if (!s) return NULL;
  size_t len = strlen(s);
  char *d = (char *)malloc(len + 1U);
  if (!d) return NULL;
  memcpy(d, s, len + 1U);
  if (out_len) *out_len = len;
  return d;
}

static uint64_t rel_hash_pk(const char *pk) {
  uint64_t h = 14695981039346656037ULL;
  for (const unsigned char *p = (const unsigned char *)pk; *p != '\0'; p++) {
    h ^= (uint64_t)(*p);
    h *= 1099511628211ULL;
  }
  h ^= h >> 33;
  return h ? h : 1ULL;
}

static bool rel_is_expired(const rel_row_slot_t *r, int64_t now_ms) {
  return (r->expires_at_ms > 0LL && now_ms > 0LL && now_ms >= r->expires_at_ms);
}

static void rel_free_fields_array(rel_stored_field_t *fields, uint32_t count) {
  if (!fields) return;
  for (uint32_t i = 0U; i < count; i++) {
    free(fields[i].str);
  }
  free(fields);
}

static uint64_t rel_compute_row_heap_bytes(const char *pk, const rel_stored_field_t *fields, uint32_t count, uint32_t cap) {
  uint64_t b = 0ULL;
  if (pk) b += (uint64_t)strlen(pk) + 1ULL;
  b += (uint64_t)cap * sizeof(rel_stored_field_t);
  for (uint32_t i = 0U; i < count; i++) {
    if (fields[i].type == NBASE_META_STRING && fields[i].str != NULL) {
      b += (uint64_t)strlen(fields[i].str) + 1ULL;
    }
  }
  return b;
}

static void rel_hash_fill_slots(const nbase_rel_table_t *tbl, uint32_t *slots, uint32_t cap) {
  for (uint32_t i = 0U; i < cap; i++) {
    slots[i] = REL_HASH_EMPTY;
  }
  uint32_t mask = cap - 1U;
  for (uint32_t r = 0U; r < tbl->row_count; r++) {
    const rel_row_slot_t *row = &tbl->rows[r];
    if (row->state != NBASE_SLOT_ACTIVE || !row->pk) continue;
    uint32_t pos = (uint32_t)(row->hash & mask);
    while (slots[pos] != REL_HASH_EMPTY) {
      pos = (pos + 1U) & mask;
    }
    slots[pos] = r;
  }
}

static bool rel_hash_rehash(nbase_rel_table_t *tbl, uint32_t new_cap) {
  uint32_t *slots = (uint32_t *)malloc((size_t)new_cap * sizeof(uint32_t));
  if (!slots) return false;
  rel_hash_fill_slots(tbl, slots, new_cap);
  uint32_t used = 0U;
  for (uint32_t r = 0U; r < tbl->row_count; r++) {
    if (tbl->rows[r].state == NBASE_SLOT_ACTIVE && tbl->rows[r].pk) used++;
  }
  free(tbl->hash_slots);
  tbl->hash_slots = slots;
  tbl->hash_cap = new_cap;
  tbl->hash_used = used;
  tbl->hash_tombs = 0U;
  return true;
}

static void rel_hash_rebuild_in_place(nbase_rel_table_t *tbl) {
  if (!tbl->hash_slots || tbl->hash_cap == 0U) return;
  rel_hash_fill_slots(tbl, tbl->hash_slots, tbl->hash_cap);
  uint32_t used = 0U;
  for (uint32_t r = 0U; r < tbl->row_count; r++) {
    if (tbl->rows[r].state == NBASE_SLOT_ACTIVE && tbl->rows[r].pk) used++;
  }
  tbl->hash_used = used;
  tbl->hash_tombs = 0U;
}

static uint32_t rel_hash_find(const nbase_rel_table_t *tbl, const char *pk, uint64_t h, uint32_t *out_insert_pos) {
  if (out_insert_pos) *out_insert_pos = UINT32_MAX;
  if (!tbl->hash_slots || tbl->hash_cap == 0U) return REL_HASH_EMPTY;
  uint32_t mask = tbl->hash_cap - 1U;
  uint32_t pos = (uint32_t)(h & mask);
  uint32_t first_tomb = UINT32_MAX;
  for (uint32_t step = 0U; step < tbl->hash_cap; step++) {
    uint32_t idx = tbl->hash_slots[pos];
    if (idx == REL_HASH_EMPTY) {
      if (out_insert_pos) {
        *out_insert_pos = (first_tomb != UINT32_MAX) ? first_tomb : pos;
      }
      return REL_HASH_EMPTY;
    }
    if (idx == REL_HASH_TOMB) {
      if (first_tomb == UINT32_MAX) first_tomb = pos;
    } else {
      const rel_row_slot_t *row = &tbl->rows[idx];
      if (row->state == NBASE_SLOT_ACTIVE && row->hash == h && row->pk && strcmp(row->pk, pk) == 0) {
        if (out_insert_pos) *out_insert_pos = pos;
        return idx;
      }
    }
    pos = (pos + 1U) & mask;
  }
  return REL_HASH_EMPTY;
}

static bool rel_hash_ensure_capacity(nbase_rel_table_t *tbl) {
  if (tbl->hash_cap == 0U) {
    return rel_hash_rehash(tbl, 64U);
  }
  uint64_t load = (uint64_t)tbl->hash_used + (uint64_t)tbl->hash_tombs + 1ULL;
  if (load * 10ULL >= (uint64_t)tbl->hash_cap * 7ULL) {
    uint32_t next_cap = (tbl->hash_used * 2ULL >= (uint64_t)tbl->hash_cap) ? (tbl->hash_cap * 2U) : tbl->hash_cap;
    if (next_cap < 64U) next_cap = 64U;
    return rel_hash_rehash(tbl, next_cap);
  }
  return true;
}

static int rel_find_field_idx(const rel_stored_field_t *fields, uint32_t count, const char *key) {
  for (uint32_t i = 0U; i < count; i++) {
    if (strcmp(fields[i].key, key) == 0) return (int)i;
  }
  return -1;
}

static bool rel_value_equals(const rel_stored_field_t *f, const nbase_meta_value_t *v) {
  if (!f || !v || f->type != v->type) return false;
  switch (f->type) {
    case NBASE_META_INT64:
      return f->i64 == v->as.i64;
    case NBASE_META_DOUBLE:
      return f->f64 == v->as.f64;
    case NBASE_META_BOOL:
      return f->b == v->as.b;
    case NBASE_META_STRING:
      return (f->str && v->as.str && strcmp(f->str, v->as.str) == 0);
    default:
      return false;
  }
}

static nbase_status_t rel_validate_pk(const char *pk) {
  if (!pk || pk[0] == '\0') return NBASE_ERR_INVALID_ARG;
  if (strlen(pk) >= REL_PK_MAX) return NBASE_ERR_INVALID_ARG;
  return NBASE_OK;
}

static nbase_status_t rel_set_field_in_vec(
    rel_stored_field_t **arr,
    uint32_t *count,
    uint32_t *cap,
    const nbase_meta_field_t *src,
    bool is_inc) {
  if (!src || !src->key || src->key[0] == '\0' || strlen(src->key) >= NBASE_REL_KEY_MAX) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (src->value.type == NBASE_META_DOUBLE && !isfinite(src->value.as.f64)) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (src->value.type == NBASE_META_STRING && !src->value.as.str) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (is_inc && src->value.type != NBASE_META_INT64 && src->value.type != NBASE_META_DOUBLE) {
    return NBASE_ERR_INVALID_ARG;
  }

  int idx = rel_find_field_idx(*arr, *count, src->key);
  if (idx >= 0) {
    rel_stored_field_t *dst = &(*arr)[idx];
    if (is_inc) {
      if (dst->type == NBASE_META_INT64 && src->value.type == NBASE_META_INT64) {
        if ((src->value.as.i64 > 0 && dst->i64 > INT64_MAX - src->value.as.i64) ||
            (src->value.as.i64 < 0 && dst->i64 < INT64_MIN - src->value.as.i64)) {
          return NBASE_ERR_INVALID_ARG;
        }
        dst->i64 += src->value.as.i64;
        return NBASE_OK;
      }
      if (dst->type == NBASE_META_DOUBLE && src->value.type == NBASE_META_DOUBLE) {
        double nv = dst->f64 + src->value.as.f64;
        if (!isfinite(nv)) return NBASE_ERR_INVALID_ARG;
        dst->f64 = nv;
        return NBASE_OK;
      }
      if (dst->type == NBASE_META_INT64 && src->value.type == NBASE_META_DOUBLE) {
        double nv = (double)dst->i64 + src->value.as.f64;
        if (!isfinite(nv)) return NBASE_ERR_INVALID_ARG;
        dst->type = NBASE_META_DOUBLE;
        dst->f64 = nv;
        return NBASE_OK;
      }
      return NBASE_ERR_INVALID_ARG;
    }
    if (src->value.type == NBASE_META_STRING) {
      char *sdup = rel_strdup(src->value.as.str, NULL);
      if (!sdup) return NBASE_ERR_NOMEM;
      free(dst->str);
      dst->str = sdup;
    } else {
      free(dst->str);
      dst->str = NULL;
    }
    dst->type = src->value.type;
    if (dst->type == NBASE_META_INT64) dst->i64 = src->value.as.i64;
    else if (dst->type == NBASE_META_DOUBLE) dst->f64 = src->value.as.f64;
    else if (dst->type == NBASE_META_BOOL) dst->b = src->value.as.b;
    return NBASE_OK;
  }

  if (*count == *cap) {
    uint32_t ncap = (*cap == 0U) ? 4U : (*cap * 2U);
    rel_stored_field_t *narr = (rel_stored_field_t *)realloc(*arr, (size_t)ncap * sizeof(*narr));
    if (!narr) return NBASE_ERR_NOMEM;
    *arr = narr;
    *cap = ncap;
  }
  rel_stored_field_t *dst = &(*arr)[*count];
  memset(dst, 0, sizeof(*dst));
  snprintf(dst->key, sizeof(dst->key), "%s", src->key);
  dst->type = src->value.type;
  if (dst->type == NBASE_META_INT64) dst->i64 = src->value.as.i64;
  else if (dst->type == NBASE_META_DOUBLE) dst->f64 = src->value.as.f64;
  else if (dst->type == NBASE_META_BOOL) dst->b = src->value.as.b;
  else if (dst->type == NBASE_META_STRING) {
    dst->str = rel_strdup(src->value.as.str, NULL);
    if (!dst->str) return NBASE_ERR_NOMEM;
  } else {
    return NBASE_ERR_INVALID_ARG;
  }
  (*count)++;
  return NBASE_OK;
}

static void rel_buf_write_u32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4U); }
static void rel_buf_write_i64(uint8_t *p, int64_t v) { memcpy(p, &v, 8U); }
static void rel_buf_write_f64(uint8_t *p, double v) { memcpy(p, &v, 8U); }

static uint32_t rel_buf_read_u32(const uint8_t *p) { uint32_t v = 0U; memcpy(&v, p, 4U); return v; }
static int64_t rel_buf_read_i64(const uint8_t *p) { int64_t v = 0LL; memcpy(&v, p, 8U); return v; }
static double rel_buf_read_f64(const uint8_t *p) { double v = 0.0; memcpy(&v, p, 8U); return v; }

static size_t rel_row_encoded_size(
    const char *pk,
    int64_t created_ms,
    int64_t updated_ms,
    int64_t expires_at_ms,
    const rel_stored_field_t *fields,
    uint32_t field_count) {
  (void)created_ms;
  (void)updated_ms;
  (void)expires_at_ms;
  size_t pk_len = strlen(pk);
  size_t total = 4U + pk_len + 8U + 8U + 8U + 4U;
  for (uint32_t i = 0U; i < field_count; i++) {
    size_t klen = strlen(fields[i].key);
    total += 4U + klen + 1U;
    if (fields[i].type == NBASE_META_INT64 || fields[i].type == NBASE_META_DOUBLE) total += 8U;
    else if (fields[i].type == NBASE_META_BOOL) total += 1U;
    else total += 4U + (fields[i].str ? strlen(fields[i].str) : 0U);
  }
  return total;
}

static size_t rel_row_encode(
    uint8_t *dst,
    const char *pk,
    int64_t created_ms,
    int64_t updated_ms,
    int64_t expires_at_ms,
    const rel_stored_field_t *fields,
    uint32_t field_count) {
  size_t off = 0U;
  uint32_t pk_len = (uint32_t)strlen(pk);
  rel_buf_write_u32(dst + off, pk_len); off += 4U;
  memcpy(dst + off, pk, pk_len); off += pk_len;
  rel_buf_write_i64(dst + off, created_ms); off += 8U;
  rel_buf_write_i64(dst + off, updated_ms); off += 8U;
  rel_buf_write_i64(dst + off, expires_at_ms); off += 8U;
  rel_buf_write_u32(dst + off, field_count); off += 4U;
  for (uint32_t i = 0U; i < field_count; i++) {
    uint32_t klen = (uint32_t)strlen(fields[i].key);
    rel_buf_write_u32(dst + off, klen); off += 4U;
    memcpy(dst + off, fields[i].key, klen); off += klen;
    dst[off++] = (uint8_t)fields[i].type;
    if (fields[i].type == NBASE_META_INT64) {
      rel_buf_write_i64(dst + off, fields[i].i64); off += 8U;
    } else if (fields[i].type == NBASE_META_DOUBLE) {
      rel_buf_write_f64(dst + off, fields[i].f64); off += 8U;
    } else if (fields[i].type == NBASE_META_BOOL) {
      dst[off++] = fields[i].b ? 1U : 0U;
    } else {
      const char *s = fields[i].str ? fields[i].str : "";
      uint32_t slen = (uint32_t)strlen(s);
      rel_buf_write_u32(dst + off, slen); off += 4U;
      if (slen > 0U) {
        memcpy(dst + off, s, slen); off += slen;
      }
    }
  }
  return off;
}

static nbase_status_t rel_row_decode(
    const uint8_t *buf,
    size_t len,
    size_t *io_off,
    char **out_pk,
    int64_t *out_created,
    int64_t *out_updated,
    int64_t *out_expires,
    rel_stored_field_t **out_fields,
    uint32_t *out_fcnt,
    uint32_t *out_fcap) {
  size_t off = *io_off;
  if (off + 4U > len) return NBASE_ERR_CORRUPT;
  uint32_t pk_len = rel_buf_read_u32(buf + off); off += 4U;
  if (pk_len == 0U || pk_len >= REL_PK_MAX || off + pk_len + 28U > len) return NBASE_ERR_CORRUPT;
  char *pk = (char *)malloc((size_t)pk_len + 1U);
  if (!pk) return NBASE_ERR_NOMEM;
  memcpy(pk, buf + off, pk_len);
  pk[pk_len] = '\0';
  off += pk_len;

  int64_t created_ms = rel_buf_read_i64(buf + off); off += 8U;
  int64_t updated_ms = rel_buf_read_i64(buf + off); off += 8U;
  int64_t expires_ms = rel_buf_read_i64(buf + off); off += 8U;
  uint32_t fcnt = rel_buf_read_u32(buf + off); off += 4U;
  if (fcnt > 4096U) {
    free(pk);
    return NBASE_ERR_CORRUPT;
  }

  rel_stored_field_t *fields = fcnt > 0U ? (rel_stored_field_t *)calloc(fcnt, sizeof(*fields)) : NULL;
  if (fcnt > 0U && !fields) {
    free(pk);
    return NBASE_ERR_NOMEM;
  }
  for (uint32_t i = 0U; i < fcnt; i++) {
    if (off + 5U > len) { free(pk); rel_free_fields_array(fields, i); return NBASE_ERR_CORRUPT; }
    uint32_t klen = rel_buf_read_u32(buf + off); off += 4U;
    if (klen == 0U || klen >= NBASE_REL_KEY_MAX || off + klen + 1U > len) {
      free(pk); rel_free_fields_array(fields, i); return NBASE_ERR_CORRUPT;
    }
    memcpy(fields[i].key, buf + off, klen);
    fields[i].key[klen] = '\0';
    off += klen;
    fields[i].type = (nbase_meta_type_t)buf[off++];
    if (fields[i].type == NBASE_META_INT64) {
      if (off + 8U > len) { free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_CORRUPT; }
      fields[i].i64 = rel_buf_read_i64(buf + off); off += 8U;
    } else if (fields[i].type == NBASE_META_DOUBLE) {
      if (off + 8U > len) { free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_CORRUPT; }
      fields[i].f64 = rel_buf_read_f64(buf + off); off += 8U;
    } else if (fields[i].type == NBASE_META_BOOL) {
      if (off + 1U > len) { free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_CORRUPT; }
      fields[i].b = (buf[off++] != 0U);
    } else if (fields[i].type == NBASE_META_STRING) {
      if (off + 4U > len) { free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_CORRUPT; }
      uint32_t slen = rel_buf_read_u32(buf + off); off += 4U;
      if (slen > (16U * 1024U * 1024U) || off + slen > len) {
        free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_CORRUPT;
      }
      fields[i].str = (char *)malloc((size_t)slen + 1U);
      if (!fields[i].str) { free(pk); rel_free_fields_array(fields, i + 1U); return NBASE_ERR_NOMEM; }
      if (slen > 0U) memcpy(fields[i].str, buf + off, slen);
      fields[i].str[slen] = '\0';
      off += slen;
    } else {
      free(pk); rel_free_fields_array(fields, i); return NBASE_ERR_CORRUPT;
    }
  }
  *io_off = off;
  *out_pk = pk;
  *out_created = created_ms;
  *out_updated = updated_ms;
  *out_expires = expires_ms;
  *out_fields = fields;
  *out_fcnt = fcnt;
  *out_fcap = fcnt;
  return NBASE_OK;
}

static atomic_bool g_rel_wal_append_fail = false;

void nbase_rel_table_test_set_wal_append_fail(bool enabled) {
  atomic_store_explicit(&g_rel_wal_append_fail, enabled, memory_order_release);
}

static nbase_status_t rel_wal_append_frame(nbase_rel_table_t *tbl, uint32_t op, const uint8_t *payload, uint32_t plen) {
  if (tbl->wal_fd < 0) return NBASE_OK;
  if (atomic_load_explicit(&g_rel_wal_append_fail, memory_order_acquire)) return NBASE_ERR_IO;
  rel_wal_frame_hdr_t fhdr;
  fhdr.magic = REL_FRAME_MAGIC;
  fhdr.op = op;
  fhdr.payload_len = plen;
  uint32_t crc = nbase_crc32_update(0U, &fhdr.op, sizeof(fhdr.op));
  crc = nbase_crc32_update(crc, &fhdr.payload_len, sizeof(fhdr.payload_len));
  if (plen > 0U && payload) {
    crc = nbase_crc32_update(crc, payload, plen);
  }
  fhdr.crc32 = crc;

  off_t start_offset = lseek(tbl->wal_fd, 0, SEEK_END);
  if (start_offset < 0) return NBASE_ERR_IO;
  nbase_status_t st = nbase_write_all_fd(tbl->wal_fd, &fhdr, sizeof(fhdr));
  if (st == NBASE_OK && plen > 0U && payload) {
    st = nbase_write_all_fd(tbl->wal_fd, payload, plen);
  }
  if (st == NBASE_OK && nbase_fsync_fd(tbl->wal_fd) != 0) {
    st = NBASE_ERR_IO;
  }
  if (st != NBASE_OK) {
    (void)nbase_rollback_fd(tbl->wal_fd, start_offset);
  }
  return st;
}

static nbase_status_t rel_commit_row_locked(
    nbase_rel_table_t *tbl,
    char *pk,
    int64_t created_ms,
    int64_t updated_ms,
    int64_t expires_at_ms,
    rel_stored_field_t *fields,
    uint32_t fcnt,
    uint32_t fcap,
    bool *out_created) {
  if (!rel_hash_ensure_capacity(tbl)) return NBASE_ERR_NOMEM;
  uint64_t h = rel_hash_pk(pk);
  uint32_t ins_pos = UINT32_MAX;
  uint32_t slot = rel_hash_find(tbl, pk, h, &ins_pos);
  if (slot != REL_HASH_EMPTY) {
    rel_row_slot_t *r = &tbl->rows[slot];
    tbl->heap_bytes -= r->heap_bytes;
    free(r->pk);
    rel_free_fields_array(r->fields, r->field_count);
    r->pk = pk;
    r->hash = h;
    r->created_ms = (r->created_ms > 0LL) ? r->created_ms : created_ms;
    r->updated_ms = updated_ms;
    r->expires_at_ms = expires_at_ms;
    r->fields = fields;
    r->field_count = fcnt;
    r->field_cap = fcap;
    r->heap_bytes = rel_compute_row_heap_bytes(pk, fields, fcnt, fcap);
    tbl->heap_bytes += r->heap_bytes;
    if (out_created) *out_created = false;
    return NBASE_OK;
  }

  uint32_t new_slot = UINT32_MAX;
  if (tbl->free_count > 0U) {
    new_slot = tbl->free_slots[--tbl->free_count];
    if (tbl->tombstones > 0ULL) tbl->tombstones--;
  } else {
    if (tbl->row_count == tbl->row_cap) {
      uint32_t ncap = (tbl->row_cap == 0U) ? 16U : (tbl->row_cap * 2U);
      rel_row_slot_t *narr = (rel_row_slot_t *)realloc(tbl->rows, (size_t)ncap * sizeof(*narr));
      if (!narr) return NBASE_ERR_NOMEM;
      tbl->rows = narr;
      tbl->row_cap = ncap;
    }
    new_slot = tbl->row_count++;
  }

  rel_row_slot_t *r = &tbl->rows[new_slot];
  memset(r, 0, sizeof(*r));
  r->state = NBASE_SLOT_ACTIVE;
  r->pk = pk;
  r->hash = h;
  r->created_ms = created_ms;
  r->updated_ms = updated_ms;
  r->expires_at_ms = expires_at_ms;
  r->fields = fields;
  r->field_count = fcnt;
  r->field_cap = fcap;
  r->heap_bytes = rel_compute_row_heap_bytes(pk, fields, fcnt, fcap);
  tbl->heap_bytes += r->heap_bytes;
  tbl->active_rows++;

  if (tbl->hash_slots[ins_pos] == REL_HASH_TOMB && tbl->hash_tombs > 0U) {
    tbl->hash_tombs--;
  }
  tbl->hash_slots[ins_pos] = new_slot;
  tbl->hash_used++;
  if (out_created) *out_created = true;
  return NBASE_OK;
}

static nbase_status_t rel_delete_slot_locked(nbase_rel_table_t *tbl, uint32_t slot, uint32_t hash_pos) {
  rel_row_slot_t *r = &tbl->rows[slot];
  if (r->state != NBASE_SLOT_ACTIVE) return NBASE_ERR_NOT_FOUND;
  if (tbl->free_count == tbl->free_cap) {
    uint32_t ncap = (tbl->free_cap == 0U) ? 16U : (tbl->free_cap * 2U);
    uint32_t *nf = (uint32_t *)realloc(tbl->free_slots, (size_t)ncap * sizeof(*nf));
    if (!nf) return NBASE_ERR_NOMEM;
    tbl->free_slots = nf;
    tbl->free_cap = ncap;
  }
  tbl->free_slots[tbl->free_count++] = slot;
  tbl->heap_bytes -= r->heap_bytes;
  free(r->pk);
  rel_free_fields_array(r->fields, r->field_count);
  memset(r, 0, sizeof(*r));
  r->state = NBASE_SLOT_TOMBSTONE;
  if (tbl->active_rows > 0ULL) tbl->active_rows--;
  tbl->tombstones++;

  if (hash_pos < tbl->hash_cap && tbl->hash_slots[hash_pos] == slot) {
    tbl->hash_slots[hash_pos] = REL_HASH_TOMB;
    if (tbl->hash_used > 0U) tbl->hash_used--;
    tbl->hash_tombs++;
  }
  return NBASE_OK;
}

static nbase_status_t rel_load_snapshot(nbase_rel_table_t *tbl) {
  if (!tbl->snap_path) return NBASE_OK;
  int fd = open(tbl->snap_path, O_RDONLY | NBASE_O_BINARY);
  if (fd < 0) {
    return (errno == ENOENT) ? NBASE_OK : NBASE_ERR_IO;
  }
  struct stat st_f;
  if (fstat(fd, &st_f) != 0) {
    close(fd);
    return NBASE_ERR_IO;
  }
  if (st_f.st_size < (off_t)sizeof(rel_snap_hdr_t)) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  uint64_t file_size = (uint64_t)st_f.st_size;
  rel_snap_hdr_t hdr;
  nbase_status_t st = nbase_read_exact(fd, &hdr, sizeof(hdr));
  if (st != NBASE_OK) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (memcmp(hdr.magic, REL_SNAP_MAGIC, 8U) != 0 || hdr.version != REL_FORMAT_VER) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (hdr.header_crc32 != nbase_crc32(&hdr, offsetof(rel_snap_hdr_t, header_crc32))) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (hdr.payload_bytes > 512ULL * 1024ULL * 1024ULL ||
      hdr.payload_bytes != file_size - (uint64_t)sizeof(hdr)) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (hdr.payload_bytes == 0ULL) {
    close(fd);
    return (hdr.active_rows == 0ULL) ? NBASE_OK : NBASE_ERR_CORRUPT;
  }
  uint8_t *buf = (uint8_t *)malloc((size_t)hdr.payload_bytes);
  if (!buf) {
    close(fd);
    return NBASE_ERR_NOMEM;
  }
  st = nbase_read_exact(fd, buf, (size_t)hdr.payload_bytes);
  close(fd);
  if (st != NBASE_OK) {
    free(buf);
    return NBASE_ERR_CORRUPT;
  }
  if (nbase_crc32(buf, (size_t)hdr.payload_bytes) != hdr.payload_crc32) {
    free(buf);
    return NBASE_ERR_CORRUPT;
  }
  size_t off = 0U;
  for (uint64_t i = 0ULL; i < hdr.active_rows; i++) {
    char *pk = NULL;
    int64_t cr = 0LL, up = 0LL, ex = 0LL;
    rel_stored_field_t *fields = NULL;
    uint32_t fcnt = 0U, fcap = 0U;
    st = rel_row_decode(buf, (size_t)hdr.payload_bytes, &off, &pk, &cr, &up, &ex, &fields, &fcnt, &fcap);
    if (st != NBASE_OK) {
      free(buf);
      return st;
    }
    st = rel_commit_row_locked(tbl, pk, cr, up, ex, fields, fcnt, fcap, NULL);
    if (st != NBASE_OK) {
      free(pk);
      rel_free_fields_array(fields, fcnt);
      free(buf);
      return st;
    }
  }
  if (off != (size_t)hdr.payload_bytes) {
    free(buf);
    return NBASE_ERR_CORRUPT;
  }
  free(buf);
  return NBASE_OK;
}

static nbase_status_t rel_open_and_replay_wal(nbase_rel_table_t *tbl) {
  if (!tbl->wal_path) return NBASE_OK;
  int fd = open(tbl->wal_path, O_RDWR | O_CREAT | NBASE_O_BINARY, 0644);
  if (fd < 0) return NBASE_ERR_IO;
  struct stat st_f;
  if (fstat(fd, &st_f) != 0) {
    close(fd);
    return NBASE_ERR_IO;
  }
  if (st_f.st_size == 0) {
    rel_wal_hdr_t wh;
    memset(&wh, 0, sizeof(wh));
    memcpy(wh.magic, REL_WAL_MAGIC, 8U);
    wh.version = REL_FORMAT_VER;
    wh.header_crc32 = nbase_crc32(&wh, offsetof(rel_wal_hdr_t, header_crc32));
    if (atomic_load_explicit(&g_rel_wal_append_fail, memory_order_acquire) ||
        nbase_write_all_fd(fd, &wh, sizeof(wh)) != NBASE_OK ||
        nbase_fsync_fd(fd) != 0 ||
        nbase_fsync_parent_dir(tbl->wal_path) != 0) {
      (void)nbase_rollback_fd(fd, 0);
      close(fd);
      (void)remove(tbl->wal_path);
      return NBASE_ERR_IO;
    }
    tbl->wal_fd = fd;
    return NBASE_OK;
  }

  rel_wal_hdr_t wh;
  if (nbase_read_exact(fd, &wh, sizeof(wh)) != NBASE_OK ||
      memcmp(wh.magic, REL_WAL_MAGIC, 8U) != 0 ||
      wh.version != REL_FORMAT_VER ||
      wh.header_crc32 != nbase_crc32(&wh, offsetof(rel_wal_hdr_t, header_crc32))) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }

  off_t valid_end = (off_t)sizeof(wh);
  for (;;) {
    rel_wal_frame_hdr_t fh;
    ssize_t rn = read(fd, &fh, sizeof(fh));
    if (rn == 0) break;
    if (rn < 0 || (size_t)rn < sizeof(fh)) break; /* incomplete tail frame ignored safely */
    if (fh.magic != REL_FRAME_MAGIC || fh.payload_len > 32U * 1024U * 1024U) break;
    uint64_t fsize = (st_f.st_size >= 0) ? (uint64_t)st_f.st_size : 0ULL;
    uint64_t voff = (uint64_t)valid_end;
    if (fsize < voff || fsize - voff < (uint64_t)sizeof(fh) ||
        (uint64_t)fh.payload_len > (fsize - voff) - (uint64_t)sizeof(fh)) {
      break;
    }
    uint8_t *payload = fh.payload_len > 0U ? (uint8_t *)malloc(fh.payload_len) : NULL;
    if (fh.payload_len > 0U && !payload) {
      close(fd);
      return NBASE_ERR_NOMEM;
    }
    if (fh.payload_len > 0U && nbase_read_exact(fd, payload, fh.payload_len) != NBASE_OK) {
      free(payload);
      break;
    }
    uint32_t crc = nbase_crc32_update(0U, &fh.op, sizeof(fh.op));
    crc = nbase_crc32_update(crc, &fh.payload_len, sizeof(fh.payload_len));
    if (fh.payload_len > 0U && payload) {
      crc = nbase_crc32_update(crc, payload, fh.payload_len);
    }
    if (crc != fh.crc32) {
      free(payload);
      break;
    }
    if (fh.op == REL_WAL_OP_UPSERT) {
      size_t off = 0U;
      char *pk = NULL;
      int64_t cr = 0LL, up = 0LL, ex = 0LL;
      rel_stored_field_t *fields = NULL;
      uint32_t fcnt = 0U, fcap = 0U;
      nbase_status_t dst = rel_row_decode(payload, fh.payload_len, &off, &pk, &cr, &up, &ex, &fields, &fcnt, &fcap);
      free(payload);
      if (dst != NBASE_OK) {
        close(fd);
        return dst;
      }
      dst = rel_commit_row_locked(tbl, pk, cr, up, ex, fields, fcnt, fcap, NULL);
      if (dst != NBASE_OK) {
        free(pk);
        rel_free_fields_array(fields, fcnt);
        close(fd);
        return dst;
      }
    } else if (fh.op == REL_WAL_OP_DELETE) {
      if (fh.payload_len < 4U) {
        free(payload);
        close(fd);
        return NBASE_ERR_CORRUPT;
      }
      uint32_t pk_len = rel_buf_read_u32(payload);
      if (pk_len == 0U || pk_len >= REL_PK_MAX || (size_t)fh.payload_len < 4U + pk_len) {
        free(payload);
        close(fd);
        return NBASE_ERR_CORRUPT;
      }
      char pk[REL_PK_MAX];
      memcpy(pk, payload + 4U, pk_len);
      pk[pk_len] = '\0';
      free(payload);
      uint64_t h = rel_hash_pk(pk);
      uint32_t hpos = UINT32_MAX;
      uint32_t slot = rel_hash_find(tbl, pk, h, &hpos);
      if (slot != REL_HASH_EMPTY) {
        (void)rel_delete_slot_locked(tbl, slot, hpos);
      }
    } else {
      free(payload);
      break;
    }
    valid_end += (off_t)sizeof(fh) + (off_t)fh.payload_len;
  }
  if (valid_end < st_f.st_size) {
    if (nbase_rollback_fd(fd, valid_end) != NBASE_OK) {
      close(fd);
      return NBASE_ERR_IO;
    }
  }
  tbl->wal_fd = fd;
  return NBASE_OK;
}

nbase_status_t nbase_rel_table_open(const char *dir_path, nbase_rel_table_t **out_tbl) {
  if (!out_tbl) return NBASE_ERR_INVALID_ARG;
  *out_tbl = NULL;

  nbase_rel_table_t *tbl = (nbase_rel_table_t *)calloc(1U, sizeof(*tbl));
  if (!tbl) return NBASE_ERR_NOMEM;
  tbl->wal_fd = -1;
  if (pthread_rwlock_init(&tbl->rwlock, NULL) != 0) {
    free(tbl);
    return NBASE_ERR_NOMEM;
  }
  if (!rel_hash_rehash(tbl, 64U)) {
    pthread_rwlock_destroy(&tbl->rwlock);
    free(tbl);
    return NBASE_ERR_NOMEM;
  }
  if (dir_path && dir_path[0] != '\0') {
    nbase_status_t dst = nbase_ensure_dir(dir_path);
    if (dst != NBASE_OK) {
      nbase_rel_table_close(tbl);
      return dst;
    }
    size_t dlen = strlen(dir_path);
    tbl->dir_path = rel_strdup(dir_path, NULL);
    tbl->snap_path = (char *)malloc(dlen + 16U);
    tbl->wal_path = (char *)malloc(dlen + 16U);
    if (!tbl->dir_path || !tbl->snap_path || !tbl->wal_path) {
      nbase_rel_table_close(tbl);
      return NBASE_ERR_NOMEM;
    }
    snprintf(tbl->snap_path, dlen + 16U, "%s/table.nbt", dir_path);
    snprintf(tbl->wal_path, dlen + 16U, "%s/table.nbwt", dir_path);

    dst = rel_load_snapshot(tbl);
    if (dst == NBASE_OK) {
      dst = rel_open_and_replay_wal(tbl);
    }
    if (dst != NBASE_OK) {
      nbase_rel_table_close(tbl);
      return dst;
    }
  }
  *out_tbl = tbl;
  return NBASE_OK;
}

void nbase_rel_table_close(nbase_rel_table_t *tbl) {
  if (!tbl) return;
  if (tbl->wal_fd >= 0) {
    close(tbl->wal_fd);
    tbl->wal_fd = -1;
  }
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    if (tbl->rows[i].state == NBASE_SLOT_ACTIVE) {
      free(tbl->rows[i].pk);
      rel_free_fields_array(tbl->rows[i].fields, tbl->rows[i].field_count);
    }
  }
  free(tbl->rows);
  free(tbl->hash_slots);
  free(tbl->free_slots);
  free(tbl->dir_path);
  free(tbl->snap_path);
  free(tbl->wal_path);
  pthread_rwlock_destroy(&tbl->rwlock);
  free(tbl);
}

nbase_status_t nbase_rel_table_upsert(
    nbase_rel_table_t *tbl,
    const char *pk,
    const nbase_meta_field_t *fields,
    uint32_t field_count,
    const nbase_rel_upsert_opts_t *opts,
    int64_t now_ms,
    bool *out_created) {
  if (!tbl || rel_validate_pk(pk) != NBASE_OK) return NBASE_ERR_INVALID_ARG;
  if (field_count > 0U && !fields) return NBASE_ERR_INVALID_ARG;
  nbase_rel_upsert_opts_t eff;
  memset(&eff, 0, sizeof(eff));
  if (opts) {
    eff = *opts;
  }
  if (eff.inc_count > 0U && !eff.inc_fields) return NBASE_ERR_INVALID_ARG;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  if (now_ms < 0LL) now_ms = 0LL;
  if (eff.ttl_sec > 0LL && eff.ttl_sec > (INT64_MAX - now_ms) / 1000LL) {
    return NBASE_ERR_INVALID_ARG;
  }

  pthread_rwlock_wrlock(&tbl->rwlock);
  uint64_t h = rel_hash_pk(pk);
  uint32_t hpos = UINT32_MAX;
  uint32_t existing_slot = rel_hash_find(tbl, pk, h, &hpos);
  bool exists_live = false;
  if (existing_slot != REL_HASH_EMPTY) {
    if (rel_is_expired(&tbl->rows[existing_slot], now_ms)) {
      (void)rel_delete_slot_locked(tbl, existing_slot, hpos);
      existing_slot = REL_HASH_EMPTY;
    } else {
      exists_live = true;
    }
  }

  if (eff.if_absent && exists_live) {
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_ERR_ALREADY_EXISTS;
  }
  if (eff.if_match_key && eff.if_match_key[0] != '\0') {
    if (!exists_live) {
      pthread_rwlock_unlock(&tbl->rwlock);
      return NBASE_ERR_ALREADY_EXISTS;
    }
    const rel_row_slot_t *er = &tbl->rows[existing_slot];
    int fidx = rel_find_field_idx(er->fields, er->field_count, eff.if_match_key);
    if (fidx < 0 || !rel_value_equals(&er->fields[fidx], &eff.if_match_val)) {
      pthread_rwlock_unlock(&tbl->rwlock);
      return NBASE_ERR_ALREADY_EXISTS;
    }
  }

  rel_stored_field_t *next_fields = NULL;
  uint32_t next_fcnt = 0U, next_fcap = 0U;
  int64_t created_ms = now_ms;
  int64_t expires_at_ms = 0LL;

  if (exists_live) {
    const rel_row_slot_t *er = &tbl->rows[existing_slot];
    created_ms = er->created_ms;
    expires_at_ms = er->expires_at_ms;
    if (!eff.replace_all && er->field_count > 0U) {
      next_fcap = er->field_count;
      next_fields = (rel_stored_field_t *)calloc(next_fcap, sizeof(*next_fields));
      if (!next_fields) {
        pthread_rwlock_unlock(&tbl->rwlock);
        return NBASE_ERR_NOMEM;
      }
      for (uint32_t i = 0U; i < er->field_count; i++) {
        next_fields[i] = er->fields[i];
        if (er->fields[i].type == NBASE_META_STRING && er->fields[i].str) {
          next_fields[i].str = rel_strdup(er->fields[i].str, NULL);
          if (!next_fields[i].str) {
            rel_free_fields_array(next_fields, i);
            pthread_rwlock_unlock(&tbl->rwlock);
            return NBASE_ERR_NOMEM;
          }
        }
        next_fcnt++;
      }
    }
  }

  if (eff.ttl_sec > 0LL) {
    expires_at_ms = now_ms + eff.ttl_sec * 1000LL;
  } else if (eff.ttl_sec == 0LL) {
    expires_at_ms = 0LL;
  } /* ttl_sec < 0 keeps existing expires_at_ms (or 0 if new) */

  nbase_status_t st = NBASE_OK;
  for (uint32_t i = 0U; i < field_count && st == NBASE_OK; i++) {
    st = rel_set_field_in_vec(&next_fields, &next_fcnt, &next_fcap, &fields[i], false);
  }
  for (uint32_t i = 0U; i < eff.inc_count && st == NBASE_OK; i++) {
    st = rel_set_field_in_vec(&next_fields, &next_fcnt, &next_fcap, &eff.inc_fields[i], true);
  }
  if (st != NBASE_OK) {
    rel_free_fields_array(next_fields, next_fcnt);
    pthread_rwlock_unlock(&tbl->rwlock);
    return st;
  }

  if (tbl->wal_fd >= 0) {
    size_t esz = rel_row_encoded_size(pk, created_ms, now_ms, expires_at_ms, next_fields, next_fcnt);
    uint8_t *ebuf = (uint8_t *)malloc(esz);
    if (!ebuf) {
      rel_free_fields_array(next_fields, next_fcnt);
      pthread_rwlock_unlock(&tbl->rwlock);
      return NBASE_ERR_NOMEM;
    }
    size_t wlen = rel_row_encode(ebuf, pk, created_ms, now_ms, expires_at_ms, next_fields, next_fcnt);
    st = rel_wal_append_frame(tbl, REL_WAL_OP_UPSERT, ebuf, (uint32_t)wlen);
    free(ebuf);
    if (st != NBASE_OK) {
      rel_free_fields_array(next_fields, next_fcnt);
      pthread_rwlock_unlock(&tbl->rwlock);
      return st;
    }
  }

  char *pk_dup = rel_strdup(pk, NULL);
  if (!pk_dup) {
    rel_free_fields_array(next_fields, next_fcnt);
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_ERR_NOMEM;
  }
  st = rel_commit_row_locked(tbl, pk_dup, created_ms, now_ms, expires_at_ms, next_fields, next_fcnt, next_fcap, out_created);
  if (st != NBASE_OK) {
    free(pk_dup);
    rel_free_fields_array(next_fields, next_fcnt);
  }
  pthread_rwlock_unlock(&tbl->rwlock);
  return st;
}

static nbase_status_t rel_clone_row(const rel_row_slot_t *src, nbase_rel_row_t *dst) {
  memset(dst, 0, sizeof(*dst));
  dst->pk = rel_strdup(src->pk, NULL);
  if (!dst->pk) return NBASE_ERR_NOMEM;
  dst->created_ms = src->created_ms;
  dst->updated_ms = src->updated_ms;
  dst->expires_at_ms = src->expires_at_ms;
  if (src->field_count == 0U) return NBASE_OK;

  dst->fields = (nbase_meta_field_t *)calloc(src->field_count, sizeof(*dst->fields));
  dst->owned_strs = (char **)calloc(src->field_count * 2U, sizeof(char *));
  if (!dst->fields || !dst->owned_strs) {
    nbase_rel_row_free(dst);
    return NBASE_ERR_NOMEM;
  }
  for (uint32_t i = 0U; i < src->field_count; i++) {
    char *kdup = rel_strdup(src->fields[i].key, NULL);
    if (!kdup) {
      nbase_rel_row_free(dst);
      return NBASE_ERR_NOMEM;
    }
    dst->owned_strs[dst->owned_str_count++] = kdup;
    dst->fields[i].key = kdup;
    dst->fields[i].value.type = src->fields[i].type;
    if (src->fields[i].type == NBASE_META_INT64) {
      dst->fields[i].value.as.i64 = src->fields[i].i64;
    } else if (src->fields[i].type == NBASE_META_DOUBLE) {
      dst->fields[i].value.as.f64 = src->fields[i].f64;
    } else if (src->fields[i].type == NBASE_META_BOOL) {
      dst->fields[i].value.as.b = src->fields[i].b;
    } else {
      char *sdup = rel_strdup(src->fields[i].str ? src->fields[i].str : "", NULL);
      if (!sdup) {
        nbase_rel_row_free(dst);
        return NBASE_ERR_NOMEM;
      }
      dst->owned_strs[dst->owned_str_count++] = sdup;
      dst->fields[i].value.as.str = sdup;
    }
    dst->field_count++;
  }
  return NBASE_OK;
}

void nbase_rel_row_free(nbase_rel_row_t *row) {
  if (!row) return;
  free(row->pk);
  if (row->owned_strs) {
    for (uint32_t i = 0U; i < row->owned_str_count; i++) {
      free(row->owned_strs[i]);
    }
    free(row->owned_strs);
  }
  free(row->fields);
  memset(row, 0, sizeof(*row));
}

void nbase_rel_rows_free(nbase_rel_row_t *rows, uint32_t count) {
  if (!rows) return;
  for (uint32_t i = 0U; i < count; i++) {
    nbase_rel_row_free(&rows[i]);
  }
  free(rows);
}

nbase_status_t nbase_rel_table_get(
    nbase_rel_table_t *tbl,
    const char *pk,
    int64_t now_ms,
    nbase_rel_row_t *out_row) {
  if (!tbl || !out_row || rel_validate_pk(pk) != NBASE_OK) return NBASE_ERR_INVALID_ARG;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  pthread_rwlock_rdlock(&tbl->rwlock);
  uint64_t h = rel_hash_pk(pk);
  uint32_t slot = rel_hash_find(tbl, pk, h, NULL);
  nbase_status_t st = NBASE_ERR_NOT_FOUND;
  if (slot != REL_HASH_EMPTY && !rel_is_expired(&tbl->rows[slot], now_ms)) {
    st = rel_clone_row(&tbl->rows[slot], out_row);
  }
  pthread_rwlock_unlock(&tbl->rwlock);
  return st;
}

nbase_status_t nbase_rel_table_delete(
    nbase_rel_table_t *tbl,
    const char *pk,
    int64_t now_ms) {
  if (!tbl || rel_validate_pk(pk) != NBASE_OK) return NBASE_ERR_INVALID_ARG;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  pthread_rwlock_wrlock(&tbl->rwlock);
  uint64_t h = rel_hash_pk(pk);
  uint32_t hpos = UINT32_MAX;
  uint32_t slot = rel_hash_find(tbl, pk, h, &hpos);
  if (slot == REL_HASH_EMPTY || rel_is_expired(&tbl->rows[slot], now_ms)) {
    if (slot != REL_HASH_EMPTY) {
      (void)rel_delete_slot_locked(tbl, slot, hpos);
    }
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_ERR_NOT_FOUND;
  }
  if (tbl->wal_fd >= 0) {
    uint32_t pk_len = (uint32_t)strlen(pk);
    uint8_t payload[4U + REL_PK_MAX];
    rel_buf_write_u32(payload, pk_len);
    memcpy(payload + 4U, pk, pk_len);
    nbase_status_t wst = rel_wal_append_frame(tbl, REL_WAL_OP_DELETE, payload, 4U + pk_len);
    if (wst != NBASE_OK) {
      pthread_rwlock_unlock(&tbl->rwlock);
      return wst;
    }
  }
  nbase_status_t st = rel_delete_slot_locked(tbl, slot, hpos);
  pthread_rwlock_unlock(&tbl->rwlock);
  return st;
}

static bool rel_row_matches_cond(const rel_row_slot_t *r, const nbase_meta_cond_t *c) {
  int idx = rel_find_field_idx(r->fields, r->field_count, c->key ? c->key : "");
  if (c->op == NBASE_OP_EXISTS) return idx >= 0;
  if (c->op == NBASE_OP_NE && idx < 0) return true;
  if (idx < 0) return false;
  const rel_stored_field_t *f = &r->fields[idx];
  switch (c->op) {
    case NBASE_OP_EQ:
      return rel_value_equals(f, &c->value);
    case NBASE_OP_NE:
      return !rel_value_equals(f, &c->value);
    case NBASE_OP_GT:
    case NBASE_OP_GTE:
    case NBASE_OP_LT:
    case NBASE_OP_LTE: {
      double lhs = 0.0, rhs = 0.0;
      if (f->type == NBASE_META_INT64) lhs = (double)f->i64;
      else if (f->type == NBASE_META_DOUBLE) lhs = f->f64;
      else return false;
      if (c->value.type == NBASE_META_INT64) rhs = (double)c->value.as.i64;
      else if (c->value.type == NBASE_META_DOUBLE) rhs = c->value.as.f64;
      else return false;
      if (f->type == NBASE_META_INT64 && c->value.type == NBASE_META_INT64) {
        if (c->op == NBASE_OP_GT) return f->i64 > c->value.as.i64;
        if (c->op == NBASE_OP_GTE) return f->i64 >= c->value.as.i64;
        if (c->op == NBASE_OP_LT) return f->i64 < c->value.as.i64;
        return f->i64 <= c->value.as.i64;
      }
      if (c->op == NBASE_OP_GT) return lhs > rhs;
      if (c->op == NBASE_OP_GTE) return lhs >= rhs;
      if (c->op == NBASE_OP_LT) return lhs < rhs;
      return lhs <= rhs;
    }
    case NBASE_OP_CONTAINS:
      return (f->type == NBASE_META_STRING && f->str && c->value.type == NBASE_META_STRING &&
              c->value.as.str && strstr(f->str, c->value.as.str) != NULL);
    case NBASE_OP_PREFIX:
      return (f->type == NBASE_META_STRING && f->str && c->value.type == NBASE_META_STRING &&
              c->value.as.str && strncmp(f->str, c->value.as.str, strlen(c->value.as.str)) == 0);
    case NBASE_OP_SUFFIX: {
      if (f->type != NBASE_META_STRING || !f->str || c->value.type != NBASE_META_STRING || !c->value.as.str) {
        return false;
      }
      size_t fl = strlen(f->str), sl = strlen(c->value.as.str);
      return (sl <= fl && strcmp(f->str + (fl - sl), c->value.as.str) == 0);
    }
    default:
      return false;
  }
}

static bool rel_row_matches_filter(const rel_row_slot_t *r, const nbase_meta_filter_t *flt) {
  if (!flt || flt->count == 0U || !flt->conds) return true;
  for (uint32_t i = 0U; i < flt->count; i++) {
    if (!rel_row_matches_cond(r, &flt->conds[i])) return false;
  }
  return true;
}

typedef struct rel_sort_entry {
  uint32_t slot;
  const rel_row_slot_t *row;
  bool has_val;
  double num_val;
  int64_t i64_val;
  bool is_i64;
  const char *str_val;
} rel_sort_entry_t;

static int rel_cmp_asc(const void *pa, const void *pb) {
  const rel_sort_entry_t *a = (const rel_sort_entry_t *)pa;
  const rel_sort_entry_t *b = (const rel_sort_entry_t *)pb;
  if (a->has_val != b->has_val) return a->has_val ? -1 : 1;
  if (!a->has_val) return strcmp(a->row->pk, b->row->pk);
  if (a->is_i64 && b->is_i64) {
    if (a->i64_val < b->i64_val) return -1;
    if (a->i64_val > b->i64_val) return 1;
    return strcmp(a->row->pk, b->row->pk);
  }
  if (a->str_val && b->str_val) {
    int c = strcmp(a->str_val, b->str_val);
    return (c != 0) ? c : strcmp(a->row->pk, b->row->pk);
  }
  if (a->num_val < b->num_val) return -1;
  if (a->num_val > b->num_val) return 1;
  return strcmp(a->row->pk, b->row->pk);
}

static int rel_cmp_desc(const void *pa, const void *pb) {
  const rel_sort_entry_t *a = (const rel_sort_entry_t *)pa;
  const rel_sort_entry_t *b = (const rel_sort_entry_t *)pb;
  if (a->has_val != b->has_val) return a->has_val ? -1 : 1;
  return -rel_cmp_asc(pa, pb);
}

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
    uint64_t *out_total) {
  if (!tbl || !out_rows || !out_count) return NBASE_ERR_INVALID_ARG;
  *out_rows = NULL;
  *out_count = 0U;
  if (out_total) *out_total = 0ULL;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  if (limit == 0U) limit = 100U;
  if (limit > 10000U) limit = 10000U;

  pthread_rwlock_rdlock(&tbl->rwlock);
  rel_sort_entry_t *matches = (tbl->active_rows > 0ULL)
      ? (rel_sort_entry_t *)malloc((size_t)tbl->active_rows * sizeof(*matches))
      : NULL;
  if (tbl->active_rows > 0ULL && !matches) {
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_ERR_NOMEM;
  }

  uint32_t mcnt = 0U;
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    const rel_row_slot_t *r = &tbl->rows[i];
    if (r->state != NBASE_SLOT_ACTIVE || rel_is_expired(r, now_ms)) continue;
    if (!rel_row_matches_filter(r, filter)) continue;
    rel_sort_entry_t e;
    memset(&e, 0, sizeof(e));
    e.slot = i;
    e.row = r;
    if (sort_key && sort_key[0] != '\0') {
      if (strcmp(sort_key, "pk") == 0) {
        e.has_val = true;
        e.str_val = r->pk;
      } else if (strcmp(sort_key, "created_ms") == 0) {
        e.has_val = true;
        e.is_i64 = true;
        e.i64_val = r->created_ms;
        e.num_val = (double)r->created_ms;
      } else if (strcmp(sort_key, "updated_ms") == 0) {
        e.has_val = true;
        e.is_i64 = true;
        e.i64_val = r->updated_ms;
        e.num_val = (double)r->updated_ms;
      } else {
        int fi = rel_find_field_idx(r->fields, r->field_count, sort_key);
        if (fi >= 0) {
          e.has_val = true;
          if (r->fields[fi].type == NBASE_META_INT64) {
            e.is_i64 = true;
            e.i64_val = r->fields[fi].i64;
            e.num_val = (double)r->fields[fi].i64;
          } else if (r->fields[fi].type == NBASE_META_DOUBLE) {
            e.num_val = r->fields[fi].f64;
          } else if (r->fields[fi].type == NBASE_META_BOOL) {
            e.is_i64 = true;
            e.i64_val = r->fields[fi].b ? 1LL : 0LL;
          } else if (r->fields[fi].type == NBASE_META_STRING) {
            e.str_val = r->fields[fi].str ? r->fields[fi].str : "";
          }
        }
      }
    }
    matches[mcnt++] = e;
  }

  if (out_total) *out_total = (uint64_t)mcnt;
  if (mcnt > 1U && sort_key && sort_key[0] != '\0') {
    qsort(matches, mcnt, sizeof(*matches), sort_desc ? rel_cmp_desc : rel_cmp_asc);
  }
  if (offset >= mcnt) {
    free(matches);
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_OK;
  }
  uint32_t take = mcnt - offset;
  if (take > limit) take = limit;

  nbase_rel_row_t *res = (nbase_rel_row_t *)calloc(take, sizeof(*res));
  if (!res) {
    free(matches);
    pthread_rwlock_unlock(&tbl->rwlock);
    return NBASE_ERR_NOMEM;
  }
  for (uint32_t i = 0U; i < take; i++) {
    nbase_status_t cst = rel_clone_row(matches[offset + i].row, &res[i]);
    if (cst != NBASE_OK) {
      nbase_rel_rows_free(res, i);
      free(matches);
      pthread_rwlock_unlock(&tbl->rwlock);
      return cst;
    }
  }
  free(matches);
  pthread_rwlock_unlock(&tbl->rwlock);
  *out_rows = res;
  *out_count = take;
  return NBASE_OK;
}

uint32_t nbase_rel_table_sweep_expired(nbase_rel_table_t *tbl, int64_t now_ms, uint32_t max_scan) {
  if (!tbl) return 0U;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  pthread_rwlock_wrlock(&tbl->rwlock);
  if (tbl->row_count == 0U) {
    pthread_rwlock_unlock(&tbl->rwlock);
    return 0U;
  }
  uint32_t limit = (max_scan == 0U || max_scan >= tbl->row_count) ? tbl->row_count : max_scan;
  uint32_t removed = 0U;
  for (uint32_t s = 0U; s < limit; s++) {
    if (tbl->sweep_cursor >= tbl->row_count) tbl->sweep_cursor = 0U;
    uint32_t idx = tbl->sweep_cursor++;
    rel_row_slot_t *r = &tbl->rows[idx];
    if (r->state == NBASE_SLOT_ACTIVE && rel_is_expired(r, now_ms)) {
      uint32_t hpos = UINT32_MAX;
      uint32_t found = rel_hash_find(tbl, r->pk, r->hash, &hpos);
      if (tbl->wal_fd >= 0 && r->pk) {
        uint32_t pk_len = (uint32_t)strlen(r->pk);
        uint8_t payload[4U + REL_PK_MAX];
        rel_buf_write_u32(payload, pk_len);
        memcpy(payload + 4U, r->pk, pk_len);
        if (rel_wal_append_frame(tbl, REL_WAL_OP_DELETE, payload, 4U + pk_len) != NBASE_OK) {
          break;
        }
      }
      if (found == idx) {
        (void)rel_delete_slot_locked(tbl, idx, hpos);
        removed++;
      }
    }
  }
  pthread_rwlock_unlock(&tbl->rwlock);
  return removed;
}

static nbase_status_t rel_write_snapshot_and_truncate_wal_locked(nbase_rel_table_t *tbl, int64_t now_ms) {
  if (!tbl->snap_path || !tbl->wal_path) return NBASE_OK;
  size_t payload_sz = 0U;
  uint64_t live = 0ULL;
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    const rel_row_slot_t *r = &tbl->rows[i];
    if (r->state != NBASE_SLOT_ACTIVE || rel_is_expired(r, now_ms)) continue;
    payload_sz += rel_row_encoded_size(r->pk, r->created_ms, r->updated_ms, r->expires_at_ms, r->fields, r->field_count);
    live++;
  }
  uint64_t need_bytes = (uint64_t)sizeof(rel_snap_hdr_t) + (uint64_t)payload_sz;
  uint64_t margin = need_bytes / 10ULL;
  if (margin < 65536ULL) margin = 65536ULL;
  uint64_t req_bytes = (need_bytes > UINT64_MAX - margin) ? UINT64_MAX : (need_bytes + margin);
  nbase_status_t sp_st = nbase_check_disk_space(tbl->dir_path, req_bytes);
  if (sp_st != NBASE_OK) return sp_st;

  uint8_t *buf = payload_sz > 0U ? (uint8_t *)malloc(payload_sz) : NULL;
  if (payload_sz > 0U && !buf) return NBASE_ERR_NOMEM;
  size_t off = 0U;
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    const rel_row_slot_t *r = &tbl->rows[i];
    if (r->state != NBASE_SLOT_ACTIVE || rel_is_expired(r, now_ms)) continue;
    off += rel_row_encode(buf + off, r->pk, r->created_ms, r->updated_ms, r->expires_at_ms, r->fields, r->field_count);
  }

  rel_snap_hdr_t hdr;
  memset(&hdr, 0, sizeof(hdr));
  memcpy(hdr.magic, REL_SNAP_MAGIC, 8U);
  hdr.version = REL_FORMAT_VER;
  hdr.active_rows = live;
  hdr.payload_bytes = (uint64_t)off;
  hdr.payload_crc32 = (off > 0U) ? nbase_crc32(buf, off) : 0U;
  hdr.header_crc32 = nbase_crc32(&hdr, offsetof(rel_snap_hdr_t, header_crc32));

  size_t tlen = strlen(tbl->snap_path) + 8U;
  char *tmp_path = (char *)malloc(tlen);
  if (!tmp_path) {
    free(buf);
    return NBASE_ERR_NOMEM;
  }
  snprintf(tmp_path, tlen, "%s.tmp", tbl->snap_path);
  int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | NBASE_O_BINARY, 0644);
  if (fd < 0) {
    free(tmp_path);
    free(buf);
    return NBASE_ERR_IO;
  }
  nbase_status_t st = nbase_write_all_fd(fd, &hdr, sizeof(hdr));
  if (st == NBASE_OK && off > 0U) {
    st = nbase_write_all_fd(fd, buf, off);
  }
  if (st == NBASE_OK && nbase_fsync_fd(fd) != 0) {
    st = NBASE_ERR_IO;
  }
  close(fd);
  free(buf);
  if (st == NBASE_OK && nbase_rename_replace(tmp_path, tbl->snap_path) != 0) {
    st = NBASE_ERR_IO;
  }
  if (st != NBASE_OK) {
    (void)remove(tmp_path);
    free(tmp_path);
    return st;
  }
  free(tmp_path);

  if (tbl->wal_fd >= 0) {
    if (nbase_ftruncate_fd(tbl->wal_fd, (off_t)sizeof(rel_wal_hdr_t)) != 0 ||
        nbase_fsync_fd(tbl->wal_fd) != 0) {
      return NBASE_ERR_IO;
    }
  }
  return NBASE_OK;
}

nbase_status_t nbase_rel_table_checkpoint(nbase_rel_table_t *tbl) {
  if (!tbl) return NBASE_ERR_INVALID_ARG;
  int64_t now_ms = nbase_rel_now_ms();
  pthread_rwlock_wrlock(&tbl->rwlock);
  nbase_status_t st = rel_write_snapshot_and_truncate_wal_locked(tbl, now_ms);
  pthread_rwlock_unlock(&tbl->rwlock);
  return st;
}

nbase_status_t nbase_rel_table_compact(nbase_rel_table_t *tbl, int64_t now_ms) {
  if (!tbl) return NBASE_ERR_INVALID_ARG;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  pthread_rwlock_wrlock(&tbl->rwlock);
  uint32_t w = 0U;
  uint64_t heap = 0ULL;
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    rel_row_slot_t *r = &tbl->rows[i];
    if (r->state != NBASE_SLOT_ACTIVE) continue;
    if (rel_is_expired(r, now_ms)) {
      free(r->pk);
      rel_free_fields_array(r->fields, r->field_count);
      memset(r, 0, sizeof(*r));
      continue;
    }
    if (w != i) {
      tbl->rows[w] = *r;
      memset(r, 0, sizeof(*r));
    }
    heap += tbl->rows[w].heap_bytes;
    w++;
  }
  tbl->row_count = w;
  tbl->active_rows = (uint64_t)w;
  tbl->tombstones = 0ULL;
  tbl->free_count = 0U;
  tbl->heap_bytes = heap;
  tbl->sweep_cursor = 0U;

  uint32_t desired_hash = 64U;
  while ((uint64_t)desired_hash * 7ULL <= (uint64_t)w * 10ULL && desired_hash < (1U << 30)) {
    desired_hash *= 2U;
  }
  nbase_status_t st = NBASE_OK;
  if (!rel_hash_rehash(tbl, desired_hash)) {
    rel_hash_rebuild_in_place(tbl);
    st = NBASE_ERR_NOMEM;
  }
  if (st == NBASE_OK && tbl->snap_path) {
    st = rel_write_snapshot_and_truncate_wal_locked(tbl, now_ms);
  }
  pthread_rwlock_unlock(&tbl->rwlock);
  return st;
}

void nbase_rel_table_stats(nbase_rel_table_t *tbl, int64_t now_ms, nbase_rel_table_stats_t *out_stats) {
  if (!out_stats) return;
  memset(out_stats, 0, sizeof(*out_stats));
  if (!tbl) return;
  if (now_ms <= 0LL) now_ms = nbase_rel_now_ms();
  pthread_rwlock_rdlock(&tbl->rwlock);
  uint64_t active = 0ULL;
  for (uint32_t i = 0U; i < tbl->row_count; i++) {
    if (tbl->rows[i].state == NBASE_SLOT_ACTIVE && !rel_is_expired(&tbl->rows[i], now_ms)) {
      active++;
    }
  }
  out_stats->active_rows = active;
  out_stats->total_slots = (uint64_t)tbl->row_count;
  out_stats->tombstones = tbl->tombstones;
  out_stats->memory_bytes = tbl->heap_bytes +
      (uint64_t)tbl->row_cap * sizeof(rel_row_slot_t) +
      (uint64_t)tbl->hash_cap * sizeof(uint32_t) +
      (uint64_t)tbl->free_cap * sizeof(uint32_t);
  pthread_rwlock_unlock(&tbl->rwlock);
}

uint64_t nbase_rel_table_memory_bytes(nbase_rel_table_t *tbl) {
  nbase_rel_table_stats_t st;
  nbase_rel_table_stats(tbl, 0LL, &st);
  return st.memory_bytes;
}
