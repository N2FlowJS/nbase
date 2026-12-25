#include "nbase_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#endif

typedef struct ivf_list {
  uint64_t *ids;
  uint8_t *codes;
  uint32_t len;
  uint32_t cap;
} ivf_list_t;

#define IVF_MAP_EMPTY 0U
#define IVF_MAP_OCCUPIED 1U
#define IVF_MAP_DELETED 2U

typedef struct ivf_id_map {
  uint64_t *keys;
  uint32_t *list_ids;
  uint32_t *item_idxs;
  uint8_t *states;
  size_t cap;
  size_t used;
  size_t tombstones;
} ivf_id_map_t;

struct nbase_ivfpq {
  uint32_t dim;
  nbase_metric_t metric;
  uint32_t nlist;
  uint32_t num_subvectors;
  uint32_t num_centroids;
  uint64_t count;
  float *coarse_centroids;
  nbase_pq_t *pq;
  ivf_list_t *lists;
  ivf_id_map_t id_map;
  bool map_disabled;
  pthread_rwlock_t rwlock;
  bool rwlock_init;
};

static inline uint64_t ivfpq_hash_u64(uint64_t x) {
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

static size_t ivfpq_map_limit(size_t cap, size_t num, size_t den) {
  return (cap <= SIZE_MAX / num) ? ((cap * num) / den) : ((cap / den) * num);
}

static void ivfpq_id_map_free(ivf_id_map_t *map) {
  free(map->keys);
  free(map->list_ids);
  free(map->item_idxs);
  free(map->states);
  memset(map, 0, sizeof(*map));
}

static void ivfpq_id_map_disable(nbase_ivfpq_t *index) {
  ivfpq_id_map_free(&index->id_map);
  index->map_disabled = true;
}

static bool ivfpq_id_map_init(ivf_id_map_t *map, size_t cap) {
  if (cap < 16U) {
    cap = 16U;
  }
  if (cap > SIZE_MAX / sizeof(uint64_t)) {
    return false;
  }
  map->keys = calloc(cap, sizeof(uint64_t));
  map->list_ids = calloc(cap, sizeof(uint32_t));
  map->item_idxs = calloc(cap, sizeof(uint32_t));
  map->states = calloc(cap, sizeof(uint8_t));
  if (!map->keys || !map->list_ids || !map->item_idxs || !map->states) {
    ivfpq_id_map_free(map);
    return false;
  }
  map->cap = cap;
  map->used = 0U;
  map->tombstones = 0U;
  return true;
}

static bool ivfpq_id_map_rehash(ivf_id_map_t *map, size_t new_cap) {
  ivf_id_map_t next;
  memset(&next, 0, sizeof(next));
  if (!ivfpq_id_map_init(&next, new_cap)) {
    return false;
  }
  size_t mask = next.cap - 1U;
  for (size_t i = 0U; i < map->cap; i++) {
    if (map->states[i] == IVF_MAP_OCCUPIED) {
      size_t idx = (size_t)ivfpq_hash_u64(map->keys[i]) & mask;
      while (next.states[idx] == IVF_MAP_OCCUPIED) {
        idx = (idx + 1U) & mask;
      }
      next.keys[idx] = map->keys[i];
      next.list_ids[idx] = map->list_ids[i];
      next.item_idxs[idx] = map->item_idxs[i];
      next.states[idx] = IVF_MAP_OCCUPIED;
      next.used++;
    }
  }
  ivfpq_id_map_free(map);
  *map = next;
  return true;
}

static nbase_status_t ivfpq_id_map_ensure(nbase_ivfpq_t *index, size_t extra) {
  if (index->map_disabled) {
    return NBASE_OK;
  }
  ivf_id_map_t *map = &index->id_map;
  if (extra > SIZE_MAX - map->used) {
    return NBASE_ERR_NOMEM;
  }
  size_t needed_used = map->used + extra;
  if (needed_used == 0U && map->cap == 0U) {
    return NBASE_OK;
  }
  if (map->cap == 0U) {
    size_t target_cap = 16U;
    while (needed_used >= ivfpq_map_limit(target_cap, 7U, 10U)) {
      if (target_cap > SIZE_MAX / 2U) {
        return NBASE_ERR_NOMEM;
      }
      target_cap *= 2U;
    }
    return ivfpq_id_map_init(map, target_cap) ? NBASE_OK : NBASE_ERR_NOMEM;
  }

  if (extra > SIZE_MAX - (map->used + map->tombstones)) {
    return NBASE_ERR_NOMEM;
  }
  size_t total_slots = map->used + map->tombstones + extra;
  if (total_slots < ivfpq_map_limit(map->cap, 7U, 10U)) {
    return NBASE_OK;
  }

  size_t target_cap = map->cap;
  if (needed_used >= ivfpq_map_limit(target_cap, 5U, 10U)) {
    while (needed_used >= ivfpq_map_limit(target_cap, 7U, 10U)) {
      if (target_cap > SIZE_MAX / 2U) {
        return NBASE_ERR_NOMEM;
      }
      target_cap *= 2U;
    }
  }
  return ivfpq_id_map_rehash(map, target_cap) ? NBASE_OK : NBASE_ERR_NOMEM;
}

static bool ivfpq_id_map_find(
    const ivf_id_map_t *map,
    uint64_t id,
    uint32_t *out_list_id,
    uint32_t *out_item_idx) {
  if (map->cap == 0U || map->used == 0U) {
    return false;
  }
  size_t mask = map->cap - 1U;
  size_t idx = (size_t)ivfpq_hash_u64(id) & mask;
  for (size_t probe = 0U; probe < map->cap; probe++) {
    uint8_t st = map->states[idx];
    if (st == IVF_MAP_EMPTY) {
      return false;
    }
    if (st == IVF_MAP_OCCUPIED && map->keys[idx] == id) {
      if (out_list_id) {
        *out_list_id = map->list_ids[idx];
      }
      if (out_item_idx) {
        *out_item_idx = map->item_idxs[idx];
      }
      return true;
    }
    idx = (idx + 1U) & mask;
  }
  return false;
}

static void ivfpq_id_map_insert_or_disable(
    nbase_ivfpq_t *index,
    uint64_t id,
    uint32_t list_id,
    uint32_t item_idx) {
  if (index->map_disabled || index->id_map.cap == 0U) {
    return;
  }
  ivf_id_map_t *map = &index->id_map;
  size_t mask = map->cap - 1U;
  size_t idx = (size_t)ivfpq_hash_u64(id) & mask;
  size_t first_deleted = SIZE_MAX;
  for (size_t probe = 0U; probe < map->cap; probe++) {
    uint8_t st = map->states[idx];
    if (st == IVF_MAP_EMPTY) {
      size_t dst = (first_deleted != SIZE_MAX) ? first_deleted : idx;
      if (first_deleted != SIZE_MAX) {
        map->tombstones--;
      }
      map->keys[dst] = id;
      map->list_ids[dst] = list_id;
      map->item_idxs[dst] = item_idx;
      map->states[dst] = IVF_MAP_OCCUPIED;
      map->used++;
      return;
    }
    if (st == IVF_MAP_DELETED) {
      if (first_deleted == SIZE_MAX) {
        first_deleted = idx;
      }
    } else if (map->keys[idx] == id) {
      ivfpq_id_map_disable(index);
      return;
    }
    idx = (idx + 1U) & mask;
  }
  if (first_deleted != SIZE_MAX) {
    map->tombstones--;
    map->keys[first_deleted] = id;
    map->list_ids[first_deleted] = list_id;
    map->item_idxs[first_deleted] = item_idx;
    map->states[first_deleted] = IVF_MAP_OCCUPIED;
    map->used++;
    return;
  }
  ivfpq_id_map_disable(index);
}

static void ivfpq_id_map_update_loc(
    ivf_id_map_t *map,
    uint64_t id,
    uint32_t list_id,
    uint32_t item_idx) {
  if (map->cap == 0U) {
    return;
  }
  size_t mask = map->cap - 1U;
  size_t idx = (size_t)ivfpq_hash_u64(id) & mask;
  for (size_t probe = 0U; probe < map->cap; probe++) {
    uint8_t st = map->states[idx];
    if (st == IVF_MAP_EMPTY) {
      return;
    }
    if (st == IVF_MAP_OCCUPIED && map->keys[idx] == id) {
      map->list_ids[idx] = list_id;
      map->item_idxs[idx] = item_idx;
      return;
    }
    idx = (idx + 1U) & mask;
  }
}

static bool ivfpq_id_map_remove(
    ivf_id_map_t *map,
    uint64_t id,
    uint32_t *out_list_id,
    uint32_t *out_item_idx) {
  if (map->cap == 0U || map->used == 0U) {
    return false;
  }
  size_t mask = map->cap - 1U;
  size_t idx = (size_t)ivfpq_hash_u64(id) & mask;
  for (size_t probe = 0U; probe < map->cap; probe++) {
    uint8_t st = map->states[idx];
    if (st == IVF_MAP_EMPTY) {
      return false;
    }
    if (st == IVF_MAP_OCCUPIED && map->keys[idx] == id) {
      if (out_list_id) {
        *out_list_id = map->list_ids[idx];
      }
      if (out_item_idx) {
        *out_item_idx = map->item_idxs[idx];
      }
      map->states[idx] = IVF_MAP_DELETED;
      map->used--;
      map->tombstones++;
      return true;
    }
    idx = (idx + 1U) & mask;
  }
  return false;
}

static nbase_status_t ivfpq_id_map_rebuild(nbase_ivfpq_t *index) {
  ivfpq_id_map_free(&index->id_map);
  index->map_disabled = false;
  if (index->count == 0ULL) {
    return NBASE_OK;
  }
  if (index->count > (uint64_t)SIZE_MAX) {
    return NBASE_ERR_NOMEM;
  }
  nbase_status_t st = ivfpq_id_map_ensure(index, (size_t)index->count);
  if (st != NBASE_OK) {
    return st;
  }
  for (uint32_t c = 0U; c < index->nlist && !index->map_disabled; c++) {
    const ivf_list_t *list = &index->lists[c];
    for (uint32_t j = 0U; j < list->len && !index->map_disabled; j++) {
      ivfpq_id_map_insert_or_disable(index, list->ids[j], c, j);
    }
  }
  return NBASE_OK;
}

typedef struct probe_cand {
  uint32_t list_id;
  float dist;
} probe_cand_t;

static int cmp_probe_asc(const void *pa, const void *pb) {
  const probe_cand_t *a = (const probe_cand_t *)pa;
  const probe_cand_t *b = (const probe_cand_t *)pb;
  if (a->dist < b->dist) {
    return -1;
  }
  if (a->dist > b->dist) {
    return 1;
  }
  if (a->list_id < b->list_id) {
    return -1;
  }
  if (a->list_id > b->list_id) {
    return 1;
  }
  return 0;
}

static bool ivf_metric_supported(nbase_metric_t metric) {
  return metric == NBASE_METRIC_EUCLIDEAN || metric == NBASE_METRIC_COSINE || metric == NBASE_METRIC_INNER_PRODUCT;
}

static void normalize_vec(const float *src, float *dst, uint32_t dim) {
  float norm2 = 0.0f;
  for (uint32_t i = 0U; i < dim; i++) {
    norm2 += src[i] * src[i];
  }
  if (norm2 > 0.0f) {
    float inv = 1.0f / sqrtf(norm2);
    for (uint32_t i = 0U; i < dim; i++) {
      dst[i] = src[i] * inv;
    }
  } else {
    memset(dst, 0, (size_t)dim * sizeof(float));
  }
}

static nbase_status_t build_dot_lut(const nbase_pq_t *pq, const float *query, float *out_lut) {
  uint32_t m_sub = nbase_pq_num_subvectors(pq);
  uint32_t k_cent = nbase_pq_num_centroids(pq);
  uint32_t sub_dim = nbase_pq_dim(pq) / m_sub;
  const float *codebooks = nbase_pq_codebooks(pq);

  for (uint32_t m = 0U; m < m_sub; m++) {
    const float *q_sub = query + (size_t)m * (size_t)sub_dim;
    const float *cb_m = codebooks + (size_t)m * (size_t)k_cent * (size_t)sub_dim;
    float *lut_row = out_lut + (size_t)m * (size_t)k_cent;
    nbase_status_t st = nbase_distance_batch(
        NBASE_METRIC_INNER_PRODUCT, q_sub, cb_m, k_cent, sub_dim, lut_row);
    if (st != NBASE_OK) {
      return st;
    }
    for (uint32_t c = 0U; c < k_cent; c++) {
      lut_row[c] = -lut_row[c];
    }
  }
  return NBASE_OK;
}

typedef struct res_maxheap {
  nbase_result_t *data;
  uint32_t len;
  uint32_t cap;
} res_maxheap_t;

static bool res_higher(nbase_result_t a, nbase_result_t b) {
  return a.distance > b.distance || (a.distance == b.distance && a.id > b.id);
}

static void res_heap_push_bounded(res_maxheap_t *h, uint64_t id, float dist) {
  nbase_result_t item;
  item.id = id;
  item.distance = dist;
  if (h->len < h->cap) {
    uint32_t idx = h->len++;
    while (idx > 0U) {
      uint32_t parent = (idx - 1U) / 2U;
      if (!res_higher(item, h->data[parent])) {
        break;
      }
      h->data[idx] = h->data[parent];
      idx = parent;
    }
    h->data[idx] = item;
  } else if (h->len > 0U && res_higher(h->data[0], item)) {
    uint32_t idx = 0U;
    while (true) {
      uint32_t left = 2U * idx + 1U;
      if (left >= h->len) {
        break;
      }
      uint32_t right = left + 1U;
      uint32_t best = left;
      if (right < h->len && res_higher(h->data[right], h->data[left])) {
        best = right;
      }
      if (!res_higher(h->data[best], item)) {
        break;
      }
      h->data[idx] = h->data[best];
      idx = best;
    }
    h->data[idx] = item;
  }
}

nbase_ivfpq_config_t nbase_ivfpq_config_default(uint32_t dim, uint32_t nlist, uint32_t num_subvectors) {
  nbase_ivfpq_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.dim = dim;
  cfg.metric = NBASE_METRIC_EUCLIDEAN;
  cfg.nlist = nlist;
  cfg.num_subvectors = num_subvectors;
  cfg.num_centroids = 256U;
  cfg.max_iters = 20U;
  cfg.seed = 0x4956465051534545ULL;
  return cfg;
}

static int ivfpq_rwlock_init(pthread_rwlock_t *rw) {
#if defined(__GLIBC__) && defined(PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP)
  pthread_rwlockattr_t attr;
  if (pthread_rwlockattr_init(&attr) == 0) {
    (void)pthread_rwlockattr_setkind_np(&attr, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP);
    int rc = pthread_rwlock_init(rw, &attr);
    (void)pthread_rwlockattr_destroy(&attr);
    return rc;
  }
#endif
  return pthread_rwlock_init(rw, NULL);
}

nbase_status_t nbase_ivfpq_train(
    const nbase_ivfpq_config_t *cfg,
    const float *train_vectors,
    uint32_t train_count,
    nbase_ivfpq_t **out_index) {
  if (!cfg || !train_vectors || !out_index) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_index = NULL;

  if (!nbase_metric_is_valid(cfg->metric)) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (!ivf_metric_supported(cfg->metric)) {
    return NBASE_ERR_UNSUPPORTED;
  }
  if (cfg->dim == 0U || cfg->dim > NBASE_MAX_DIM || cfg->nlist == 0U || train_count < cfg->nlist ||
      cfg->num_subvectors == 0U || (cfg->dim % cfg->num_subvectors) != 0U ||
      cfg->num_centroids == 0U || cfg->num_centroids > 256U || train_count < cfg->num_centroids) {
    return NBASE_ERR_INVALID_ARG;
  }

  size_t vec_floats = (size_t)train_count * (size_t)cfg->dim;
  size_t coarse_floats = (size_t)cfg->nlist * (size_t)cfg->dim;
  if (vec_floats > SIZE_MAX / sizeof(float) || coarse_floats > SIZE_MAX / sizeof(float)) {
    return NBASE_ERR_NOMEM;
  }
  for (uint32_t i = 0U; i < train_count; i++) {
    if (!nbase_vec_is_finite(train_vectors + (size_t)i * (size_t)cfg->dim, cfg->dim)) {
      return NBASE_ERR_INVALID_VECTOR;
    }
  }

  float *work = malloc(vec_floats * sizeof(float));
  float *coarse = malloc(coarse_floats * sizeof(float));
  uint32_t *assignments = malloc((size_t)train_count * sizeof(uint32_t));
  if (!work || !coarse || !assignments) {
    free(work);
    free(coarse);
    free(assignments);
    return NBASE_ERR_NOMEM;
  }

  if (cfg->metric == NBASE_METRIC_COSINE) {
    for (uint32_t i = 0U; i < train_count; i++) {
      normalize_vec(train_vectors + (size_t)i * (size_t)cfg->dim, work + (size_t)i * (size_t)cfg->dim, cfg->dim);
    }
  } else {
    memcpy(work, train_vectors, vec_floats * sizeof(float));
  }

  uint32_t iters = cfg->max_iters == 0U ? 20U : cfg->max_iters;
  uint64_t seed = cfg->seed == 0ULL ? 0x4956465051534545ULL : cfg->seed;
  nbase_status_t st = nbase_kmeans_train(work, train_count, cfg->dim, cfg->nlist, iters, seed, coarse, assignments);
  if (st != NBASE_OK) {
    free(work);
    free(coarse);
    free(assignments);
    return st;
  }

  /* Replace work in-place with residual vectors r = x - coarse[assignments[i]]. */
  for (uint32_t i = 0U; i < train_count; i++) {
    float *r = work + (size_t)i * (size_t)cfg->dim;
    const float *c = coarse + (size_t)assignments[i] * (size_t)cfg->dim;
    for (uint32_t d = 0U; d < cfg->dim; d++) {
      r[d] -= c[d];
    }
  }
  free(assignments);

  nbase_pq_t *pq = NULL;
  st = nbase_pq_train(work, train_count, cfg->dim, cfg->num_subvectors, cfg->num_centroids, iters, seed ^ 0x9E3779B97F4A7C15ULL, &pq);
  free(work);
  if (st != NBASE_OK) {
    free(coarse);
    return st;
  }

  nbase_ivfpq_t *index = calloc(1, sizeof(*index));
  ivf_list_t *lists = calloc((size_t)cfg->nlist, sizeof(ivf_list_t));
  if (!index || !lists) {
    free(index);
    free(lists);
    free(coarse);
    nbase_pq_destroy(pq);
    return NBASE_ERR_NOMEM;
  }

  index->dim = cfg->dim;
  index->metric = cfg->metric;
  index->nlist = cfg->nlist;
  index->num_subvectors = cfg->num_subvectors;
  index->num_centroids = cfg->num_centroids;
  index->count = 0ULL;
  index->coarse_centroids = coarse;
  index->pq = pq;
  index->lists = lists;
  if (ivfpq_rwlock_init(&index->rwlock) != 0) {
    nbase_ivfpq_destroy(index);
    return NBASE_ERR_NOMEM;
  }
  index->rwlock_init = true;

  *out_index = index;
  return NBASE_OK;
}

static int cmp_u64_asc(const void *pa, const void *pb) {
  uint64_t a = *(const uint64_t *)pa;
  uint64_t b = *(const uint64_t *)pb;
  return (a > b) - (a < b);
}

static nbase_status_t ivfpq_encode_and_reserve(
    nbase_ivfpq_t *index,
    const float *src,
    float *vec_buf,
    float *res_buf,
    float *coarse_dists,
    uint8_t *code_buf,
    uint32_t *out_list_id) {
  if (index->metric == NBASE_METRIC_COSINE) {
    normalize_vec(src, vec_buf, index->dim);
  } else {
    memcpy(vec_buf, src, (size_t)index->dim * sizeof(float));
  }

  nbase_status_t st = nbase_distance_batch(
      NBASE_METRIC_SQUARED_EUCLIDEAN,
      vec_buf,
      index->coarse_centroids,
      index->nlist,
      index->dim,
      coarse_dists);
  if (st != NBASE_OK) {
    return st;
  }

  uint32_t list_id = 0U;
  float best_cd = FLT_MAX;
  for (uint32_t c = 0U; c < index->nlist; c++) {
    if (coarse_dists[c] < best_cd) {
      best_cd = coarse_dists[c];
      list_id = c;
    }
  }
  const float *cent = index->coarse_centroids + (size_t)list_id * (size_t)index->dim;
  for (uint32_t d = 0U; d < index->dim; d++) {
    res_buf[d] = vec_buf[d] - cent[d];
  }

  st = nbase_pq_encode(index->pq, res_buf, 1U, code_buf);
  if (st != NBASE_OK) {
    return st;
  }

  ivf_list_t *list = &index->lists[list_id];
  if (list->len == list->cap) {
    uint32_t new_cap = list->cap == 0U ? 16U : list->cap * 2U;
    uint64_t *next_ids = realloc(list->ids, (size_t)new_cap * sizeof(uint64_t));
    if (next_ids) {
      list->ids = next_ids;
    }
    uint8_t *next_codes = realloc(list->codes, (size_t)new_cap * (size_t)index->num_subvectors);
    if (next_codes) {
      list->codes = next_codes;
    }
    if (!next_ids || !next_codes) {
      return NBASE_ERR_NOMEM;
    }
    list->cap = new_cap;
  }

  *out_list_id = list_id;
  return NBASE_OK;
}

static uint64_t ivfpq_delete_unlocked(nbase_ivfpq_t *index, uint64_t id) {
  if (!index->map_disabled) {
    uint32_t c = 0U;
    uint32_t j = 0U;
    if (!ivfpq_id_map_remove(&index->id_map, id, &c, &j)) {
      return 0ULL;
    }
    ivf_list_t *list = &index->lists[c];
    uint32_t last = list->len - 1U;
    if (j != last) {
      uint64_t moved_id = list->ids[last];
      list->ids[j] = moved_id;
      memcpy(
          list->codes + (size_t)j * (size_t)index->num_subvectors,
          list->codes + (size_t)last * (size_t)index->num_subvectors,
          index->num_subvectors);
      ivfpq_id_map_update_loc(&index->id_map, moved_id, c, j);
    }
    list->len--;
    index->count--;
    return 1ULL;
  }

  uint64_t removed = 0ULL;
  for (uint32_t c = 0U; c < index->nlist; c++) {
    ivf_list_t *list = &index->lists[c];
    for (uint32_t j = 0U; j < list->len;) {
      if (list->ids[j] == id) {
        uint32_t last = list->len - 1U;
        if (j != last) {
          list->ids[j] = list->ids[last];
          memcpy(
              list->codes + (size_t)j * (size_t)index->num_subvectors,
              list->codes + (size_t)last * (size_t)index->num_subvectors,
              index->num_subvectors);
        }
        list->len--;
        index->count--;
        removed++;
      } else {
        j++;
      }
    }
  }
  return removed;
}

typedef struct ivf_add_prep_ctx {
  const nbase_ivfpq_t *index;
  const float *vectors;
  uint32_t count;
  uint32_t total_workers;
  uint32_t *out_list_ids;
  float *out_residuals;
  nbase_status_t statuses[4];
} ivf_add_prep_ctx_t;

typedef struct ivf_add_prep_arg {
  ivf_add_prep_ctx_t *ctx;
  uint32_t tid;
} ivf_add_prep_arg_t;

static void ivf_add_prep_slice(ivf_add_prep_ctx_t *ctx, uint32_t tid) {
  const nbase_ivfpq_t *index = ctx->index;
  uint32_t start =
      (uint32_t)(((uint64_t)tid * (uint64_t)ctx->count) / (uint64_t)ctx->total_workers);
  uint32_t end =
      (uint32_t)(((uint64_t)(tid + 1U) * (uint64_t)ctx->count) / (uint64_t)ctx->total_workers);
  float *vec_buf = malloc((size_t)index->dim * sizeof(float));
  float *coarse_dists = malloc((size_t)index->nlist * sizeof(float));
  if (!vec_buf || !coarse_dists) {
    free(vec_buf);
    free(coarse_dists);
    ctx->statuses[tid] = NBASE_ERR_NOMEM;
    return;
  }

  nbase_status_t st = NBASE_OK;
  for (uint32_t i = start; i < end; i++) {
    const float *src = ctx->vectors + (size_t)i * (size_t)index->dim;
    if (index->metric == NBASE_METRIC_COSINE) {
      normalize_vec(src, vec_buf, index->dim);
    } else {
      memcpy(vec_buf, src, (size_t)index->dim * sizeof(float));
    }
    st = nbase_distance_batch(
        NBASE_METRIC_SQUARED_EUCLIDEAN,
        vec_buf,
        index->coarse_centroids,
        index->nlist,
        index->dim,
        coarse_dists);
    if (st != NBASE_OK) {
      break;
    }
    uint32_t list_id = 0U;
    float best_cd = FLT_MAX;
    for (uint32_t c = 0U; c < index->nlist; c++) {
      if (coarse_dists[c] < best_cd) {
        best_cd = coarse_dists[c];
        list_id = c;
      }
    }
    ctx->out_list_ids[i] = list_id;
    const float *cent = index->coarse_centroids + (size_t)list_id * (size_t)index->dim;
    float *rdst = ctx->out_residuals + (size_t)i * (size_t)index->dim;
    for (uint32_t d = 0U; d < index->dim; d++) {
      rdst[d] = vec_buf[d] - cent[d];
    }
  }

  free(vec_buf);
  free(coarse_dists);
  ctx->statuses[tid] = st;
}

static void *ivf_add_prep_worker(void *raw) {
  ivf_add_prep_arg_t *arg = (ivf_add_prep_arg_t *)raw;
  ivf_add_prep_slice(arg->ctx, arg->tid);
  return NULL;
}

static nbase_status_t ivfpq_reserve_list(ivf_list_t *list, uint32_t needed, uint32_t num_subvectors) {
  if (needed <= list->cap) {
    return NBASE_OK;
  }
  uint32_t new_cap = (list->cap == 0U) ? 16U : list->cap;
  while (new_cap < needed) {
    if (new_cap > UINT32_MAX / 2U) {
      new_cap = needed;
      break;
    }
    new_cap *= 2U;
  }
  uint64_t *next_ids = realloc(list->ids, (size_t)new_cap * sizeof(uint64_t));
  if (next_ids) {
    list->ids = next_ids;
  }
  uint8_t *next_codes = realloc(list->codes, (size_t)new_cap * (size_t)num_subvectors);
  if (next_codes) {
    list->codes = next_codes;
  }
  if (!next_ids || !next_codes) {
    return NBASE_ERR_NOMEM;
  }
  list->cap = new_cap;
  return NBASE_OK;
}

static uint64_t ivfpq_delete_sorted_unlocked(
    nbase_ivfpq_t *index,
    const uint64_t *sorted,
    size_t uniq) {
  uint64_t removed = 0ULL;
  if (uniq == 0U) {
    return 0ULL;
  }
  if (!index->map_disabled) {
    for (size_t i = 0U; i < uniq; i++) {
      uint32_t c = 0U;
      uint32_t j = 0U;
      if (ivfpq_id_map_remove(&index->id_map, sorted[i], &c, &j)) {
        ivf_list_t *list = &index->lists[c];
        uint32_t last = list->len - 1U;
        if (j != last) {
          uint64_t moved_id = list->ids[last];
          list->ids[j] = moved_id;
          memcpy(
              list->codes + (size_t)j * (size_t)index->num_subvectors,
              list->codes + (size_t)last * (size_t)index->num_subvectors,
              index->num_subvectors);
          ivfpq_id_map_update_loc(&index->id_map, moved_id, c, j);
        }
        list->len--;
        index->count--;
        removed++;
      }
    }
    return removed;
  }

  for (uint32_t c = 0U; c < index->nlist; c++) {
    ivf_list_t *list = &index->lists[c];
    for (uint32_t j = 0U; j < list->len;) {
      if (bsearch(&list->ids[j], sorted, uniq, sizeof(uint64_t), cmp_u64_asc) != NULL) {
        uint32_t last = list->len - 1U;
        if (j != last) {
          list->ids[j] = list->ids[last];
          memcpy(
              list->codes + (size_t)j * (size_t)index->num_subvectors,
              list->codes + (size_t)last * (size_t)index->num_subvectors,
              index->num_subvectors);
        }
        list->len--;
        index->count--;
        removed++;
      } else {
        j++;
      }
    }
  }
  return removed;
}

static nbase_status_t ivfpq_write_batch_unlocked(
    nbase_ivfpq_t *index,
    const uint64_t *ids,
    const float *vectors,
    uint32_t count,
    const uint64_t *sorted_del_ids,
    size_t sorted_del_cnt) {
  if (count >= 32U || (sorted_del_ids != NULL && sorted_del_cnt > 0U)) {
    if ((size_t)count > SIZE_MAX / (size_t)index->dim ||
        (size_t)count > SIZE_MAX / (size_t)index->num_subvectors ||
        ((size_t)count * (size_t)index->dim) > SIZE_MAX / sizeof(float)) {
      return NBASE_ERR_NOMEM;
    }
    uint32_t *list_ids = malloc((size_t)count * sizeof(uint32_t));
    float *residuals = malloc((size_t)count * (size_t)index->dim * sizeof(float));
    uint8_t *all_codes = malloc((size_t)count * (size_t)index->num_subvectors);
    uint32_t *add_counts = calloc((size_t)index->nlist, sizeof(uint32_t));
    if (!list_ids || !residuals || !all_codes || !add_counts) {
      free(list_ids);
      free(residuals);
      free(all_codes);
      free(add_counts);
      return NBASE_ERR_NOMEM;
    }

    ivf_add_prep_ctx_t ctx;
    ctx.index = index;
    ctx.vectors = vectors;
    ctx.count = count;
    ctx.total_workers = 1U;
    ctx.out_list_ids = list_ids;
    ctx.out_residuals = residuals;
    for (uint32_t w = 0U; w < 4U; w++) {
      ctx.statuses[w] = NBASE_OK;
    }

    uint64_t work = (uint64_t)count * (uint64_t)index->nlist * (uint64_t)index->dim;
    if (count >= 32U && work >= 262144ULL) {
      uint32_t want = count / 16U;
      if (want > 4U) {
        want = 4U;
      }
      if (want < 1U) {
        want = 1U;
      }
      ctx.total_workers = want;
    }

    pthread_t workers[3];
    ivf_add_prep_arg_t args[3];
    uint32_t spawned = 0U;
    if (ctx.total_workers > 1U) {
      for (uint32_t w = 1U; w < ctx.total_workers; w++) {
        args[w - 1U].ctx = &ctx;
        args[w - 1U].tid = w;
        if (pthread_create(&workers[spawned], NULL, ivf_add_prep_worker, &args[w - 1U]) != 0) {
          break;
        }
        spawned++;
      }
    }
    ivf_add_prep_slice(&ctx, 0U);
    for (uint32_t w = spawned + 1U; w < ctx.total_workers; w++) {
      ivf_add_prep_slice(&ctx, w);
    }
    for (uint32_t w = 0U; w < spawned; w++) {
      pthread_join(workers[w], NULL);
    }

    nbase_status_t st = NBASE_OK;
    for (uint32_t w = 0U; w < ctx.total_workers; w++) {
      if (ctx.statuses[w] != NBASE_OK) {
        st = ctx.statuses[w];
        break;
      }
    }
    if (st == NBASE_OK) {
      st = nbase_pq_encode(index->pq, residuals, count, all_codes);
    }
    free(residuals);

    if (st == NBASE_OK) {
      for (uint32_t i = 0U; i < count; i++) {
        add_counts[list_ids[i]]++;
      }
      for (uint32_t c = 0U; c < index->nlist; c++) {
        if (add_counts[c] > 0U) {
          if (index->lists[c].len > UINT32_MAX - add_counts[c]) {
            st = NBASE_ERR_NOMEM;
            break;
          }
          st = ivfpq_reserve_list(
              &index->lists[c], index->lists[c].len + add_counts[c], index->num_subvectors);
          if (st != NBASE_OK) {
            break;
          }
        }
      }
    }
    if (st == NBASE_OK) {
      st = ivfpq_id_map_ensure(index, (size_t)count);
    }
    if (st == NBASE_OK) {
      if (sorted_del_ids != NULL && sorted_del_cnt > 0U) {
        (void)ivfpq_delete_sorted_unlocked(index, sorted_del_ids, sorted_del_cnt);
      }
      for (uint32_t i = 0U; i < count; i++) {
        uint32_t lid = list_ids[i];
        ivf_list_t *list = &index->lists[lid];
        uint32_t pos = list->len;
        list->ids[pos] = ids[i];
        memcpy(
            list->codes + (size_t)pos * (size_t)index->num_subvectors,
            all_codes + (size_t)i * (size_t)index->num_subvectors,
            index->num_subvectors);
        list->len++;
        ivfpq_id_map_insert_or_disable(index, ids[i], lid, pos);
      }
      index->count += (uint64_t)count;
    }

    free(list_ids);
    free(all_codes);
    free(add_counts);
    return st;
  }

  nbase_status_t st = ivfpq_id_map_ensure(index, (size_t)count);
  if (st != NBASE_OK) {
    return st;
  }

  float *vec_buf = malloc((size_t)index->dim * sizeof(float));
  float *res_buf = malloc((size_t)index->dim * sizeof(float));
  float *coarse_dists = malloc((size_t)index->nlist * sizeof(float));
  uint8_t *code_buf = malloc((size_t)index->num_subvectors);
  if (!vec_buf || !res_buf || !coarse_dists || !code_buf) {
    free(vec_buf);
    free(res_buf);
    free(coarse_dists);
    free(code_buf);
    return NBASE_ERR_NOMEM;
  }

  for (uint32_t i = 0U; i < count; i++) {
    const float *src = vectors + (size_t)i * (size_t)index->dim;
    uint32_t list_id = 0U;
    st = ivfpq_encode_and_reserve(
        index, src, vec_buf, res_buf, coarse_dists, code_buf, &list_id);
    if (st != NBASE_OK) {
      break;
    }

    ivf_list_t *list = &index->lists[list_id];
    uint32_t pos = list->len;
    list->ids[pos] = ids[i];
    memcpy(list->codes + (size_t)pos * (size_t)index->num_subvectors, code_buf, index->num_subvectors);
    list->len++;
    index->count++;
    ivfpq_id_map_insert_or_disable(index, ids[i], list_id, pos);
  }

  free(vec_buf);
  free(res_buf);
  free(coarse_dists);
  free(code_buf);
  return st;
}

nbase_status_t nbase_ivfpq_add(
    nbase_ivfpq_t *index,
    const uint64_t *ids,
    const float *vectors,
    uint32_t count) {
  if (!index || (count > 0U && (!ids || !vectors))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (count == 0U) {
    return NBASE_OK;
  }
  for (uint32_t i = 0U; i < count; i++) {
    if (!nbase_vec_is_finite(vectors + (size_t)i * (size_t)index->dim, index->dim)) {
      return NBASE_ERR_INVALID_VECTOR;
    }
  }
  pthread_rwlock_wrlock(&index->rwlock);
  nbase_status_t st = ivfpq_write_batch_unlocked(index, ids, vectors, count, NULL, 0U);
  pthread_rwlock_unlock(&index->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_upsert_batch(
    nbase_ivfpq_t *index,
    const uint64_t *ids,
    const float *vectors,
    uint32_t count) {
  if (!index || (count > 0U && (!ids || !vectors))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (count == 0U) {
    return NBASE_OK;
  }
  for (uint32_t i = 0U; i < count; i++) {
    if (!nbase_vec_is_finite(vectors + (size_t)i * (size_t)index->dim, index->dim)) {
      return NBASE_ERR_INVALID_VECTOR;
    }
  }
  uint64_t *sorted = malloc((size_t)count * sizeof(uint64_t));
  if (!sorted) {
    return NBASE_ERR_NOMEM;
  }
  memcpy(sorted, ids, (size_t)count * sizeof(uint64_t));
  if (count > 1U) {
    qsort(sorted, count, sizeof(uint64_t), cmp_u64_asc);
    for (uint32_t i = 1U; i < count; i++) {
      if (sorted[i] == sorted[i - 1U]) {
        free(sorted);
        return NBASE_ERR_ALREADY_EXISTS;
      }
    }
  }

  pthread_rwlock_wrlock(&index->rwlock);
  nbase_status_t st = ivfpq_write_batch_unlocked(index, ids, vectors, count, sorted, (size_t)count);
  pthread_rwlock_unlock(&index->rwlock);
  free(sorted);
  return st;
}

nbase_status_t nbase_ivfpq_upsert(
    nbase_ivfpq_t *index,
    uint64_t id,
    const float *vec,
    uint32_t dim) {
  if (!index || !vec) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (dim != index->dim) {
    return NBASE_ERR_DIM_MISMATCH;
  }
  if (!nbase_vec_is_finite(vec, dim)) {
    return NBASE_ERR_INVALID_VECTOR;
  }

  float *vec_buf = malloc((size_t)index->dim * sizeof(float));
  float *res_buf = malloc((size_t)index->dim * sizeof(float));
  float *coarse_dists = malloc((size_t)index->nlist * sizeof(float));
  uint8_t *code_buf = malloc((size_t)index->num_subvectors);
  if (!vec_buf || !res_buf || !coarse_dists || !code_buf) {
    free(vec_buf);
    free(res_buf);
    free(coarse_dists);
    free(code_buf);
    return NBASE_ERR_NOMEM;
  }

  pthread_rwlock_wrlock(&index->rwlock);
  uint32_t list_id = 0U;
  nbase_status_t st = ivfpq_id_map_ensure(index, 1U);
  if (st == NBASE_OK) {
    st = ivfpq_encode_and_reserve(
        index, vec, vec_buf, res_buf, coarse_dists, code_buf, &list_id);
  }
  if (st == NBASE_OK) {
    (void)ivfpq_delete_unlocked(index, id);
    ivf_list_t *list = &index->lists[list_id];
    uint32_t pos = list->len;
    list->ids[pos] = id;
    memcpy(list->codes + (size_t)pos * (size_t)index->num_subvectors, code_buf, index->num_subvectors);
    list->len++;
    index->count++;
    ivfpq_id_map_insert_or_disable(index, id, list_id, pos);
  }
  pthread_rwlock_unlock(&index->rwlock);

  free(vec_buf);
  free(res_buf);
  free(coarse_dists);
  free(code_buf);
  return st;
}

nbase_status_t nbase_ivfpq_delete(nbase_ivfpq_t *index, uint64_t id) {
  if (!index) {
    return NBASE_ERR_INVALID_ARG;
  }
  pthread_rwlock_wrlock(&index->rwlock);
  uint64_t removed = ivfpq_delete_unlocked(index, id);
  if (index->count == 0ULL) {
    ivfpq_id_map_free(&index->id_map);
    index->map_disabled = false;
  }
  pthread_rwlock_unlock(&index->rwlock);
  return removed > 0ULL ? NBASE_OK : NBASE_ERR_NOT_FOUND;
}

nbase_status_t nbase_ivfpq_delete_batch(
    nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t count,
    uint32_t *out_deleted) {
  if (!index || (count > 0U && !ids)) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (out_deleted != NULL) {
    *out_deleted = 0U;
  }
  if (count == 0U) {
    return NBASE_OK;
  }

  uint64_t *sorted = malloc((size_t)count * sizeof(uint64_t));
  if (!sorted) {
    return NBASE_ERR_NOMEM;
  }
  memcpy(sorted, ids, (size_t)count * sizeof(uint64_t));
  if (count > 1U) {
    qsort(sorted, count, sizeof(uint64_t), cmp_u64_asc);
  }
  size_t uniq = 0U;
  for (uint32_t i = 0U; i < count; i++) {
    if (uniq == 0U || sorted[i] != sorted[uniq - 1U]) {
      sorted[uniq++] = sorted[i];
    }
  }

  pthread_rwlock_wrlock(&index->rwlock);
  uint64_t removed = ivfpq_delete_sorted_unlocked(index, sorted, uniq);
  if (index->count == 0ULL) {
    ivfpq_id_map_free(&index->id_map);
    index->map_disabled = false;
  }
  pthread_rwlock_unlock(&index->rwlock);
  free(sorted);
  if (out_deleted != NULL) {
    *out_deleted = (removed > (uint64_t)UINT32_MAX) ? UINT32_MAX : (uint32_t)removed;
  }
  return NBASE_OK;
}

bool nbase_ivfpq_contains(const nbase_ivfpq_t *index, uint64_t id) {
  if (!index) {
    return false;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  bool found = false;
  if (!index->map_disabled) {
    found = ivfpq_id_map_find(&index->id_map, id, NULL, NULL);
  } else {
    for (uint32_t c = 0U; c < index->nlist && !found; c++) {
      const ivf_list_t *list = &index->lists[c];
      for (uint32_t j = 0U; j < list->len; j++) {
        if (list->ids[j] == id) {
          found = true;
          break;
        }
      }
    }
  }
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return found;
}

static bool ivfpq_find_code_unlocked(
    const nbase_ivfpq_t *index,
    uint64_t id,
    uint32_t *out_list_id,
    const uint8_t **out_code);

nbase_status_t nbase_ivfpq_contains_batch(
    const nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t count,
    bool *out_found,
    uint32_t *out_existing_count) {
  if (!index || (count > 0U && (!ids || !out_found))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (out_existing_count != NULL) {
    *out_existing_count = 0U;
  }
  if (count == 0U) {
    return NBASE_OK;
  }

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  uint32_t existing = 0U;
  if (!index->map_disabled) {
    for (uint32_t i = 0U; i < count; i++) {
      bool found = ivfpq_id_map_find(&index->id_map, ids[i], NULL, NULL);
      out_found[i] = found;
      if (found) {
        existing++;
      }
    }
  } else {
    for (uint32_t i = 0U; i < count; i++) {
      uint32_t lid = 0U;
      const uint8_t *code = NULL;
      bool found = ivfpq_find_code_unlocked(index, ids[i], &lid, &code);
      out_found[i] = found;
      if (found) {
        existing++;
      }
    }
  }
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  if (out_existing_count != NULL) {
    *out_existing_count = existing;
  }
  return NBASE_OK;
}

nbase_status_t nbase_ivfpq_list_ids(
    const nbase_ivfpq_t *index,
    uint64_t offset,
    uint32_t limit,
    uint64_t *out_ids,
    uint32_t *out_count,
    uint64_t *out_total) {
  if (!index || !out_count || (limit > 0U && !out_ids)) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_count = 0U;

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  uint64_t total = index->count;
  if (out_total) {
    *out_total = total;
  }
  if (total == 0ULL || offset >= total || limit == 0U) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_OK;
  }
  if (total > (uint64_t)(SIZE_MAX / sizeof(uint64_t))) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOMEM;
  }

  uint64_t *all = malloc((size_t)total * sizeof(uint64_t));
  if (!all) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOMEM;
  }

  size_t pos = 0U;
  for (uint32_t c = 0U; c < index->nlist && pos < (size_t)total; c++) {
    const ivf_list_t *list = &index->lists[c];
    for (uint32_t j = 0U; j < list->len && pos < (size_t)total; j++) {
      all[pos++] = list->ids[j];
    }
  }
  pthread_rwlock_unlock(&mutable_idx->rwlock);

  if (pos > 1U) {
    qsort(all, pos, sizeof(uint64_t), cmp_u64_asc);
  }
  if (offset < (uint64_t)pos) {
    uint64_t avail = (uint64_t)pos - offset;
    uint32_t take = (avail > (uint64_t)limit) ? limit : (uint32_t)avail;
    memcpy(out_ids, all + (size_t)offset, (size_t)take * sizeof(uint64_t));
    *out_count = take;
  }
  free(all);
  return NBASE_OK;
}

nbase_status_t nbase_ivfpq_compact(nbase_ivfpq_t *index) {
  if (!index) {
    return NBASE_ERR_INVALID_ARG;
  }
  pthread_rwlock_wrlock(&index->rwlock);
  nbase_status_t st = NBASE_OK;
  for (uint32_t c = 0U; c < index->nlist; c++) {
    ivf_list_t *list = &index->lists[c];
    if (list->len == 0U) {
      free(list->ids);
      free(list->codes);
      list->ids = NULL;
      list->codes = NULL;
      list->cap = 0U;
    } else if (list->cap > list->len) {
      uint64_t *new_ids = realloc(list->ids, (size_t)list->len * sizeof(uint64_t));
      uint8_t *new_codes = realloc(list->codes, (size_t)list->len * (size_t)index->num_subvectors);
      if (new_ids) {
        list->ids = new_ids;
      }
      if (new_codes) {
        list->codes = new_codes;
      }
      if (new_ids || new_codes) {
        list->cap = list->len;
      }
      if (!new_ids || !new_codes) {
        st = NBASE_ERR_NOMEM;
        break;
      }
    }
  }
  if (st == NBASE_OK) {
    if (index->map_disabled) {
      st = ivfpq_id_map_rebuild(index);
    } else if (index->count == 0ULL) {
      ivfpq_id_map_free(&index->id_map);
    } else if (index->id_map.cap > 0U &&
               (index->id_map.tombstones > index->id_map.used ||
                (index->id_map.cap > 64U && index->id_map.used * 4U < index->id_map.cap))) {
      size_t target_cap = 16U;
      while (index->id_map.used >= ivfpq_map_limit(target_cap, 7U, 10U)) {
        if (target_cap > SIZE_MAX / 2U) {
          break;
        }
        target_cap *= 2U;
      }
      if (!ivfpq_id_map_rehash(&index->id_map, target_cap)) {
        st = NBASE_ERR_NOMEM;
      }
    }
  }
  pthread_rwlock_unlock(&index->rwlock);
  return st;
}

typedef struct ivfpq_search_scratch {
  float *q_buf;
  float *q_res;
  float *coarse_dists;
  probe_cand_t *probes;
  float *lut;
  nbase_result_t *heap_buf;
  float *list_dists;
  uint32_t max_list_len;
} ivfpq_search_scratch_t;

static void ivfpq_search_scratch_free(ivfpq_search_scratch_t *s) {
  if (!s) {
    return;
  }
  free(s->q_buf);
  free(s->q_res);
  free(s->coarse_dists);
  free(s->probes);
  free(s->lut);
  free(s->heap_buf);
  free(s->list_dists);
  memset(s, 0, sizeof(*s));
}

static bool ivfpq_search_scratch_prepare(
    ivfpq_search_scratch_t *s,
    const nbase_ivfpq_t *index,
    uint32_t k,
    bool need_list_dists) {
  memset(s, 0, sizeof(*s));
  if (k == 0U || index->count == 0ULL) {
    return true;
  }
  uint32_t max_list_len = 0U;
  if (need_list_dists) {
    for (uint32_t c = 0U; c < index->nlist; c++) {
      if (index->lists[c].len > max_list_len) {
        max_list_len = index->lists[c].len;
      }
    }
  }
  s->q_buf = malloc((size_t)index->dim * sizeof(float));
  s->q_res = malloc((size_t)index->dim * sizeof(float));
  s->coarse_dists = malloc((size_t)index->nlist * sizeof(float));
  s->probes = malloc((size_t)index->nlist * sizeof(probe_cand_t));
  s->lut = malloc((size_t)index->num_subvectors * (size_t)index->num_centroids * sizeof(float));
  s->heap_buf = malloc((size_t)k * sizeof(nbase_result_t));
  if (need_list_dists && max_list_len > 0U) {
    s->list_dists = malloc((size_t)max_list_len * sizeof(float));
    if (!s->list_dists) {
      ivfpq_search_scratch_free(s);
      return false;
    }
  }
  s->max_list_len = max_list_len;
  if (!s->q_buf || !s->q_res || !s->coarse_dists || !s->probes || !s->lut || !s->heap_buf) {
    ivfpq_search_scratch_free(s);
    return false;
  }
  return true;
}

static nbase_status_t ivfpq_search_core_unlocked(
    const nbase_ivfpq_t *index,
    const float *query,
    uint32_t k,
    bool use_radius,
    float max_distance,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    ivfpq_search_scratch_t *scratch,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  *out_count = 0U;
  if (k == 0U || index->count == 0ULL) {
    return NBASE_OK;
  }

  uint32_t eff_probe = (nprobe == 0U) ? 1U : ((nprobe > index->nlist) ? index->nlist : nprobe);
  size_t lut_elems = (size_t)index->num_subvectors * (size_t)index->num_centroids;

  float stack_q_buf[256];
  float stack_q_res[256];
  float stack_coarse_dists[256];
  probe_cand_t stack_probes[256];
  float stack_lut[2048];
  nbase_result_t stack_heap_buf[64];
  float stack_list_dists[512];

  bool using_scratch = (scratch != NULL);
  float *q_buf = using_scratch
                     ? scratch->q_buf
                     : ((index->dim <= 256U) ? stack_q_buf : malloc((size_t)index->dim * sizeof(float)));
  float *q_res = using_scratch
                     ? scratch->q_res
                     : ((index->dim <= 256U) ? stack_q_res : malloc((size_t)index->dim * sizeof(float)));
  float *coarse_dists = using_scratch
                            ? scratch->coarse_dists
                            : ((index->nlist <= 256U) ? stack_coarse_dists
                                                      : malloc((size_t)index->nlist * sizeof(float)));
  probe_cand_t *probes = using_scratch
                             ? scratch->probes
                             : ((index->nlist <= 256U) ? stack_probes
                                                       : malloc((size_t)index->nlist * sizeof(probe_cand_t)));
  float *lut = using_scratch
                   ? scratch->lut
                   : ((lut_elems <= 2048U) ? stack_lut : malloc(lut_elems * sizeof(float)));
  nbase_result_t *heap_buf = using_scratch
                                 ? scratch->heap_buf
                                 : ((k <= 64U) ? stack_heap_buf : malloc((size_t)k * sizeof(nbase_result_t)));

  if (!q_buf || !q_res || !coarse_dists || !probes || !lut || !heap_buf) {
    if (!using_scratch) {
      if (index->dim > 256U) {
        free(q_buf);
        free(q_res);
      }
      if (index->nlist > 256U) {
        free(coarse_dists);
        free(probes);
      }
      if (lut_elems > 2048U) {
        free(lut);
      }
      if (k > 64U) {
        free(heap_buf);
      }
    }
    return NBASE_ERR_NOMEM;
  }

  if (index->metric == NBASE_METRIC_COSINE) {
    normalize_vec(query, q_buf, index->dim);
  } else {
    memcpy(q_buf, query, (size_t)index->dim * sizeof(float));
  }

  nbase_metric_t coarse_metric = (index->metric == NBASE_METRIC_INNER_PRODUCT)
                                     ? NBASE_METRIC_INNER_PRODUCT
                                     : NBASE_METRIC_SQUARED_EUCLIDEAN;
  nbase_status_t st = nbase_distance_batch(
      coarse_metric, q_buf, index->coarse_centroids, index->nlist, index->dim, coarse_dists);
  if (st != NBASE_OK) {
    if (!using_scratch) {
      if (index->dim > 256U) {
        free(q_buf);
        free(q_res);
      }
      if (index->nlist > 256U) {
        free(coarse_dists);
        free(probes);
      }
      if (lut_elems > 2048U) {
        free(lut);
      }
      if (k > 64U) {
        free(heap_buf);
      }
    }
    return st;
  }
  for (uint32_t c = 0U; c < index->nlist; c++) {
    probes[c].list_id = c;
    probes[c].dist = coarse_dists[c];
  }
  if (eff_probe <= 8U && index->nlist > 8U) {
    for (uint32_t p = 0U; p < eff_probe; p++) {
      uint32_t best = p;
      for (uint32_t j = p + 1U; j < index->nlist; j++) {
        if (probes[j].dist < probes[best].dist ||
            (probes[j].dist == probes[best].dist && probes[j].list_id < probes[best].list_id)) {
          best = j;
        }
      }
      if (best != p) {
        probe_cand_t tmp = probes[p];
        probes[p] = probes[best];
        probes[best] = tmp;
      }
    }
  } else {
    qsort(probes, index->nlist, sizeof(probe_cand_t), cmp_probe_asc);
  }

  float *list_dists = NULL;
  bool alloc_list_dists = false;
  if (filter == NULL) {
    uint32_t max_list_len = 0U;
    for (uint32_t p = 0U; p < eff_probe; p++) {
      uint32_t llen = index->lists[probes[p].list_id].len;
      if (llen > max_list_len) {
        max_list_len = llen;
      }
    }
    if (max_list_len > 0U) {
      if (using_scratch) {
        if (scratch->list_dists && max_list_len <= scratch->max_list_len) {
          list_dists = scratch->list_dists;
        } else {
          list_dists = malloc((size_t)max_list_len * sizeof(float));
          alloc_list_dists = true;
        }
      } else if (max_list_len <= 512U) {
        list_dists = stack_list_dists;
      } else {
        list_dists = malloc((size_t)max_list_len * sizeof(float));
        alloc_list_dists = true;
      }
      if (!list_dists) {
        if (!using_scratch) {
          if (index->dim > 256U) {
            free(q_buf);
            free(q_res);
          }
          if (index->nlist > 256U) {
            free(coarse_dists);
            free(probes);
          }
          if (lut_elems > 2048U) {
            free(lut);
          }
          if (k > 64U) {
            free(heap_buf);
          }
        }
        return NBASE_ERR_NOMEM;
      }
    }
  }

  res_maxheap_t heap = {heap_buf, 0U, k};
  nbase_dist_fn ip_fn = nbase_get_distance_fn(NBASE_METRIC_INNER_PRODUCT);

  if (index->metric == NBASE_METRIC_INNER_PRODUCT) {
    st = build_dot_lut(index->pq, q_buf, lut);
  }

  for (uint32_t p = 0U; p < eff_probe && st == NBASE_OK; p++) {
    uint32_t list_id = probes[p].list_id;
    const ivf_list_t *list = &index->lists[list_id];
    if (list->len == 0U) {
      continue;
    }

    const float *cent = index->coarse_centroids + (size_t)list_id * (size_t)index->dim;
    if (index->metric == NBASE_METRIC_INNER_PRODUCT) {
      float neg_base_dot = ip_fn(q_buf, cent, index->dim);
      if (filter == NULL) {
        st = nbase_pq_adc_distance_batch(index->pq, lut, list->codes, list->len, list_dists);
        for (uint32_t j = 0U; j < list->len && st == NBASE_OK; j++) {
          float d = neg_base_dot - list_dists[j];
          if (!use_radius || d <= max_distance) {
            res_heap_push_bounded(&heap, list->ids[j], d);
          }
        }
      } else {
        for (uint32_t j = 0U; j < list->len; j++) {
          uint64_t mid = list->ids[j];
          if (!filter(mid, filter_ctx)) {
            continue;
          }
          float res_dot = nbase_pq_adc_distance(index->pq, lut, list->codes + (size_t)j * (size_t)index->num_subvectors);
          float d = neg_base_dot - res_dot;
          if (!use_radius || d <= max_distance) {
            res_heap_push_bounded(&heap, mid, d);
          }
        }
      }
    } else {
      for (uint32_t d = 0U; d < index->dim; d++) {
        q_res[d] = q_buf[d] - cent[d];
      }
      st = nbase_pq_build_lut(index->pq, q_res, lut);
      if (st != NBASE_OK) {
        break;
      }
      if (filter == NULL) {
        st = nbase_pq_adc_distance_batch(index->pq, lut, list->codes, list->len, list_dists);
        for (uint32_t j = 0U; j < list->len && st == NBASE_OK; j++) {
          float l2_sq = list_dists[j];
          float d = (index->metric == NBASE_METRIC_COSINE) ? (0.5f * fmaxf(0.0f, l2_sq)) : sqrtf(fmaxf(0.0f, l2_sq));
          if (!use_radius || d <= max_distance) {
            res_heap_push_bounded(&heap, list->ids[j], d);
          }
        }
      } else {
        for (uint32_t j = 0U; j < list->len; j++) {
          uint64_t mid = list->ids[j];
          if (!filter(mid, filter_ctx)) {
            continue;
          }
          float l2_sq = nbase_pq_adc_distance(index->pq, lut, list->codes + (size_t)j * (size_t)index->num_subvectors);
          float d = (index->metric == NBASE_METRIC_COSINE) ? (0.5f * fmaxf(0.0f, l2_sq)) : sqrtf(fmaxf(0.0f, l2_sq));
          if (!use_radius || d <= max_distance) {
            res_heap_push_bounded(&heap, mid, d);
          }
        }
      }
    }
  }

  if (st == NBASE_OK && heap.len > 0U) {
    qsort(heap.data, heap.len, sizeof(nbase_result_t), nbase_cmp_result_asc);
    memcpy(out_results, heap.data, (size_t)heap.len * sizeof(nbase_result_t));
    *out_count = heap.len;
  }

  if (alloc_list_dists) {
    free(list_dists);
  }
  if (!using_scratch) {
    if (index->dim > 256U) {
      free(q_buf);
      free(q_res);
    }
    if (index->nlist > 256U) {
      free(coarse_dists);
      free(probes);
    }
    if (lut_elems > 2048U) {
      free(lut);
    }
    if (k > 64U) {
      free(heap_buf);
    }
  }
  return st;
}

nbase_status_t nbase_ivfpq_search_filtered(
    const nbase_ivfpq_t *index,
    const float *query,
    uint32_t k,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  if (!index || !query || !out_count || (k > 0U && !out_results)) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_count = 0U;
  if (!nbase_vec_is_finite(query, index->dim)) {
    return NBASE_ERR_INVALID_VECTOR;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  nbase_status_t st = ivfpq_search_core_unlocked(
      index, query, k, false, 0.0f, nprobe, filter, filter_ctx, NULL, out_results, out_count);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_search_radius(
    const nbase_ivfpq_t *index,
    const float *query,
    float max_distance,
    uint32_t max_results,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  if (!index || !query || !out_count || !isfinite(max_distance) ||
      (max_results > 0U && !out_results)) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_count = 0U;
  if (!nbase_vec_is_finite(query, index->dim)) {
    return NBASE_ERR_INVALID_VECTOR;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  nbase_status_t st = ivfpq_search_core_unlocked(
      index, query, max_results, true, max_distance, nprobe, filter, filter_ctx, NULL, out_results, out_count);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_search(
    const nbase_ivfpq_t *index,
    const float *query,
    uint32_t k,
    uint32_t nprobe,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  return nbase_ivfpq_search_filtered(index, query, k, nprobe, NULL, NULL, out_results, out_count);
}

typedef struct ivfpq_exclude_id_ctx {
  uint64_t exclude_id;
  nbase_filter_fn inner;
  void *inner_ctx;
} ivfpq_exclude_id_ctx_t;

static bool ivfpq_exclude_id_filter(uint64_t id, void *user_ctx) {
  const ivfpq_exclude_id_ctx_t *ex = (const ivfpq_exclude_id_ctx_t *)user_ctx;
  if (id == ex->exclude_id) {
    return false;
  }
  return ex->inner ? ex->inner(id, ex->inner_ctx) : true;
}

static bool ivfpq_find_code_unlocked(
    const nbase_ivfpq_t *idx,
    uint64_t id,
    uint32_t *out_list_id,
    const uint8_t **out_code) {
  if (!idx->map_disabled) {
    uint32_t lid = 0U;
    uint32_t item_idx = 0U;
    if (!ivfpq_id_map_find(&idx->id_map, id, &lid, &item_idx)) {
      return false;
    }
    *out_list_id = lid;
    *out_code = idx->lists[lid].codes + (size_t)item_idx * (size_t)idx->num_subvectors;
    return true;
  }
  for (uint32_t lid = 0U; lid < idx->nlist; lid++) {
    const ivf_list_t *list = &idx->lists[lid];
    for (uint32_t i = 0U; i < list->len; i++) {
      if (list->ids[i] == id) {
        *out_list_id = lid;
        *out_code = list->codes + (size_t)i * (size_t)idx->num_subvectors;
        return true;
      }
    }
  }
  return false;
}

static nbase_status_t ivfpq_reconstruct_from_code(
    const nbase_ivfpq_t *idx,
    uint32_t list_id,
    const uint8_t *code,
    float *out_vec) {
  nbase_status_t st = nbase_pq_decode(idx->pq, code, 1U, out_vec);
  if (st != NBASE_OK) {
    return st;
  }
  const float *cent = idx->coarse_centroids + (size_t)list_id * (size_t)idx->dim;
  for (uint32_t d = 0U; d < idx->dim; d++) {
    out_vec[d] += cent[d];
  }
  return NBASE_OK;
}

typedef struct ivfpq_batch_ctx {
  const nbase_ivfpq_t *index;
  const float *queries;
  const uint64_t *exclude_ids;
  uint32_t query_count;
  uint32_t k;
  bool use_radius;
  float max_distance;
  uint32_t nprobe;
  nbase_filter_fn filter;
  void *filter_ctx;
  nbase_result_t *out_results;
  uint32_t *out_counts;
  atomic_uint next_q;
  atomic_int first_err;
} ivfpq_batch_ctx_t;

static void *ivfpq_search_batch_worker(void *raw) {
  ivfpq_batch_ctx_t *ctx = (ivfpq_batch_ctx_t *)raw;
  ivfpq_search_scratch_t scratch;
  if (!ivfpq_search_scratch_prepare(
          &scratch, ctx->index, ctx->k, ctx->filter == NULL && ctx->exclude_ids == NULL)) {
    int expected = (int)NBASE_OK;
    (void)atomic_compare_exchange_strong(&ctx->first_err, &expected, (int)NBASE_ERR_NOMEM);
    return NULL;
  }

  while (true) {
    if (atomic_load_explicit(&ctx->first_err, memory_order_acquire) != (int)NBASE_OK) {
      break;
    }
    uint32_t q = atomic_fetch_add_explicit(&ctx->next_q, 1U, memory_order_relaxed);
    if (q >= ctx->query_count) {
      break;
    }
    ivfpq_exclude_id_ctx_t ex = {0ULL, NULL, NULL};
    nbase_filter_fn eff_filter = ctx->filter;
    void *eff_ctx = ctx->filter_ctx;
    if (ctx->exclude_ids != NULL) {
      ex.exclude_id = ctx->exclude_ids[q];
      ex.inner = ctx->filter;
      ex.inner_ctx = ctx->filter_ctx;
      eff_filter = ivfpq_exclude_id_filter;
      eff_ctx = &ex;
    }
    uint32_t got = 0U;
    nbase_status_t st = ivfpq_search_core_unlocked(
        ctx->index,
        ctx->queries + (size_t)q * (size_t)ctx->index->dim,
        ctx->k,
        ctx->use_radius,
        ctx->max_distance,
        ctx->nprobe,
        eff_filter,
        eff_ctx,
        &scratch,
        ctx->out_results + (size_t)q * (size_t)ctx->k,
        &got);
    ctx->out_counts[q] = got;
    if (st != NBASE_OK) {
      int expected = (int)NBASE_OK;
      (void)atomic_compare_exchange_strong(&ctx->first_err, &expected, (int)st);
      break;
    }
  }

  ivfpq_search_scratch_free(&scratch);
  return NULL;
}

static nbase_status_t ivfpq_dispatch_batch_workers_unlocked(
    ivfpq_batch_ctx_t *ctx,
    uint32_t num_threads) {
  uint32_t workers = (num_threads == 0U) ? 4U : num_threads;
  if (workers > 8U) {
    workers = 8U;
  }
  if (workers > ctx->query_count) {
    workers = ctx->query_count;
  }
  atomic_init(&ctx->next_q, 0U);
  atomic_init(&ctx->first_err, (int)NBASE_OK);

  pthread_t tids[7];
  uint32_t spawned = 0U;
  for (uint32_t t = 1U; t < workers; t++) {
    if (pthread_create(&tids[spawned], NULL, ivfpq_search_batch_worker, ctx) == 0) {
      spawned++;
    }
  }
  (void)ivfpq_search_batch_worker(ctx);
  for (uint32_t t = 0U; t < spawned; t++) {
    pthread_join(tids[t], NULL);
  }
  return (nbase_status_t)atomic_load_explicit(&ctx->first_err, memory_order_acquire);
}

static nbase_status_t ivfpq_search_batch_internal(
    const nbase_ivfpq_t *index,
    const float *queries,
    uint32_t query_count,
    uint32_t max_results,
    bool use_radius,
    float max_distance,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  if (!index || (use_radius && !isfinite(max_distance))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (query_count == 0U) {
    return NBASE_OK;
  }
  if (!queries || !out_counts || (max_results > 0U && !out_results)) {
    return NBASE_ERR_INVALID_ARG;
  }
  if ((size_t)query_count > SIZE_MAX / (size_t)index->dim ||
      (max_results > 0U && (size_t)query_count > SIZE_MAX / (size_t)max_results)) {
    return NBASE_ERR_NOMEM;
  }
  for (uint32_t q = 0U; q < query_count; q++) {
    out_counts[q] = 0U;
    if (!nbase_vec_is_finite(queries + (size_t)q * (size_t)index->dim, index->dim)) {
      return NBASE_ERR_INVALID_VECTOR;
    }
  }
  if (max_results == 0U) {
    return NBASE_OK;
  }

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);

  ivfpq_batch_ctx_t ctx;
  ctx.index = index;
  ctx.queries = queries;
  ctx.exclude_ids = NULL;
  ctx.query_count = query_count;
  ctx.k = max_results;
  ctx.use_radius = use_radius;
  ctx.max_distance = max_distance;
  ctx.nprobe = nprobe;
  ctx.filter = filter;
  ctx.filter_ctx = filter_ctx;
  ctx.out_results = out_results;
  ctx.out_counts = out_counts;

  nbase_status_t st = ivfpq_dispatch_batch_workers_unlocked(&ctx, num_threads);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_search_batch_filtered(
    const nbase_ivfpq_t *index,
    const float *queries,
    uint32_t query_count,
    uint32_t k,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  return ivfpq_search_batch_internal(
      index, queries, query_count, k, false, 0.0f, nprobe, num_threads, filter, filter_ctx, out_results, out_counts);
}

nbase_status_t nbase_ivfpq_search_radius_batch(
    const nbase_ivfpq_t *index,
    const float *queries,
    uint32_t query_count,
    float max_distance,
    uint32_t max_results,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  return ivfpq_search_batch_internal(
      index,
      queries,
      query_count,
      max_results,
      true,
      max_distance,
      nprobe,
      num_threads,
      filter,
      filter_ctx,
      out_results,
      out_counts);
}

nbase_status_t nbase_ivfpq_search_batch(
    const nbase_ivfpq_t *index,
    const float *queries,
    uint32_t query_count,
    uint32_t k,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  return nbase_ivfpq_search_batch_filtered(
      index, queries, query_count, k, nprobe, num_threads, NULL, NULL, out_results, out_counts);
}

nbase_status_t nbase_ivfpq_reconstruct(
    const nbase_ivfpq_t *index,
    uint64_t id,
    float *out_vec,
    uint32_t dim) {
  if (!index || !out_vec) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (dim != index->dim) {
    return NBASE_ERR_DIM_MISMATCH;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  uint32_t lid = 0U;
  const uint8_t *code = NULL;
  if (!ivfpq_find_code_unlocked(index, id, &lid, &code)) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOT_FOUND;
  }
  nbase_status_t st = ivfpq_reconstruct_from_code(index, lid, code, out_vec);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_reconstruct_batch(
    const nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t count,
    uint32_t dim,
    float *out_vectors,
    bool *out_found) {
  if (!index || (count > 0U && (!ids || !out_vectors || !out_found))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (dim != index->dim) {
    return NBASE_ERR_DIM_MISMATCH;
  }
  if (count == 0U) {
    return NBASE_OK;
  }

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  nbase_status_t st = NBASE_OK;
  for (uint32_t i = 0U; i < count; i++) {
    uint32_t lid = 0U;
    const uint8_t *code = NULL;
    float *dst = out_vectors + (size_t)i * (size_t)dim;
    if (!ivfpq_find_code_unlocked(index, ids[i], &lid, &code)) {
      out_found[i] = false;
      memset(dst, 0, (size_t)dim * sizeof(float));
    } else {
      st = ivfpq_reconstruct_from_code(index, lid, code, dst);
      if (st != NBASE_OK) {
        break;
      }
      out_found[i] = true;
    }
  }
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

static nbase_status_t ivfpq_find_similar_internal(
    const nbase_ivfpq_t *index,
    uint64_t id,
    uint32_t max_results,
    bool use_radius,
    float max_distance,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  if (!index || !out_count || (max_results > 0U && !out_results) ||
      (use_radius && !isfinite(max_distance))) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_count = 0U;

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  uint32_t lid = 0U;
  const uint8_t *code = NULL;
  if (!ivfpq_find_code_unlocked(index, id, &lid, &code)) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOT_FOUND;
  }
  if (max_results == 0U) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_OK;
  }

  float stack_q[256];
  float *qvec = (index->dim <= 256U) ? stack_q : malloc((size_t)index->dim * sizeof(float));
  if (!qvec) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOMEM;
  }
  nbase_status_t st = ivfpq_reconstruct_from_code(index, lid, code, qvec);
  if (st == NBASE_OK) {
    ivfpq_exclude_id_ctx_t ex = {id, filter, filter_ctx};
    st = ivfpq_search_core_unlocked(
        index,
        qvec,
        max_results,
        use_radius,
        max_distance,
        nprobe,
        ivfpq_exclude_id_filter,
        &ex,
        NULL,
        out_results,
        out_count);
  }
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  if (qvec != stack_q) {
    free(qvec);
  }
  return st;
}

nbase_status_t nbase_ivfpq_find_similar(
    const nbase_ivfpq_t *index,
    uint64_t id,
    uint32_t k,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  return ivfpq_find_similar_internal(
      index, id, k, false, 0.0f, nprobe, filter, filter_ctx, out_results, out_count);
}

nbase_status_t nbase_ivfpq_find_similar_radius(
    const nbase_ivfpq_t *index,
    uint64_t id,
    float max_distance,
    uint32_t max_results,
    uint32_t nprobe,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_count) {
  return ivfpq_find_similar_internal(
      index, id, max_results, true, max_distance, nprobe, filter, filter_ctx, out_results, out_count);
}

static nbase_status_t ivfpq_find_similar_batch_internal(
    const nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t id_count,
    uint32_t max_results,
    bool use_radius,
    float max_distance,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  if (!index || (use_radius && !isfinite(max_distance)) ||
      (id_count > 0U && (!ids || !out_counts || (max_results > 0U && !out_results)))) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (id_count == 0U) {
    return NBASE_OK;
  }
  if ((size_t)id_count > SIZE_MAX / (size_t)index->dim ||
      (max_results > 0U && (size_t)id_count > SIZE_MAX / (size_t)max_results)) {
    return NBASE_ERR_NOMEM;
  }
  memset(out_counts, 0, (size_t)id_count * sizeof(uint32_t));

  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);

  if (max_results == 0U) {
    for (uint32_t i = 0U; i < id_count; i++) {
      uint32_t lid = 0U;
      const uint8_t *code = NULL;
      if (!ivfpq_find_code_unlocked(index, ids[i], &lid, &code)) {
        pthread_rwlock_unlock(&mutable_idx->rwlock);
        return NBASE_ERR_NOT_FOUND;
      }
    }
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_OK;
  }

  float *qvecs = malloc((size_t)id_count * (size_t)index->dim * sizeof(float));
  if (!qvecs) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    return NBASE_ERR_NOMEM;
  }

  nbase_status_t st = NBASE_OK;
  for (uint32_t i = 0U; i < id_count; i++) {
    uint32_t lid = 0U;
    const uint8_t *code = NULL;
    if (!ivfpq_find_code_unlocked(index, ids[i], &lid, &code)) {
      st = NBASE_ERR_NOT_FOUND;
      break;
    }
    st = ivfpq_reconstruct_from_code(index, lid, code, qvecs + (size_t)i * (size_t)index->dim);
    if (st != NBASE_OK) {
      break;
    }
  }
  if (st != NBASE_OK) {
    pthread_rwlock_unlock(&mutable_idx->rwlock);
    free(qvecs);
    return st;
  }

  ivfpq_batch_ctx_t ctx;
  ctx.index = index;
  ctx.queries = qvecs;
  ctx.exclude_ids = ids;
  ctx.query_count = id_count;
  ctx.k = max_results;
  ctx.use_radius = use_radius;
  ctx.max_distance = max_distance;
  ctx.nprobe = nprobe;
  ctx.filter = filter;
  ctx.filter_ctx = filter_ctx;
  ctx.out_results = out_results;
  ctx.out_counts = out_counts;

  st = ivfpq_dispatch_batch_workers_unlocked(&ctx, num_threads);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  free(qvecs);
  return st;
}

nbase_status_t nbase_ivfpq_find_similar_batch(
    const nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t id_count,
    uint32_t k,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  return ivfpq_find_similar_batch_internal(
      index,
      ids,
      id_count,
      k,
      false,
      0.0f,
      nprobe,
      num_threads,
      filter,
      filter_ctx,
      out_results,
      out_counts);
}

nbase_status_t nbase_ivfpq_find_similar_radius_batch(
    const nbase_ivfpq_t *index,
    const uint64_t *ids,
    uint32_t id_count,
    float max_distance,
    uint32_t max_results,
    uint32_t nprobe,
    uint32_t num_threads,
    nbase_filter_fn filter,
    void *filter_ctx,
    nbase_result_t *out_results,
    uint32_t *out_counts) {
  return ivfpq_find_similar_batch_internal(
      index,
      ids,
      id_count,
      max_results,
      true,
      max_distance,
      nprobe,
      num_threads,
      filter,
      filter_ctx,
      out_results,
      out_counts);
}

static nbase_status_t ivfpq_save_unlocked(const nbase_ivfpq_t *index, const char *file_path) {

  uint32_t sub_dim = index->dim / index->num_subvectors;
  size_t coarse_bytes = (size_t)index->nlist * (size_t)index->dim * sizeof(float);
  size_t codebook_bytes = (size_t)index->num_subvectors * (size_t)index->num_centroids * (size_t)sub_dim * sizeof(float);
  size_t lens_bytes = (size_t)index->nlist * sizeof(uint32_t);
  size_t max_chunks = 3U + (size_t)index->nlist * 2U;

  uint32_t *list_lens = malloc(lens_bytes);
  nbase_io_chunk_t *chunks = calloc(max_chunks, sizeof(*chunks));
  if (!list_lens || !chunks) {
    free(list_lens);
    free(chunks);
    return NBASE_ERR_NOMEM;
  }

  const float *codebooks = nbase_pq_codebooks(index->pq);
  size_t chunk_cnt = 0U;
  chunks[chunk_cnt++] = (nbase_io_chunk_t){index->coarse_centroids, coarse_bytes};
  chunks[chunk_cnt++] = (nbase_io_chunk_t){codebooks, codebook_bytes};
  chunks[chunk_cnt++] = (nbase_io_chunk_t){list_lens, lens_bytes};

  uint64_t payload_bytes = (uint64_t)coarse_bytes + (uint64_t)codebook_bytes + (uint64_t)lens_bytes;
  for (uint32_t c = 0U; c < index->nlist; c++) {
    uint32_t len = index->lists[c].len;
    list_lens[c] = len;
    if (len > 0U) {
      size_t id_bytes = (size_t)len * sizeof(uint64_t);
      size_t code_bytes = (size_t)len * (size_t)index->num_subvectors;
      chunks[chunk_cnt++] = (nbase_io_chunk_t){index->lists[c].ids, id_bytes};
      chunks[chunk_cnt++] = (nbase_io_chunk_t){index->lists[c].codes, code_bytes};
      payload_bytes += (uint64_t)id_bytes + (uint64_t)code_bytes;
    }
  }

  uint32_t payload_crc = 0U;
  for (size_t i = 0U; i < chunk_cnt; i++) {
    if (chunks[i].len > 0U && chunks[i].ptr != NULL) {
      payload_crc = nbase_crc32_update(payload_crc, chunks[i].ptr, chunks[i].len);
    }
  }

  nbiv_header_t hdr;
  memset(&hdr, 0, sizeof(hdr));
  memcpy(hdr.magic, NBASE_NBIV_MAGIC, 8);
  hdr.version = NBASE_NBIV_VERSION;
  hdr.dim = index->dim;
  hdr.metric = (uint32_t)index->metric;
  hdr.nlist = index->nlist;
  hdr.num_subvectors = index->num_subvectors;
  hdr.num_centroids = index->num_centroids;
  hdr.count = index->count;
  hdr.payload_bytes = payload_bytes;
  hdr.payload_crc32 = payload_crc;
  hdr.header_crc32 = nbase_crc32(&hdr, offsetof(nbiv_header_t, header_crc32));

  nbase_status_t st = nbase_write_file_atomic(file_path, &hdr, sizeof(hdr), chunks, chunk_cnt);
  free(list_lens);
  free(chunks);
  return st;
}

nbase_status_t nbase_ivfpq_save(const nbase_ivfpq_t *index, const char *file_path) {
  if (!index || !file_path || file_path[0] == '\0') {
    return NBASE_ERR_INVALID_ARG;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  nbase_status_t st = ivfpq_save_unlocked(index, file_path);
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return st;
}

nbase_status_t nbase_ivfpq_load(const char *file_path, nbase_ivfpq_t **out_index) {
  if (!file_path || file_path[0] == '\0' || !out_index) {
    return NBASE_ERR_INVALID_ARG;
  }
  *out_index = NULL;

  int fd = open(file_path, O_RDONLY | NBASE_O_BINARY);
  if (fd < 0) {
    return errno == ENOENT ? NBASE_ERR_NOT_FOUND : NBASE_ERR_IO;
  }

  struct stat st_buf;
  if (fstat(fd, &st_buf) != 0) {
    close(fd);
    return NBASE_ERR_IO;
  }
  if (st_buf.st_size < (off_t)sizeof(nbiv_header_t)) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  uint64_t file_size = (uint64_t)st_buf.st_size;

  nbiv_header_t hdr;
  nbase_status_t st = nbase_read_exact(fd, &hdr, sizeof(hdr));
  if (st != NBASE_OK) {
    close(fd);
    return st;
  }
  if (memcmp(hdr.magic, NBASE_NBIV_MAGIC, 8) != 0 || hdr.version != NBASE_NBIV_VERSION) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (hdr.header_crc32 != nbase_crc32(&hdr, offsetof(nbiv_header_t, header_crc32))) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  nbase_metric_t metric = (nbase_metric_t)hdr.metric;
  if (!ivf_metric_supported(metric) || hdr.dim == 0U || hdr.dim > NBASE_MAX_DIM || hdr.nlist == 0U ||
      hdr.num_subvectors == 0U || (hdr.dim % hdr.num_subvectors) != 0U || hdr.num_centroids == 0U || hdr.num_centroids > 256U) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }
  if (file_size != sizeof(nbiv_header_t) + hdr.payload_bytes || hdr.payload_bytes > (uint64_t)SIZE_MAX) {
    close(fd);
    return NBASE_ERR_CORRUPT;
  }

  uint8_t *payload = malloc((size_t)hdr.payload_bytes);
  if (!payload) {
    close(fd);
    return NBASE_ERR_NOMEM;
  }
  st = nbase_read_exact(fd, payload, (size_t)hdr.payload_bytes);
  close(fd);
  if (st != NBASE_OK) {
    free(payload);
    return st;
  }
  if (nbase_crc32(payload, (size_t)hdr.payload_bytes) != hdr.payload_crc32) {
    free(payload);
    return NBASE_ERR_CORRUPT;
  }

  uint32_t sub_dim = hdr.dim / hdr.num_subvectors;
  uint64_t lens_bytes_u64 = (uint64_t)hdr.nlist * (uint64_t)sizeof(uint32_t);
  uint64_t coarse_bytes_u64 = (uint64_t)hdr.nlist * (uint64_t)hdr.dim * (uint64_t)sizeof(float);
  uint64_t codebook_bytes_u64 = (uint64_t)hdr.num_subvectors * (uint64_t)hdr.num_centroids * (uint64_t)sub_dim * (uint64_t)sizeof(float);
  if ((uint64_t)hdr.nlist > hdr.payload_bytes / (uint64_t)sizeof(uint32_t) ||
      (uint64_t)hdr.nlist > hdr.payload_bytes / ((uint64_t)hdr.dim * (uint64_t)sizeof(float)) ||
      coarse_bytes_u64 > hdr.payload_bytes ||
      codebook_bytes_u64 > hdr.payload_bytes - coarse_bytes_u64 ||
      lens_bytes_u64 > hdr.payload_bytes - coarse_bytes_u64 - codebook_bytes_u64) {
    free(payload);
    return NBASE_ERR_CORRUPT;
  }

  size_t coarse_bytes = (size_t)coarse_bytes_u64;
  size_t codebook_bytes = (size_t)codebook_bytes_u64;
  size_t lens_bytes = (size_t)lens_bytes_u64;

  size_t off = 0U;
  float *coarse = malloc(coarse_bytes);
  float *codebooks_tmp = malloc(codebook_bytes);
  uint32_t *list_lens = malloc(lens_bytes);
  if (!coarse || !codebooks_tmp || !list_lens) {
    free(coarse);
    free(codebooks_tmp);
    free(list_lens);
    free(payload);
    return NBASE_ERR_NOMEM;
  }
  memcpy(coarse, payload + off, coarse_bytes);
  off += coarse_bytes;
  memcpy(codebooks_tmp, payload + off, codebook_bytes);
  off += codebook_bytes;

  nbase_pq_t *pq = NULL;
  st = nbase_pq_create_from_codebooks(hdr.dim, hdr.num_subvectors, hdr.num_centroids, codebooks_tmp, &pq);
  free(codebooks_tmp);
  bool coarse_ok = true;
  for (uint32_t c = 0U; c < hdr.nlist && coarse_ok; c++) {
    if (!nbase_vec_is_finite(coarse + (size_t)c * (size_t)hdr.dim, hdr.dim)) {
      coarse_ok = false;
    }
  }
  if (st != NBASE_OK || !coarse_ok) {
    nbase_pq_destroy(pq);
    free(list_lens);
    free(coarse);
    free(payload);
    return st == NBASE_ERR_NOMEM ? NBASE_ERR_NOMEM : NBASE_ERR_CORRUPT;
  }

  memcpy(list_lens, payload + off, lens_bytes);
  off += lens_bytes;

  uint64_t total_len = 0ULL;
  uint64_t expected_list_bytes = 0ULL;
  for (uint32_t c = 0U; c < hdr.nlist; c++) {
    total_len += list_lens[c];
    expected_list_bytes += (uint64_t)list_lens[c] * (sizeof(uint64_t) + (size_t)hdr.num_subvectors);
  }
  if (total_len != hdr.count || (uint64_t)off + expected_list_bytes != hdr.payload_bytes) {
    nbase_pq_destroy(pq);
    free(list_lens);
    free(coarse);
    free(payload);
    return NBASE_ERR_CORRUPT;
  }

  nbase_ivfpq_t *index = calloc(1, sizeof(*index));
  ivf_list_t *lists = calloc((size_t)hdr.nlist, sizeof(ivf_list_t));
  if (!index || !lists) {
    free(index);
    free(lists);
    nbase_pq_destroy(pq);
    free(list_lens);
    free(coarse);
    free(payload);
    return NBASE_ERR_NOMEM;
  }

  index->dim = hdr.dim;
  index->metric = metric;
  index->nlist = hdr.nlist;
  index->num_subvectors = hdr.num_subvectors;
  index->num_centroids = hdr.num_centroids;
  index->count = hdr.count;
  index->coarse_centroids = coarse;
  index->pq = pq;
  index->lists = lists;
  if (ivfpq_rwlock_init(&index->rwlock) != 0) {
    free(list_lens);
    free(payload);
    nbase_ivfpq_destroy(index);
    return NBASE_ERR_NOMEM;
  }
  index->rwlock_init = true;

  for (uint32_t c = 0U; c < hdr.nlist; c++) {
    uint32_t len = list_lens[c];
    if (len == 0U) {
      continue;
    }
    size_t id_bytes = (size_t)len * sizeof(uint64_t);
    size_t code_bytes = (size_t)len * (size_t)hdr.num_subvectors;
    lists[c].ids = malloc(id_bytes);
    lists[c].codes = malloc(code_bytes);
    if (!lists[c].ids || !lists[c].codes) {
      free(list_lens);
      free(payload);
      nbase_ivfpq_destroy(index);
      return NBASE_ERR_NOMEM;
    }
    lists[c].len = len;
    lists[c].cap = len;
    memcpy(lists[c].ids, payload + off, id_bytes);
    off += id_bytes;
    memcpy(lists[c].codes, payload + off, code_bytes);
    off += code_bytes;
  }

  free(list_lens);
  free(payload);
  st = ivfpq_id_map_rebuild(index);
  if (st != NBASE_OK) {
    nbase_ivfpq_destroy(index);
    return st;
  }
  *out_index = index;
  return NBASE_OK;
}

nbase_status_t nbase_ivfpq_stats(const nbase_ivfpq_t *index, nbase_ivfpq_stats_t *out_stats) {
  if (!index || !out_stats) {
    return NBASE_ERR_INVALID_ARG;
  }
  nbase_ivfpq_t *mutable_idx = (nbase_ivfpq_t *)(uintptr_t)index;
  pthread_rwlock_rdlock(&mutable_idx->rwlock);
  out_stats->dim = index->dim;
  out_stats->metric = index->metric;
  out_stats->nlist = index->nlist;
  out_stats->num_subvectors = index->num_subvectors;
  out_stats->num_centroids = index->num_centroids;
  out_stats->count = index->count;
  pthread_rwlock_unlock(&mutable_idx->rwlock);
  return NBASE_OK;
}

void nbase_ivfpq_destroy(nbase_ivfpq_t *index) {
  if (!index) {
    return;
  }
  if (index->rwlock_init) {
    pthread_rwlock_destroy(&index->rwlock);
  }
  if (index->lists) {
    for (uint32_t c = 0U; c < index->nlist; c++) {
      free(index->lists[c].ids);
      free(index->lists[c].codes);
    }
    free(index->lists);
  }
  ivfpq_id_map_free(&index->id_map);
  nbase_pq_destroy(index->pq);
  free(index->coarse_centroids);
  free(index);
}
