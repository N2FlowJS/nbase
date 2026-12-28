#include "nbase.h"
#include "nbase_internal.h"
#include "nbase_mem.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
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
#else
#include <unistd.h>
#endif

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_signal(int sig) {
  (void)sig;
  g_stop_requested = 1;
}

static const char *getenv_nonempty(const char *primary, const char *fallback) {
  const char *v = primary ? getenv(primary) : NULL;
  if (v && v[0] != '\0') {
    return v;
  }
  const char *fb = fallback ? getenv(fallback) : NULL;
  if (fb && fb[0] != '\0') {
    return fb;
  }
  return NULL;
}

static void print_usage(const char *prog) {
  fprintf(
      stderr,
      "Usage: %s [options]\n"
      "  --host <ip>          Bind host (env NBASE_HOST / HOST, default 127.0.0.1)\n"
      "  --port <port>        Listen port (env NBASE_PORT / PORT, default 3000)\n"
      "  --data-dir <dir>     Persistent WAL directory (env NBASE_DATA_DIR / NBASE_DB_PATH)\n"
      "  --dim <dim>          Vector dimension for new DB (env NBASE_DIM / NBASE_VECTOR_SIZE, default 128)\n"
      "  --metric <name>      Distance metric (env NBASE_METRIC, default euclidean)\n"
      "  --workers <n>        Worker threads (env NBASE_WORKERS, default 4)\n"
      "  --ef-construction <n> HNSW build ef_construction for new DB (env NBASE_HNSW_EF_CONSTRUCTION, default 200)\n"
      "  --cache-size <n>     LRU query cache entries (env NBASE_CACHE_SIZE, default 0=off)\n"
      "  --max-body-bytes <n> Max HTTP request body bytes (env NBASE_MAX_BODY_BYTES, default 8 MiB, max 64 MiB)\n"
      "  --max-response-bytes <n> Max NDJSON export response bytes (env NBASE_MAX_RESPONSE_BYTES, default 64 MiB)\n"
      "  --api-key <key>      Optional Bearer API key (env NBASE_API_KEY / NBASE_API_KEYS)\n"
      "  --rate-limit <rps>   Max /api/* requests per sec (env NBASE_RATE_LIMIT, 0=off)\n"
      "  --cors-origin <orig> CORS Access-Control-Allow-Origin (env NBASE_CORS_ORIGIN / NBASE_CORS_ORIGINS)\n"
      "  --studio-dir <dir>   Serve nbase Studio static files from directory (env NBASE_STUDIO_DIR)\n"
      "  --max-active-collections <n> Max loaded non-default collections in RAM (env NBASE_MAX_ACTIVE_COLLECTIONS, 0=unlimited)\n"
      "  --auto-memory        Auto-tune cache/limits from server/cgroup available RAM (default on, env NBASE_AUTO_MEMORY=0/1)\n"
      "  --no-auto-memory     Disable automatic RAM-based tuning\n"
      "  --memory-budget-pct <n> Target RAM budget %% of available memory (env NBASE_MEMORY_BUDGET_PCT, 5..90, default 70)\n"
      "  --wal-checkpoint-mb <n> Auto-checkpoint WAL when >= n MiB (env NBASE_WAL_CHECKPOINT_MB, 0=off, 1..1024)\n"
      "  --auto-compact-tombstones <n> Auto-compact when tombstones >= n (env NBASE_AUTO_COMPACT_TOMBSTONES, 0=off)\n"
      "  --version            Print version and exit\n"
      "  --help               Show this help\n",
      prog);
}

static bool parse_metric(const char *s, nbase_metric_t *out) {
  if (!s) {
    return false;
  }
  if (strcmp(s, "euclidean") == 0) {
    *out = NBASE_METRIC_EUCLIDEAN;
    return true;
  }
  if (strcmp(s, "squared_euclidean") == 0) {
    *out = NBASE_METRIC_SQUARED_EUCLIDEAN;
    return true;
  }
  if (strcmp(s, "cosine") == 0) {
    *out = NBASE_METRIC_COSINE;
    return true;
  }
  if (strcmp(s, "inner_product") == 0 || strcmp(s, "dot") == 0) {
    *out = NBASE_METRIC_INNER_PRODUCT;
    return true;
  }
  if (strcmp(s, "manhattan") == 0) {
    *out = NBASE_METRIC_MANHATTAN;
    return true;
  }
  if (strcmp(s, "chebyshev") == 0) {
    *out = NBASE_METRIC_CHEBYSHEV;
    return true;
  }
  if (strcmp(s, "hamming") == 0) {
    *out = NBASE_METRIC_HAMMING;
    return true;
  }
  return false;
}

static bool parse_u32_arg(const char *s, uint32_t *out) {
  if (!s || !isdigit((unsigned char)s[0])) {
    return false;
  }
  errno = 0;
  char *endp = NULL;
  unsigned long v = strtoul(s, &endp, 10);
  if (errno != 0 || endp == s || *endp != '\0' || v > UINT32_MAX) {
    return false;
  }
  *out = (uint32_t)v;
  return true;
}

static bool parse_size_arg(const char *s, size_t *out) {
  if (!s || !out || !s[0] || s[0] == '-') {
    return false;
  }
  errno = 0;
  char *endp = NULL;
  unsigned long long value = strtoull(s, &endp, 10);
  if (errno != 0 || endp == s || *endp != '\0' || value == 0ULL || value > (unsigned long long)SIZE_MAX) {
    return false;
  }
  *out = (size_t)value;
  return true;
}

int main(int argc, char **argv) {
  const char *host = getenv_nonempty("NBASE_HOST", "HOST");
  const char *port_env = getenv_nonempty("NBASE_PORT", "PORT");
  const char *data_dir = getenv_nonempty("NBASE_DATA_DIR", "NBASE_DB_PATH");
  const char *dim_env = getenv_nonempty("NBASE_DIM", "NBASE_VECTOR_SIZE");
  const char *metric_env = getenv_nonempty("NBASE_METRIC", NULL);
  const char *workers_env = getenv_nonempty("NBASE_WORKERS", NULL);
  const char *ef_con_env = getenv_nonempty("NBASE_HNSW_EF_CONSTRUCTION", "NBASE_EF_CONSTRUCTION");
  const char *cache_env = getenv_nonempty("NBASE_CACHE_SIZE", NULL);
  const char *body_env = getenv_nonempty("NBASE_MAX_BODY_BYTES", NULL);
  const char *response_env = getenv_nonempty("NBASE_MAX_RESPONSE_BYTES", NULL);
  const char *api_key = getenv_nonempty("NBASE_API_KEY", "NBASE_API_KEYS");
  const char *rl_env = getenv_nonempty("NBASE_RATE_LIMIT", NULL);
  const char *cors_origin = getenv_nonempty("NBASE_CORS_ORIGIN", "NBASE_CORS_ORIGINS");
  const char *studio_dir = getenv_nonempty("NBASE_STUDIO_DIR", NULL);
  const char *max_colls_env = getenv_nonempty("NBASE_MAX_ACTIVE_COLLECTIONS", NULL);
  const char *auto_mem_env = getenv_nonempty("NBASE_AUTO_MEMORY", NULL);
  const char *mem_budget_env = getenv_nonempty("NBASE_MEMORY_BUDGET_PCT", NULL);
  const char *wal_ck_env = getenv_nonempty("NBASE_WAL_CHECKPOINT_MB", NULL);
  const char *auto_compact_env = getenv_nonempty("NBASE_AUTO_COMPACT_TOMBSTONES", NULL);

  if (!host || host[0] == '\0') {
    host = "127.0.0.1";
  }
  uint16_t port = 3000U;
  if (port_env && port_env[0] != '\0') {
    uint32_t tmp = 0U;
    if (!parse_u32_arg(port_env, &tmp) || tmp > 65535U) {
      fprintf(stderr, "Invalid NBASE_PORT: %s\n", port_env);
      return 1;
    }
    port = (uint16_t)tmp;
  }

  uint32_t dim = 128U;
  if (dim_env && dim_env[0] != '\0') {
    if (!parse_u32_arg(dim_env, &dim) || dim == 0U || dim > NBASE_MAX_DIM) {
      fprintf(stderr, "Invalid NBASE_DIM: %s\n", dim_env);
      return 1;
    }
  }

  nbase_metric_t metric = NBASE_METRIC_EUCLIDEAN;
  if (metric_env && metric_env[0] != '\0') {
    if (!parse_metric(metric_env, &metric)) {
      fprintf(stderr, "Invalid NBASE_METRIC: %s\n", metric_env);
      return 1;
    }
  }

  uint32_t workers = 4U;
  if (workers_env && workers_env[0] != '\0') {
    if (!parse_u32_arg(workers_env, &workers) || workers == 0U || workers > 32U) {
      fprintf(stderr, "Invalid NBASE_WORKERS: %s\n", workers_env);
      return 1;
    }
  }

  uint32_t ef_construction = 200U;
  if (ef_con_env && ef_con_env[0] != '\0') {
    if (!parse_u32_arg(ef_con_env, &ef_construction) || ef_construction == 0U || ef_construction > 100000U) {
      fprintf(stderr, "Invalid NBASE_HNSW_EF_CONSTRUCTION: %s\n", ef_con_env);
      return 1;
    }
  }

  uint32_t cache_size = 0U;
  size_t max_body_bytes = 0U;
  size_t max_response_bytes = 0U;
  bool cache_explicit = false;
  bool body_explicit = false;
  bool response_explicit = false;
  bool max_colls_explicit = false;
  bool wal_ck_explicit = false;
  bool auto_compact_explicit = false;
  bool auto_memory = true;
  uint32_t mem_budget_pct = 70U;
  uint32_t wal_checkpoint_mb = 0U;
  uint32_t auto_compact_tombstones = 0U;

  if (auto_mem_env && auto_mem_env[0] != '\0') {
    if (strcmp(auto_mem_env, "0") == 0 || strcmp(auto_mem_env, "false") == 0 ||
        strcmp(auto_mem_env, "no") == 0 || strcmp(auto_mem_env, "off") == 0) {
      auto_memory = false;
    } else if (strcmp(auto_mem_env, "1") == 0 || strcmp(auto_mem_env, "true") == 0 ||
               strcmp(auto_mem_env, "yes") == 0 || strcmp(auto_mem_env, "on") == 0) {
      auto_memory = true;
    } else {
      fprintf(stderr, "Invalid NBASE_AUTO_MEMORY: %s\n", auto_mem_env);
      return 1;
    }
  }
  if (mem_budget_env && mem_budget_env[0] != '\0') {
    if (!parse_u32_arg(mem_budget_env, &mem_budget_pct) || mem_budget_pct < 5U || mem_budget_pct > 90U) {
      fprintf(stderr, "Invalid NBASE_MEMORY_BUDGET_PCT (must be 5..90): %s\n", mem_budget_env);
      return 1;
    }
  }
  if (wal_ck_env && wal_ck_env[0] != '\0') {
    if (!parse_u32_arg(wal_ck_env, &wal_checkpoint_mb) || wal_checkpoint_mb > 1024U) {
      fprintf(stderr, "Invalid NBASE_WAL_CHECKPOINT_MB (must be 0..1024): %s\n", wal_ck_env);
      return 1;
    }
    wal_ck_explicit = true;
  }
  if (auto_compact_env && auto_compact_env[0] != '\0') {
    if (!parse_u32_arg(auto_compact_env, &auto_compact_tombstones)) {
      fprintf(stderr, "Invalid NBASE_AUTO_COMPACT_TOMBSTONES: %s\n", auto_compact_env);
      return 1;
    }
    auto_compact_explicit = true;
  }
  if (body_env && body_env[0] != '\0') {
    body_explicit = true;
  }
  if (response_env && response_env[0] != '\0') {
    response_explicit = true;
  }
  if (cache_env && cache_env[0] != '\0') {
    if (!parse_u32_arg(cache_env, &cache_size)) {
      fprintf(stderr, "Invalid NBASE_CACHE_SIZE: %s\n", cache_env);
      return 1;
    }
    cache_explicit = true;
  }

  uint32_t rate_limit = 0U;
  if (rl_env && rl_env[0] != '\0') {
    if (!parse_u32_arg(rl_env, &rate_limit)) {
      fprintf(stderr, "Invalid NBASE_RATE_LIMIT: %s\n", rl_env);
      return 1;
    }
  }

  uint32_t max_active_collections = 0U;
  if (max_colls_env && max_colls_env[0] != '\0') {
    if (!parse_u32_arg(max_colls_env, &max_active_collections)) {
      fprintf(stderr, "Invalid NBASE_MAX_ACTIVE_COLLECTIONS: %s\n", max_colls_env);
      return 1;
    }
    max_colls_explicit = true;
  }

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      print_usage(argv[0]);
      return 0;
    }
    if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
      printf("nbased %s (simd: %s)\n", nbase_version(), nbase_simd_backend());
      return 0;
    }
    if (strcmp(argv[i], "--auto-memory") == 0) {
      auto_memory = true;
      continue;
    }
    if (strcmp(argv[i], "--no-auto-memory") == 0) {
      auto_memory = false;
      continue;
    }
    if (i + 1 >= argc) {
      fprintf(stderr, "Missing value for %s\n", argv[i]);
      return 1;
    }
    if (strcmp(argv[i], "--host") == 0) {
      host = argv[++i];
      if (host[0] == '\0') {
        fprintf(stderr, "Invalid --host (must not be empty)\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--port") == 0) {
      uint32_t tmp = 0U;
      if (!parse_u32_arg(argv[++i], &tmp) || tmp > 65535U) {
        fprintf(stderr, "Invalid --port\n");
        return 1;
      }
      port = (uint16_t)tmp;
    } else if (strcmp(argv[i], "--data-dir") == 0) {
      data_dir = argv[++i];
    } else if (strcmp(argv[i], "--dim") == 0) {
      if (!parse_u32_arg(argv[++i], &dim) || dim == 0U || dim > NBASE_MAX_DIM) {
        fprintf(stderr, "Invalid --dim\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--metric") == 0) {
      if (!parse_metric(argv[++i], &metric)) {
        fprintf(stderr, "Invalid --metric\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--workers") == 0) {
      if (!parse_u32_arg(argv[++i], &workers) || workers == 0U || workers > 32U) {
        fprintf(stderr, "Invalid --workers\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--ef-construction") == 0) {
      if (!parse_u32_arg(argv[++i], &ef_construction) || ef_construction == 0U || ef_construction > 100000U) {
        fprintf(stderr, "Invalid --ef-construction (must be 1..100000)\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--cache-size") == 0) {
      if (!parse_u32_arg(argv[++i], &cache_size)) {
        fprintf(stderr, "Invalid --cache-size\n");
        return 1;
      }
      cache_explicit = true;
    } else if (strcmp(argv[i], "--max-body-bytes") == 0) {
      body_env = argv[++i];
      body_explicit = true;
    } else if (strcmp(argv[i], "--max-response-bytes") == 0) {
      response_env = argv[++i];
      response_explicit = true;
    } else if (strcmp(argv[i], "--api-key") == 0) {
      api_key = argv[++i];
    } else if (strcmp(argv[i], "--rate-limit") == 0) {
      if (!parse_u32_arg(argv[++i], &rate_limit)) {
        fprintf(stderr, "Invalid --rate-limit\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--cors-origin") == 0) {
      cors_origin = argv[++i];
    } else if (strcmp(argv[i], "--studio-dir") == 0) {
      studio_dir = argv[++i];
    } else if (strcmp(argv[i], "--max-active-collections") == 0) {
      if (!parse_u32_arg(argv[++i], &max_active_collections)) {
        fprintf(stderr, "Invalid --max-active-collections\n");
        return 1;
      }
      max_colls_explicit = true;
    } else if (strcmp(argv[i], "--memory-budget-pct") == 0) {
      if (!parse_u32_arg(argv[++i], &mem_budget_pct) || mem_budget_pct < 5U || mem_budget_pct > 90U) {
        fprintf(stderr, "Invalid --memory-budget-pct (must be 5..90)\n");
        return 1;
      }
    } else if (strcmp(argv[i], "--wal-checkpoint-mb") == 0) {
      if (!parse_u32_arg(argv[++i], &wal_checkpoint_mb) || wal_checkpoint_mb > 1024U) {
        fprintf(stderr, "Invalid --wal-checkpoint-mb (must be 0..1024)\n");
        return 1;
      }
      wal_ck_explicit = true;
    } else if (strcmp(argv[i], "--auto-compact-tombstones") == 0) {
      if (!parse_u32_arg(argv[++i], &auto_compact_tombstones)) {
        fprintf(stderr, "Invalid --auto-compact-tombstones\n");
        return 1;
      }
      auto_compact_explicit = true;
    } else {
      fprintf(stderr, "Unknown option: %s\n", argv[i]);
      print_usage(argv[0]);
      return 1;
    }
  }

  if (body_env && body_env[0] != '\0') {
    if (!parse_size_arg(body_env, &max_body_bytes) || max_body_bytes > 64U * 1024U * 1024U) {
      fprintf(stderr, "Invalid NBASE_MAX_BODY_BYTES / --max-body-bytes (must be 1..67108864): %s\n", body_env);
      return 1;
    }
  }
  if (response_env && response_env[0] != '\0') {
    if (!parse_size_arg(response_env, &max_response_bytes)) {
      fprintf(stderr, "Invalid NBASE_MAX_RESPONSE_BYTES / --max-response-bytes: %s\n", response_env);
      return 1;
    }
  }

#ifdef _WIN32
  (void)signal(SIGINT, handle_signal);
  (void)signal(SIGTERM, handle_signal);
#else
  (void)signal(SIGPIPE, SIG_IGN);
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = handle_signal;
  sigemptyset(&sa.sa_mask);
  (void)sigaction(SIGINT, &sa, NULL);
  (void)sigaction(SIGTERM, &sa, NULL);
#endif

  nbase_db_t *db = NULL;
  bool has_wal = false;
#ifdef _WIN32
  /* When built with WIN32 subsystem (no console window), redirect logs to nbased.log */
  if (data_dir != NULL && data_dir[0] != '\0' && GetConsoleWindow() == NULL) {
    size_t lcap = strlen(data_dir) + 32U;
    char *log_path = malloc(lcap);
    if (log_path) {
      snprintf(log_path, lcap, "%s/nbased.log", data_dir);
      (void)freopen(log_path, "a", stdout);
      (void)freopen(log_path, "a", stderr);
      free(log_path);
    }
  }
#endif
  if (data_dir != NULL && data_dir[0] != '\0') {
    size_t dlen = strlen(data_dir);
    char *vec_path = malloc(dlen + 16U);
    if (!vec_path) {
      fprintf(stderr, "Out of memory\n");
      return 1;
    }
    snprintf(vec_path, dlen + 16U, "%s/vectors.nbv", data_dir);
    struct stat st_vec;
    if (stat(vec_path, &st_vec) == 0) {
      nbase_status_t st = nbase_open_wal(data_dir, &db);
      if (st != NBASE_OK) {
        fprintf(stderr, "Failed to open DB at %s: %s\n", data_dir, nbase_strerror(st));
        free(vec_path);
        return 1;
      }
      has_wal = true;
    } else {
      nbase_config_t cfg = nbase_config_default(dim);
      cfg.metric = metric;
      cfg.hnsw_ef_construction = ef_construction;
      nbase_status_t st = nbase_create(&cfg, &db);
      if (st == NBASE_OK) {
        st = nbase_wal_enable(db, data_dir);
      }
      if (st != NBASE_OK) {
        fprintf(stderr, "Failed to initialize WAL DB at %s: %s\n", data_dir, nbase_strerror(st));
        nbase_close(db);
        free(vec_path);
        return 1;
      }
      has_wal = true;
    }
    free(vec_path);
  } else {
    nbase_config_t cfg = nbase_config_default(dim);
    cfg.metric = metric;
    cfg.hnsw_ef_construction = ef_construction;
    nbase_status_t st = nbase_create(&cfg, &db);
    if (st != NBASE_OK) {
      fprintf(stderr, "Failed to create DB: %s\n", nbase_strerror(st));
      return 1;
    }
  }

  nbase_stats_t db_st;
  if (nbase_stats(db, &db_st) != NBASE_OK) {
    nbase_close(db);
    return 1;
  }

  nbase_mem_info_t mem_info;
  memset(&mem_info, 0, sizeof(mem_info));
  nbase_mem_plan_t mem_plan;
  memset(&mem_plan, 0, sizeof(mem_plan));
  if (auto_memory && nbase_mem_probe(&mem_info)) {
    mem_plan = nbase_mem_plan_compute(&mem_info, db_st.dim, mem_budget_pct);
    if (!cache_explicit) {
      cache_size = mem_plan.cache_size;
    }
    if (!max_colls_explicit) {
      max_active_collections = mem_plan.max_active_collections;
    }
    if (!body_explicit) {
      max_body_bytes = mem_plan.max_body_bytes;
    }
    if (!response_explicit) {
      max_response_bytes = mem_plan.max_response_bytes;
    }
    if (!wal_ck_explicit) {
      wal_checkpoint_mb = mem_plan.wal_checkpoint_mb;
    }
    if (!auto_compact_explicit) {
      auto_compact_tombstones = mem_plan.auto_compact_tombstones;
    }
  }

  if (cache_size > 0U && nbase_cache_configure(db, cache_size) != NBASE_OK) {
    fprintf(stderr, "Failed to configure query cache (%u entries)\n", cache_size);
    nbase_close(db);
    return 1;
  }
  if (nbase_stats(db, &db_st) != NBASE_OK) {
    nbase_close(db);
    return 1;
  }

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = host;
  hcfg.port = port;
  hcfg.num_workers = workers;
  hcfg.max_body_bytes = max_body_bytes;
  hcfg.max_response_bytes = max_response_bytes;
  hcfg.api_key = (api_key && api_key[0] != '\0') ? api_key : NULL;
  hcfg.save_dir = (data_dir && data_dir[0] != '\0') ? data_dir : NULL;
  hcfg.max_requests_per_sec = rate_limit;
  hcfg.cors_origin = (cors_origin && cors_origin[0] != '\0') ? cors_origin : NULL;
  hcfg.studio_dir = (studio_dir && studio_dir[0] != '\0') ? studio_dir : NULL;
  hcfg.max_active_collections = max_active_collections;

  nbase_http_server_t *srv = NULL;
  nbase_status_t st = nbase_http_server_start(db, &hcfg, &srv);
  if (st != NBASE_OK) {
    fprintf(stderr, "Failed to start HTTP server: %s\n", nbase_strerror(st));
    nbase_close(db);
    return 1;
  }

  printf(
      "nbased %s listening on http://%s:%u (workers=%u, dim=%u, active=%llu, simd=%s)\n",
      nbase_version(),
      host,
      (unsigned int)nbase_http_server_port(srv),
      workers,
      db_st.dim,
      (unsigned long long)db_st.active_vectors,
      nbase_simd_backend());
  if (auto_memory && mem_info.available) {
    const unsigned long long mib = 1024ULL * 1024ULL;
    printf(
        "nbased memory: avail=%llu MiB total=%llu MiB budget=%llu MiB (%u%%) cache=%u max_colls=%u max_body=%llu MiB max_resp=%llu MiB wal_ck=%uMiB auto_compact=%u%s%s\n",
        (unsigned long long)(mem_info.available_bytes / mib),
        (unsigned long long)(mem_info.total_bytes / mib),
        (unsigned long long)(mem_plan.budget_bytes / mib),
        mem_plan.budget_pct,
        cache_size,
        max_active_collections,
        (unsigned long long)(max_body_bytes / mib),
        (unsigned long long)(max_response_bytes / mib),
        wal_checkpoint_mb,
        auto_compact_tombstones,
        mem_info.cgroup_limit_bytes > 0ULL ? " [cgroup]" : "",
        mem_plan.low_memory ? " [low-mem]" : "");
  }
  fflush(stdout);

  char *wal_path = NULL;
  if (has_wal && data_dir != NULL && data_dir[0] != '\0') {
    size_t wcap = strlen(data_dir) + 16U;
    wal_path = malloc(wcap);
    if (wal_path) {
      snprintf(wal_path, wcap, "%s/wal.nbw", data_dir);
    }
  }
  const uint64_t wal_ck_bytes = (uint64_t)wal_checkpoint_mb * 1024ULL * 1024ULL;
  uint32_t active_cache_size = cache_size;
  int last_pressure = auto_memory ? nbase_mem_pressure_level(&mem_info) : 0;
  time_t last_maint = time(NULL);

  while (!g_stop_requested) {
#ifdef _WIN32
    Sleep(100);
#else
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 100000000L;
    (void)nanosleep(&ts, NULL);
#endif
    if (g_stop_requested) {
      break;
    }
    if (auto_memory || (wal_ck_bytes > 0ULL && wal_path != NULL) || auto_compact_tombstones > 0U) {
      time_t now = time(NULL);
      if (now != (time_t)-1 && last_maint != (time_t)-1 && difftime(now, last_maint) >= 60.0) {
        last_maint = now;
        uint64_t eff_wal_bytes = wal_ck_bytes;
        uint32_t eff_compact = auto_compact_tombstones;
        if (auto_memory) {
          nbase_mem_info_t cur_mem;
          if (nbase_mem_probe(&cur_mem)) {
            int pressure = nbase_mem_pressure_level(&cur_mem);
            nbase_mem_plan_t cur_plan = nbase_mem_plan_compute(&cur_mem, db_st.dim, mem_budget_pct);
            if (!cache_explicit && cur_plan.cache_size != active_cache_size) {
              if (nbase_cache_configure(db, cur_plan.cache_size) == NBASE_OK) {
                printf("nbased memory adjust: pressure=%d avail=%llu MiB cache=%u->%u\n",
                       pressure,
                       (unsigned long long)(cur_mem.available_bytes / (1024ULL * 1024ULL)),
                       active_cache_size,
                       cur_plan.cache_size);
                fflush(stdout);
                active_cache_size = cur_plan.cache_size;
              }
            } else if (pressure != last_pressure) {
              printf("nbased memory pressure=%d avail=%llu MiB\n",
                     pressure,
                     (unsigned long long)(cur_mem.available_bytes / (1024ULL * 1024ULL)));
              fflush(stdout);
            }
            last_pressure = pressure;
            if (!wal_ck_explicit && pressure > 0) {
              eff_wal_bytes = (pressure >= 2) ? (64ULL * 1024ULL) : (256ULL * 1024ULL);
            }
            if (!auto_compact_explicit && pressure > 0) {
              uint32_t p_compact = (pressure >= 2) ? 10U : 100U;
              if (eff_compact == 0U || p_compact < eff_compact) {
                eff_compact = p_compact;
              }
            }
          }
        }
        if (eff_compact > 0U) {
          nbase_stats_t cur_st;
          if (nbase_stats(db, &cur_st) == NBASE_OK &&
              cur_st.tombstones >= (uint64_t)eff_compact) {
            nbase_status_t cs = nbase_compact(db);
            printf("nbased auto-compact: tombstones=%llu status=%s\n",
                   (unsigned long long)cur_st.tombstones, nbase_strerror(cs));
            fflush(stdout);
            if (cs == NBASE_OK && has_wal) {
              (void)nbase_wal_checkpoint(db);
            }
          }
        }
        if (eff_wal_bytes > 0ULL && wal_path != NULL) {
          struct stat wst;
          if (stat(wal_path, &wst) == 0 && wst.st_size >= 0 &&
              (uint64_t)wst.st_size >= eff_wal_bytes) {
            nbase_status_t ck = nbase_wal_checkpoint(db);
            printf("nbased auto-checkpoint: wal_bytes=%lld status=%s\n",
                   (long long)wst.st_size, nbase_strerror(ck));
            fflush(stdout);
          }
        }
        if (eff_wal_bytes > 0ULL || eff_compact > 0U) {
          nbase_http_server_maintain(srv, eff_wal_bytes, eff_compact);
        }
      }
    }
  }
  free(wal_path);

  printf("nbased shutting down...\n");
  fflush(stdout);
  nbase_http_server_stop(srv);
  if (has_wal) {
    nbase_status_t ck = nbase_wal_checkpoint(db);
    if (ck != NBASE_OK) {
      fprintf(stderr, "WAL checkpoint warning: %s\n", nbase_strerror(ck));
    }
  }
  nbase_close(db);
  return 0;
}
