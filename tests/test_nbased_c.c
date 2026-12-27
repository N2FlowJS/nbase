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
  run_expect_fail(bin, "--host \"\"", "Invalid --host");
  run_expect_fail(bin, "--unknown-flag 1", "Unknown option");
}

int main(void) {
  const char *bin = getenv("NBASED_BIN");
  if (!bin || bin[0] == '\0') bin = "./nbased";
  const char *studio_dir = getenv("NBASE_STUDIO_DIR");
  if (!studio_dir || studio_dir[0] == '\0') studio_dir = "studio";

  test_nbased_studio_and_collections(bin, studio_dir);
  test_nbased_invalid_flags(bin);
  if (g_failures > 0) {
    fprintf(stderr, "test_nbased_c: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_nbased_c: ALL PASSED\n");
  return 0;
}
