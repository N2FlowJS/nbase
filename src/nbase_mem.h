#ifndef NBASE_MEM_H
#define NBASE_MEM_H

#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <sys/sysctl.h>
#endif

typedef struct nbase_mem_info {
  uint64_t total_bytes;
  uint64_t available_bytes;
  uint64_t cgroup_limit_bytes; /* 0 if unlimited or not constrained by cgroup */
  bool available;
} nbase_mem_info_t;

typedef struct nbase_mem_plan {
  uint64_t budget_bytes;
  uint32_t budget_pct;
  uint32_t cache_size;
  uint32_t max_active_collections;
  size_t max_body_bytes;
  size_t max_response_bytes;
  uint32_t recommended_workers;
  uint32_t wal_checkpoint_mb;
  uint32_t auto_compact_tombstones;
  bool low_memory;
} nbase_mem_plan_t;

static inline bool nbase_mem_parse_kb_line(const char *line, const char *key, uint64_t *out_bytes) {
  size_t klen = strlen(key);
  if (strncmp(line, key, klen) != 0) {
    return false;
  }
  const char *p = line + klen;
  while (*p == ' ' || *p == '\t') {
    p++;
  }
  if (!isdigit((unsigned char)*p)) {
    return false;
  }
  errno = 0;
  char *endp = NULL;
  unsigned long long kb = strtoull(p, &endp, 10);
  if (errno != 0 || endp == p) {
    return false;
  }
  if (kb > UINT64_MAX / 1024ULL) {
    *out_bytes = UINT64_MAX;
  } else {
    *out_bytes = (uint64_t)kb * 1024ULL;
  }
  return true;
}

static inline bool nbase_mem_parse_proc_meminfo(
    const char *text,
    uint64_t *out_total,
    uint64_t *out_avail) {
  if (!text || !out_total || !out_avail) {
    return false;
  }
  uint64_t total = 0ULL;
  uint64_t avail = 0ULL;
  uint64_t mem_free = 0ULL;
  uint64_t buffers = 0ULL;
  uint64_t cached = 0ULL;
  bool has_avail = false;

  const char *p = text;
  while (*p != '\0') {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    char line[256];
    if (len >= sizeof(line)) {
      len = sizeof(line) - 1U;
    }
    memcpy(line, p, len);
    line[len] = '\0';

    uint64_t val = 0ULL;
    if (nbase_mem_parse_kb_line(line, "MemTotal:", &val)) {
      total = val;
    } else if (nbase_mem_parse_kb_line(line, "MemAvailable:", &val)) {
      avail = val;
      has_avail = true;
    } else if (nbase_mem_parse_kb_line(line, "MemFree:", &val)) {
      mem_free = val;
    } else if (nbase_mem_parse_kb_line(line, "Buffers:", &val)) {
      buffers = val;
    } else if (nbase_mem_parse_kb_line(line, "Cached:", &val)) {
      cached = val;
    }

    if (!nl) {
      break;
    }
    p = nl + 1;
  }

  if (total == 0ULL) {
    return false;
  }
  if (!has_avail) {
    uint64_t sum = mem_free;
    sum = (sum > UINT64_MAX - buffers) ? UINT64_MAX : (sum + buffers);
    sum = (sum > UINT64_MAX - cached) ? UINT64_MAX : (sum + cached);
    avail = sum;
  }
  if (avail > total) {
    avail = total;
  }
  *out_total = total;
  *out_avail = avail;
  return true;
}

static inline bool nbase_mem_parse_cgroup_u64(
    const char *text,
    uint64_t *out_val,
    bool *out_unlimited) {
  if (!text || !out_val || !out_unlimited) {
    return false;
  }
  *out_val = 0ULL;
  *out_unlimited = false;
  const char *p = text;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    p++;
  }
  if (*p == '\0') {
    return false;
  }
  if (strncmp(p, "max", 3) == 0 &&
      (p[3] == '\0' || p[3] == '\n' || p[3] == '\r' || p[3] == ' ' || p[3] == '\t')) {
    *out_unlimited = true;
    return true;
  }
  if (!isdigit((unsigned char)*p)) {
    return false;
  }
  errno = 0;
  char *endp = NULL;
  unsigned long long v = strtoull(p, &endp, 10);
  if (errno != 0 || endp == p) {
    return false;
  }
  while (*endp == ' ' || *endp == '\t' || *endp == '\r' || *endp == '\n') {
    endp++;
  }
  if (*endp != '\0') {
    return false;
  }
  /* Treat cgroup v1 sentinel values (>= 1 PiB) as unlimited. */
  if ((uint64_t)v >= (1ULL << 50)) {
    *out_unlimited = true;
    return true;
  }
  *out_val = (uint64_t)v;
  return true;
}

static inline bool nbase_mem_read_small_file(const char *path, char *buf, size_t cap) {
  if (!path || !buf || cap < 2U) {
    return false;
  }
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    return false;
  }
  size_t n = fread(buf, 1U, cap - 1U, fp);
  (void)fclose(fp);
  if (n == 0U) {
    return false;
  }
  buf[n] = '\0';
  return true;
}

static inline bool nbase_mem_probe(nbase_mem_info_t *out) {
  if (!out) {
    return false;
  }
  memset(out, 0, sizeof(*out));

#if defined(_WIN32)
  MEMORYSTATUSEX ms;
  ms.dwLength = sizeof(ms);
  if (!GlobalMemoryStatusEx(&ms) || ms.ullTotalPhys == 0ULL) {
    return false;
  }
  out->total_bytes = (uint64_t)ms.ullTotalPhys;
  out->available_bytes = (uint64_t)ms.ullAvailPhys;
  if (out->available_bytes > out->total_bytes) {
    out->available_bytes = out->total_bytes;
  }
  out->available = true;
  return true;
#elif defined(__APPLE__)
  uint64_t total = 0ULL;
  size_t tlen = sizeof(total);
  if (sysctlbyname("hw.memsize", &total, &tlen, NULL, 0) != 0 || total == 0ULL) {
    return false;
  }
  uint64_t avail = total;
  vm_size_t page_size = 0;
  mach_port_t host = mach_host_self();
  if (host_page_size(host, &page_size) == KERN_SUCCESS && page_size > 0) {
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_STATISTICS64_COUNT;
    if (host_statistics64(host, HOST_VM_STATISTICS64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
      uint64_t free_pages = (uint64_t)vm.free_count + (uint64_t)vm.inactive_count;
      avail = free_pages * (uint64_t)page_size;
      if (avail > total) {
        avail = total;
      }
    }
  }
  out->total_bytes = total;
  out->available_bytes = avail;
  out->available = true;
  return true;
#else
  char buf[8192];
  if (!nbase_mem_read_small_file("/proc/meminfo", buf, sizeof(buf))) {
    return false;
  }
  uint64_t total = 0ULL;
  uint64_t avail = 0ULL;
  if (!nbase_mem_parse_proc_meminfo(buf, &total, &avail)) {
    return false;
  }

  uint64_t cg_limit = 0ULL;
  uint64_t cg_cur = 0ULL;
  bool cg_unlimited = false;
  char cbuf[128];
  if (nbase_mem_read_small_file("/sys/fs/cgroup/memory.max", cbuf, sizeof(cbuf)) &&
      nbase_mem_parse_cgroup_u64(cbuf, &cg_limit, &cg_unlimited) &&
      !cg_unlimited && cg_limit > 0ULL) {
    bool cur_unl = false;
    if (nbase_mem_read_small_file("/sys/fs/cgroup/memory.current", cbuf, sizeof(cbuf))) {
      (void)nbase_mem_parse_cgroup_u64(cbuf, &cg_cur, &cur_unl);
    }
  } else if (nbase_mem_read_small_file("/sys/fs/cgroup/memory/memory.limit_in_bytes", cbuf, sizeof(cbuf)) &&
             nbase_mem_parse_cgroup_u64(cbuf, &cg_limit, &cg_unlimited) &&
             !cg_unlimited && cg_limit > 0ULL) {
    bool cur_unl = false;
    if (nbase_mem_read_small_file("/sys/fs/cgroup/memory/memory.usage_in_bytes", cbuf, sizeof(cbuf))) {
      (void)nbase_mem_parse_cgroup_u64(cbuf, &cg_cur, &cur_unl);
    }
  } else {
    cg_limit = 0ULL;
  }

  if (cg_limit > 0ULL && cg_limit < total) {
    out->cgroup_limit_bytes = cg_limit;
    total = cg_limit;
    uint64_t cg_avail = (cg_limit > cg_cur) ? (cg_limit - cg_cur) : 0ULL;
    if (cg_avail < avail) {
      avail = cg_avail;
    }
  }
  if (avail > total) {
    avail = total;
  }

  out->total_bytes = total;
  out->available_bytes = avail;
  out->available = true;
  return true;
#endif
}

static inline nbase_mem_plan_t nbase_mem_plan_compute(
    const nbase_mem_info_t *info,
    uint32_t dim,
    uint32_t budget_pct) {
  const uint64_t mib = 1024ULL * 1024ULL;
  const uint64_t gib = 1024ULL * mib;

  nbase_mem_plan_t plan;
  memset(&plan, 0, sizeof(plan));

  if (budget_pct == 0U) {
    budget_pct = 70U;
  }
  if (budget_pct < 5U) {
    budget_pct = 5U;
  }
  if (budget_pct > 90U) {
    budget_pct = 90U;
  }
  plan.budget_pct = budget_pct;

  uint64_t avail = 0ULL;
  if (info && info->available) {
    avail = (info->available_bytes > 0ULL) ? info->available_bytes : info->total_bytes;
  }
  if (avail == 0ULL) {
    /* Safe conservative defaults if OS probe is unavailable. */
    plan.cache_size = 0U;
    plan.max_active_collections = 0U;
    plan.max_body_bytes = (size_t)(8ULL * mib);
    plan.max_response_bytes = (size_t)(64ULL * mib);
    plan.recommended_workers = 4U;
    plan.wal_checkpoint_mb = 4U;
    plan.auto_compact_tombstones = 1000U;
    return plan;
  }

  plan.budget_bytes = (avail / 100ULL) * (uint64_t)budget_pct +
                      ((avail % 100ULL) * (uint64_t)budget_pct) / 100ULL;
  plan.low_memory = (avail < 256ULL * mib);
  plan.wal_checkpoint_mb = (avail < 512ULL * mib) ? 1U : 4U;
  plan.auto_compact_tombstones = (avail < 512ULL * mib) ? 500U : 1000U;

  if (avail < 256ULL * mib) {
    plan.max_active_collections = 1U;
    plan.max_body_bytes = (size_t)(2ULL * mib);
    plan.max_response_bytes = (size_t)(8ULL * mib);
    plan.recommended_workers = 1U;
  } else if (avail < 512ULL * mib) {
    plan.max_active_collections = 2U;
    plan.max_body_bytes = (size_t)(4ULL * mib);
    plan.max_response_bytes = (size_t)(16ULL * mib);
    plan.recommended_workers = 2U;
  } else if (avail < 1ULL * gib) {
    plan.max_active_collections = 4U;
    plan.max_body_bytes = (size_t)(8ULL * mib);
    plan.max_response_bytes = (size_t)(32ULL * mib);
    plan.recommended_workers = 4U;
  } else if (avail < 2ULL * gib) {
    plan.max_active_collections = 8U;
    plan.max_body_bytes = (size_t)(8ULL * mib);
    plan.max_response_bytes = (size_t)(64ULL * mib);
    plan.recommended_workers = 4U;
  } else if (avail < 8ULL * gib) {
    plan.max_active_collections = 16U;
    plan.max_body_bytes = (size_t)(8ULL * mib);
    plan.max_response_bytes = (size_t)(64ULL * mib);
    plan.recommended_workers = 4U;
  } else {
    plan.max_active_collections = 32U;
    plan.max_body_bytes = (size_t)(8ULL * mib);
    plan.max_response_bytes = (size_t)(64ULL * mib);
    plan.recommended_workers = 4U;
  }

  uint32_t cache = 0U;
  if (plan.budget_bytes < 128ULL * mib) {
    cache = 0U;
  } else if (plan.budget_bytes < 512ULL * mib) {
    cache = 128U;
  } else if (plan.budget_bytes < 2ULL * gib) {
    cache = 512U;
  } else if (plan.budget_bytes < 8ULL * gib) {
    cache = 2048U;
  } else {
    cache = 4096U;
  }
  if (cache > 0U) {
    if (dim > 4096U) {
      cache /= 4U;
    } else if (dim > 1024U) {
      cache /= 2U;
    }
    if (cache < 16U) {
      cache = 16U;
    }
  }
  plan.cache_size = cache;
  return plan;
}

/* 0 = normal (>=256 MiB), 1 = elevated (128..255 MiB), 2 = critical (<128 MiB). */
static inline int nbase_mem_pressure_level(const nbase_mem_info_t *info) {
  const uint64_t mib = 1024ULL * 1024ULL;
  if (!info || !info->available) {
    return 0;
  }
  uint64_t avail = (info->available_bytes > 0ULL) ? info->available_bytes : info->total_bytes;
  if (avail == 0ULL || avail >= 256ULL * mib) {
    return 0;
  }
  if (avail < 128ULL * mib) {
    return 2;
  }
  return 1;
}

#endif /* NBASE_MEM_H */
