#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "nbase_mem.h"

static int g_failures = 0;

#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
      g_failures++;                                                              \
      return;                                                                    \
    }                                                                            \
  } while (0)

typedef struct resp {
  int status;
  char *body;
} resp_t;

static bool http_do(uint16_t port, const char *method, const char *path, const char *auth, const char *body, resp_t *out) {
  memset(out, 0, sizeof(*out));
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0) {
    close(fd);
    return false;
  }
  size_t blen = body ? strlen(body) : 0U;
  char hdr[1024];
  int hlen = snprintf(
      hdr,
      sizeof(hdr),
      "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
      "%s%s%sContent-Type: application/json\r\nContent-Length: %llu\r\n\r\n",
      method, path,
      auth ? "Authorization: Bearer " : "",
      auth ? auth : "",
      auth ? "\r\n" : "",
      (unsigned long long)blen);
  if (send(fd, hdr, (size_t)hlen, 0) < 0 || (blen > 0U && send(fd, body, blen, 0) < 0)) {
    close(fd);
    return false;
  }
  char buf[65536];
  size_t total = 0U;
  ssize_t n;
  while (total + 1U < sizeof(buf) && (n = recv(fd, buf + total, sizeof(buf) - total - 1U, 0)) > 0) {
    total += (size_t)n;
  }
  close(fd);
  buf[total] = '\0';
  char *sep = strstr(buf, "\r\n\r\n");
  if (!sep) return false;
  if (sscanf(buf, "HTTP/%*d.%*d %d", &out->status) != 1) return false;
  out->body = strdup(sep + 4);
  return out->body != NULL;
}

static pid_t spawn_nbased(const char *bin, char *const argv[], uint16_t *out_port) {
  int pfd[2];
  if (pipe(pfd) != 0) return -1;
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    return -1;
  }
  if (pid == 0) {
    close(pfd[0]);
    dup2(pfd[1], STDOUT_FILENO);
    close(pfd[1]);
    execv(bin, argv);
    _exit(127);
  }
  close(pfd[1]);
  char line[512];
  size_t pos = 0U;
  char ch;
  while (pos + 1U < sizeof(line) && read(pfd[0], &ch, 1U) == 1) {
    line[pos++] = ch;
    if (ch == '\n') break;
  }
  line[pos] = '\0';
  close(pfd[0]);

  const char *h = strstr(line, "http://");
  if (!h) {
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    return -1;
  }
  const char *colon = strchr(h + 7, ':');
  if (!colon) {
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    return -1;
  }
  *out_port = (uint16_t)strtoul(colon + 1, NULL, 10);
  return pid;
}

static int stop_nbased(pid_t pid) {
  kill(pid, SIGTERM);
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void rm_rf(const char *dir) {
  char cmd[512];
  snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", dir);
  int rc = system(cmd);
  (void)rc;
}

static void test_nbased_studio_and_collections(const char *bin, const char *studio_dir) {
  char tpl[] = "/tmp/nbase-d-c-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  uint16_t port = 0U;
  char *argv1[] = {
      (char *)bin, "--port", "0", "--dim", "3", "--ef-construction", "120",
      "--data-dir", dir, "--api-key", "secret", "--studio-dir", (char *)studio_dir,
      "--max-active-collections", "1", NULL};
  pid_t pid = spawn_nbased(bin, argv1, &port);
  CHECK(pid > 0 && port > 0U);

  resp_t r;
  /* Public /health and Studio assets */
  CHECK(http_do(port, "GET", "/health", NULL, NULL, &r) && r.status == 200);
  free(r.body);
  CHECK(http_do(port, "GET", "/stats", "secret", NULL, &r) && r.status == 200);
  CHECK(strstr(r.body, "\"hnsw_ef_construction\":120") != NULL);
  free(r.body);
  CHECK(http_do(port, "GET", "/", NULL, NULL, &r) && r.status == 200);
  free(r.body);
  CHECK(http_do(port, "GET", "/app.js", NULL, NULL, &r) && r.status == 200);
  free(r.body);
  CHECK(http_do(port, "GET", "/../CMakeLists.txt", NULL, NULL, &r) && r.status == 401);
  free(r.body);
  CHECK(http_do(port, "GET", "/api/vectors/count", NULL, NULL, &r) && r.status == 401);
  free(r.body);

  /* Multi-collection with different dims & LRU eviction */
  CHECK(http_do(port, "POST", "/api/collections", "secret", "{\"name\":\"qwen\",\"dim\":5,\"metric\":\"cosine\"}", &r) && r.status == 201);
  free(r.body);
  CHECK(http_do(port, "POST", "/api/collections/qwen/vectors", "secret",
                "{\"id\":100,\"vector\":[1,0,0,0.5,0.25],\"text\":\"qwen doc\"}", &r) && r.status == 201);
  free(r.body);
  CHECK(http_do(port, "POST", "/api/collections", "secret", "{\"name\":\"clip\",\"dim\":2,\"metric\":\"euclidean\"}", &r) && r.status == 201);
  free(r.body);
  CHECK(http_do(port, "GET", "/api/collections/qwen", "secret", NULL, &r) && r.status == 200);
  CHECK(strstr(r.body, "\"loaded\":false") != NULL);
  free(r.body);

  CHECK(http_do(port, "GET", "/api/admin/update?repo=bad/repo/x", "secret", NULL, &r) && r.status == 502);
  free(r.body);

  CHECK(stop_nbased(pid) == 0);

  /* Restart and verify persistence of qwen collection */
  port = 0U;
  char *argv2[] = {(char *)bin, "--port", "0", "--dim", "3", "--data-dir", dir, "--api-key", "secret", NULL};
  pid = spawn_nbased(bin, argv2, &port);
  CHECK(pid > 0 && port > 0U);
  CHECK(http_do(port, "GET", "/api/collections/qwen/vectors/100?includeText=true", "secret", NULL, &r) && r.status == 200);
  CHECK(strstr(r.body, "qwen doc") != NULL);
  free(r.body);
  CHECK(stop_nbased(pid) == 0);

  /* --no-auto-memory disables auto query cache allocation */
  port = 0U;
  char *argv3[] = {(char *)bin, "--port", "0", "--dim", "3", "--no-auto-memory", "--api-key", "secret", NULL};
  pid = spawn_nbased(bin, argv3, &port);
  CHECK(pid > 0 && port > 0U);
  CHECK(http_do(port, "GET", "/stats", "secret", NULL, &r) && r.status == 200);
  CHECK(strstr(r.body, "\"cache_capacity\":0") != NULL);
  free(r.body);
  CHECK(stop_nbased(pid) == 0);

  rm_rf(dir);
}

static void run_expect_fail(const char *bin, const char *args, const char *expect_substr) {
  char cmd[512];
  char out[1024];
  snprintf(cmd, sizeof(cmd), "\"%s\" %s 2>&1", bin, args);
  FILE *fp = popen(cmd, "r");
  CHECK(fp != NULL);
  if (!fp) return;
  size_t n = fread(out, 1, sizeof(out) - 1, fp);
  out[n] = '\0';
  int st = pclose(fp);
  int rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
  CHECK(rc != 0);
  CHECK(strstr(out, expect_substr) != NULL);
}

static void test_nbased_invalid_flags(const char *bin) {
  run_expect_fail(bin, "--ef-construction 0", "Invalid --ef-construction");
  run_expect_fail(bin, "--ef-construction 100001", "Invalid --ef-construction");
  run_expect_fail(bin, "--ef-construction abc", "Invalid --ef-construction");
  run_expect_fail(bin, "--ef-construction", "Missing value for --ef-construction");
  run_expect_fail(bin, "--port 70000", "Invalid --port");
  run_expect_fail(bin, "--workers 0", "Invalid --workers");
  run_expect_fail(bin, "--workers 33", "Invalid --workers");
  run_expect_fail(bin, "--dim 0", "Invalid --dim");
  run_expect_fail(bin, "--metric unknown_metric", "Invalid --metric");
  run_expect_fail(bin, "--cache-size -1", "Invalid --cache-size");
  run_expect_fail(bin, "--rate-limit -5", "Invalid --rate-limit");
  run_expect_fail(bin, "--max-active-collections -1", "Invalid --max-active-collections");
  run_expect_fail(bin, "--max-body-bytes 0", "Invalid NBASE_MAX_BODY_BYTES");
  run_expect_fail(bin, "--max-body-bytes 67108865", "Invalid NBASE_MAX_BODY_BYTES");
  run_expect_fail(bin, "--max-response-bytes 0", "Invalid NBASE_MAX_RESPONSE_BYTES");
  run_expect_fail(bin, "--memory-budget-pct 4", "Invalid --memory-budget-pct");
  run_expect_fail(bin, "--memory-budget-pct 91", "Invalid --memory-budget-pct");
  run_expect_fail(bin, "--memory-budget-pct abc", "Invalid --memory-budget-pct");
  run_expect_fail(bin, "--memory-budget-pct", "Missing value for --memory-budget-pct");
  run_expect_fail(bin, "--wal-checkpoint-mb 1025", "Invalid --wal-checkpoint-mb");
  run_expect_fail(bin, "--wal-checkpoint-mb -1", "Invalid --wal-checkpoint-mb");
  run_expect_fail(bin, "--wal-checkpoint-mb abc", "Invalid --wal-checkpoint-mb");
  run_expect_fail(bin, "--auto-compact-tombstones -1", "Invalid --auto-compact-tombstones");
  run_expect_fail(bin, "--auto-compact-tombstones abc", "Invalid --auto-compact-tombstones");
  run_expect_fail(bin, "--host \"\"", "Invalid --host");
  run_expect_fail(bin, "--unknown-flag 1", "Unknown option");

  /* Environment variable validation for RAM auto-tuning */
  setenv("NBASE_AUTO_MEMORY", "maybe", 1);
  run_expect_fail(bin, "--port 0", "Invalid NBASE_AUTO_MEMORY");
  unsetenv("NBASE_AUTO_MEMORY");

  setenv("NBASE_MEMORY_BUDGET_PCT", "95", 1);
  run_expect_fail(bin, "--port 0", "Invalid NBASE_MEMORY_BUDGET_PCT");
  unsetenv("NBASE_MEMORY_BUDGET_PCT");

  setenv("NBASE_WAL_CHECKPOINT_MB", "2048", 1);
  run_expect_fail(bin, "--port 0", "Invalid NBASE_WAL_CHECKPOINT_MB");
  unsetenv("NBASE_WAL_CHECKPOINT_MB");

  setenv("NBASE_AUTO_COMPACT_TOMBSTONES", "-1", 1);
  run_expect_fail(bin, "--port 0", "Invalid NBASE_AUTO_COMPACT_TOMBSTONES");
  unsetenv("NBASE_AUTO_COMPACT_TOMBSTONES");
}

static void test_nbase_mem_auto_tuning(void) {
  uint64_t total = 0ULL;
  uint64_t avail = 0ULL;
  const char *mi_modern =
      "MemTotal:       16384000 kB\n"
      "MemFree:         2000000 kB\n"
      "MemAvailable:    8192000 kB\n"
      "Buffers:          500000 kB\n"
      "Cached:          4000000 kB\n";
  CHECK(nbase_mem_parse_proc_meminfo(mi_modern, &total, &avail));
  CHECK(total == 16384000ULL * 1024ULL);
  CHECK(avail == 8192000ULL * 1024ULL);

  const char *mi_legacy =
      "MemTotal:       4096000 kB\n"
      "MemFree:        1000000 kB\n"
      "Buffers:         200000 kB\n"
      "Cached:          800000 kB\n";
  CHECK(nbase_mem_parse_proc_meminfo(mi_legacy, &total, &avail));
  CHECK(total == 4096000ULL * 1024ULL);
  CHECK(avail == 2000000ULL * 1024ULL);

  uint64_t cg_val = 0ULL;
  bool unl = false;
  CHECK(nbase_mem_parse_cgroup_u64("max\n", &cg_val, &unl) && unl);
  CHECK(nbase_mem_parse_cgroup_u64("9223372036854771712\n", &cg_val, &unl) && unl);
  CHECK(nbase_mem_parse_cgroup_u64("536870912\n", &cg_val, &unl) && !unl && cg_val == 536870912ULL);
  CHECK(!nbase_mem_parse_cgroup_u64("not-a-num\n", &cg_val, &unl));

  const uint64_t mib = 1024ULL * 1024ULL;
  const uint64_t gib = 1024ULL * mib;

  nbase_mem_info_t low = {256ULL * mib, 160ULL * mib, 256ULL * mib, true};
  nbase_mem_plan_t p_low = nbase_mem_plan_compute(&low, 128U, 70U);
  CHECK(p_low.low_memory);
  CHECK(p_low.cache_size == 0U);
  CHECK(p_low.max_active_collections == 1U);
  CHECK(p_low.max_body_bytes == (size_t)(2ULL * mib));
  CHECK(p_low.max_response_bytes == (size_t)(8ULL * mib));
  CHECK(p_low.wal_checkpoint_mb == 1U);
  CHECK(p_low.auto_compact_tombstones == 500U);

  nbase_mem_info_t mid = {4ULL * gib, 2ULL * gib, 0ULL, true};
  nbase_mem_plan_t p_mid = nbase_mem_plan_compute(&mid, 128U, 70U);
  CHECK(!p_mid.low_memory);
  CHECK(p_mid.cache_size == 512U);
  CHECK(p_mid.max_active_collections == 16U);
  CHECK(p_mid.wal_checkpoint_mb == 4U);
  CHECK(p_mid.auto_compact_tombstones == 1000U);

  nbase_mem_plan_t p_mid_hd = nbase_mem_plan_compute(&mid, 8192U, 70U);
  CHECK(p_mid_hd.cache_size == 128U);

  nbase_mem_info_t high = {32ULL * gib, 24ULL * gib, 0ULL, true};
  nbase_mem_plan_t p_high = nbase_mem_plan_compute(&high, 128U, 70U);
  CHECK(p_high.cache_size == 4096U);
  CHECK(p_high.max_active_collections == 32U);
  CHECK(p_high.max_body_bytes == (size_t)(8ULL * mib));
  CHECK(p_high.max_response_bytes == (size_t)(64ULL * mib));

  /* Budget pct clamps to [5, 90] */
  nbase_mem_plan_t p_clamp = nbase_mem_plan_compute(&mid, 128U, 99U);
  CHECK(p_clamp.budget_pct == 90U);

  /* Runtime memory pressure tiers */
  nbase_mem_info_t crit = {512ULL * mib, 96ULL * mib, 0ULL, true};
  nbase_mem_info_t zero_avail = {512ULL * mib, 0ULL, 512ULL * mib, true};
  nbase_mem_info_t b128 = {512ULL * mib, 128ULL * mib, 0ULL, true};
  nbase_mem_info_t b256 = {512ULL * mib, 256ULL * mib, 0ULL, true};
  nbase_mem_info_t unavail = {0ULL, 0ULL, 0ULL, false};
  CHECK(nbase_mem_pressure_level(&high) == 0);
  CHECK(nbase_mem_pressure_level(&b256) == 0);
  CHECK(nbase_mem_pressure_level(&low) == 1);
  CHECK(nbase_mem_pressure_level(&b128) == 1);
  CHECK(nbase_mem_pressure_level(&crit) == 2);
  CHECK(nbase_mem_pressure_level(&zero_avail) == 2);
  CHECK(nbase_mem_pressure_level(&unavail) == 0);
  CHECK(nbase_mem_pressure_level(NULL) == 0);

  nbase_mem_plan_t p_zero = nbase_mem_plan_compute(&zero_avail, 128U, 70U);
  CHECK(p_zero.low_memory);
  CHECK(p_zero.cache_size == 0U);
  CHECK(p_zero.max_active_collections == 1U);
  CHECK(p_zero.wal_checkpoint_mb == 1U);
  CHECK(p_zero.auto_compact_tombstones == 500U);

  nbase_mem_plan_t p_unavail = nbase_mem_plan_compute(&unavail, 128U, 70U);
  CHECK(!p_unavail.low_memory);
  CHECK(p_unavail.cache_size == 0U);
  CHECK(p_unavail.max_active_collections == 0U);
  CHECK(p_unavail.wal_checkpoint_mb == 4U);

  /* Live host probe sanity */
  nbase_mem_info_t real_info;
  if (nbase_mem_probe(&real_info)) {
    CHECK(real_info.available);
    CHECK(real_info.total_bytes > 0ULL);
    CHECK(real_info.available_bytes <= real_info.total_bytes);
  }
}

int main(void) {
  const char *bin = getenv("NBASED_BIN");
  if (!bin || bin[0] == '\0') bin = "./nbased";
  const char *studio_dir = getenv("NBASE_STUDIO_DIR");
  if (!studio_dir || studio_dir[0] == '\0') studio_dir = "studio";

  test_nbase_mem_auto_tuning();
  test_nbased_studio_and_collections(bin, studio_dir);
  test_nbased_invalid_flags(bin);
  if (g_failures > 0) {
    fprintf(stderr, "test_nbased_c: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_nbased_c: ALL PASSED\n");
  return 0;
}
