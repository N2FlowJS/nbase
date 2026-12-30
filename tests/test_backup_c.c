#define _POSIX_C_SOURCE 200809L

#include "nbase.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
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

static int run_prog(const char *cmd) {
  int st = system(cmd);
  if (st < 0) return -1;
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static bool find_ndjson_file(const char *dir, char out[512]) {
  DIR *d = opendir(dir);
  if (!d) return false;
  struct dirent *ent;
  bool found = false;
  while ((ent = readdir(d)) != NULL) {
    size_t n = strlen(ent->d_name);
    if (n > 7U && strcmp(ent->d_name + n - 7U, ".ndjson") == 0) {
      snprintf(out, 512U, "%s/%s", dir, ent->d_name);
      found = true;
      break;
    }
  }
  closedir(d);
  return found;
}

static void rm_rf(const char *dir) {
  char cmd[512];
  snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", dir);
  int rc = system(cmd);
  (void)rc;
}

static void test_backup_verify_restore_roundtrip(const char *backup_bin) {
  char bdir_tpl[] = "/tmp/nbase-bkp-XXXXXX";
  char *bdir = mkdtemp(bdir_tpl);
  CHECK(bdir != NULL);

  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *src = NULL;
  CHECK(nbase_create(&cfg, &src) == NBASE_OK);
  float v1[3] = {1.0f, 0.0f, 0.0f};
  float v2[3] = {0.0f, 1.0f, 0.0f};
  CHECK(nbase_add(src, 1ULL, v1, 3U) == NBASE_OK);
  CHECK(nbase_add(src, 2ULL, v2, 3U) == NBASE_OK);
  CHECK(nbase_set_text(src, 1ULL, "alpha backup doc") == NBASE_OK);
  CHECK(nbase_set_text(src, 2ULL, "beta backup doc") == NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  nbase_http_server_t *srv_src = NULL;
  CHECK(nbase_http_server_start(src, &hcfg, &srv_src) == NBASE_OK);
  uint16_t src_port = nbase_http_server_port(srv_src);

  char cmd[1024];
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:%u \"%s\" >/dev/null", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 0);

  char ndjson_path[512];
  CHECK(find_ndjson_file(bdir, ndjson_path));

  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null", backup_bin, ndjson_path);
  CHECK(run_prog(cmd) == 0);

  /* Restore into fresh target DB */
  nbase_db_t *dst = NULL;
  CHECK(nbase_create(&cfg, &dst) == NBASE_OK);
  nbase_http_server_t *srv_dst = NULL;
  CHECK(nbase_http_server_start(dst, &hcfg, &srv_dst) == NBASE_OK);
  uint16_t dst_port = nbase_http_server_port(srv_dst);

  snprintf(cmd, sizeof(cmd), "\"%s\" restore http://127.0.0.1:%u \"%s\" >/dev/null", backup_bin, dst_port, ndjson_path);
  CHECK(run_prog(cmd) == 0);

  uint64_t cnt = 0ULL;
  CHECK(nbase_count(dst, NULL, &cnt) == NBASE_OK);
  CHECK(cnt == 2ULL);
  CHECK(nbase_contains(dst, 1ULL));
  CHECK(nbase_contains(dst, 2ULL));

  /* Second restore without --upsert must return conflict (6) */
  snprintf(cmd, sizeof(cmd), "\"%s\" restore http://127.0.0.1:%u \"%s\" >/dev/null 2>&1", backup_bin, dst_port, ndjson_path);
  CHECK(run_prog(cmd) == 6);

  /* Restore with --upsert succeeds (0) */
  snprintf(cmd, sizeof(cmd), "\"%s\" restore http://127.0.0.1:%u \"%s\" --upsert >/dev/null", backup_bin, dst_port, ndjson_path);
  CHECK(run_prog(cmd) == 0);

  /* Tamper NDJSON file -> verify must fail with exit code 3 */
  FILE *fp = fopen(ndjson_path, "ab");
  CHECK(fp != NULL);
  fprintf(fp, " ");
  fclose(fp);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, ndjson_path);
  CHECK(run_prog(cmd) == 3);

  nbase_http_server_stop(srv_dst);
  nbase_close(dst);
  nbase_http_server_stop(srv_src);
  nbase_close(src);
  rm_rf(bdir);
}

static void test_verify_invalid_and_legacy(const char *backup_bin) {
  char tpl[] = "/tmp/nbase-bkp-leg-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  char legacy[512];
  snprintf(legacy, sizeof(legacy), "%s/legacy.ndjson", dir);
  FILE *fp = fopen(legacy, "wb");
  CHECK(fp != NULL);
  fprintf(fp, "{\"id\":1,\"vector\":[1,2,3]}\n{\"id\":2,\"vector\":[4,5,6]}\n");
  fclose(fp);

  char cmd[1024];
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null", backup_bin, legacy);
  CHECK(run_prog(cmd) == 0);

  char bad[512];
  snprintf(bad, sizeof(bad), "%s/bad.ndjson", dir);
  fp = fopen(bad, "wb");
  CHECK(fp != NULL);
  fprintf(fp, "{\"id\":1,\"vector\":[1,2,3]}\n{\"id\":2,\"vector\":[1,2]}\n");
  fclose(fp);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, bad);
  CHECK(run_prog(cmd) == 3);

  /* Corrupt record payloads: non-integer ID, negative ID, string element in vector */
  const char *bad_records[] = {
      "{\"id\":\"abc\",\"vector\":[1,2,3]}\n",
      "{\"id\":-5,\"vector\":[1,2,3]}\n",
      "{\"id\":1.5,\"vector\":[1,2,3]}\n",
      "{\"id\":null,\"vector\":[1,2,3]}\n",
      "{\"id\":1,\"vector\":[\"bad\",2,3]}\n",
      "{\"id\":1,\"vector\":[1,null,3]}\n",
  };
  for (size_t i = 0U; i < sizeof(bad_records) / sizeof(bad_records[0]); i++) {
    fp = fopen(bad, "wb");
    CHECK(fp != NULL);
    fputs(bad_records[i], fp);
    fclose(fp);
    snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, bad);
    CHECK(run_prog(cmd) == 3);
  }

  /* Directory masquerading as .manifest.json sidecar must be rejected cleanly */
  char dir_man[544];
  snprintf(dir_man, sizeof(dir_man), "%s.manifest.json", legacy);
#ifndef _WIN32
  CHECK(mkdir(dir_man, 0755) == 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, legacy);
  CHECK(run_prog(cmd) == 3);
  CHECK(rmdir(dir_man) == 0);
#endif

  rm_rf(dir);
}

static void test_backup_auth_and_url_validation(const char *backup_bin) {
  char bdir_tpl[] = "/tmp/nbase-bkp-auth-XXXXXX";
  char *bdir = mkdtemp(bdir_tpl);
  CHECK(bdir != NULL);

  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *src = NULL;
  CHECK(nbase_create(&cfg, &src) == NBASE_OK);
  float v1[3] = {0.25f, 0.5f, 0.75f};
  CHECK(nbase_add(src, 10ULL, v1, 3U) == NBASE_OK);

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 1U;
  hcfg.api_key = "nbase-bkp-secret";
  nbase_http_server_t *srv_src = NULL;
  CHECK(nbase_http_server_start(src, &hcfg, &srv_src) == NBASE_OK);
  uint16_t src_port = nbase_http_server_port(srv_src);

  char cmd[1024];
  /* Unauthenticated backup fails (EXIT_SERVER_ERR=4) */
  snprintf(cmd, sizeof(cmd), "NBASE_API_KEY= \"%s\" backup http://127.0.0.1:%u \"%s\" >/dev/null 2>&1", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 4);

  /* Dangling --api-key exits EXIT_USAGE=2 */
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:%u \"%s\" --api-key >/dev/null 2>&1", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 2);

  /* Invalid scheme / out-of-range IPv6/IPv4 ports / suffix paths rejected cleanly (EXIT_SERVER_ERR=4) */
  snprintf(cmd, sizeof(cmd), "\"%s\" backup https://127.0.0.1:%u \"%s\" >/dev/null 2>&1", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 4);
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://[::1]:0 \"%s\" >/dev/null 2>&1", backup_bin, bdir);
  CHECK(run_prog(cmd) == 4);
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:70000 \"%s\" >/dev/null 2>&1", backup_bin, bdir);
  CHECK(run_prog(cmd) == 4);
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:%u/extra \"%s\" >/dev/null 2>&1", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 4);

  /* Authenticated backup via --api-key= with trailing slash succeeds (0) */
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:%u/ \"%s\" --api-key=nbase-bkp-secret >/dev/null", backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 0);

  char ndjson_path[512];
  CHECK(find_ndjson_file(bdir, ndjson_path));

  /* Restore onto auth-protected server: wrong key -> HTTP 401 (EXIT_PARTIAL=7), valid key -> 0 */
  nbase_db_t *dst = NULL;
  CHECK(nbase_create(&cfg, &dst) == NBASE_OK);
  nbase_http_server_t *srv_dst = NULL;
  CHECK(nbase_http_server_start(dst, &hcfg, &srv_dst) == NBASE_OK);
  uint16_t dst_port = nbase_http_server_port(srv_dst);

  snprintf(cmd, sizeof(cmd), "\"%s\" restore http://127.0.0.1:%u \"%s\" --api-key wrong-key >/dev/null 2>&1", backup_bin, dst_port, ndjson_path);
  CHECK(run_prog(cmd) == 7);

  snprintf(cmd, sizeof(cmd), "NBASE_API_KEY=nbase-bkp-secret \"%s\" restore http://127.0.0.1:%u \"%s\" >/dev/null", backup_bin, dst_port, ndjson_path);
  CHECK(run_prog(cmd) == 0);

  uint64_t cnt = 0ULL;
  CHECK(nbase_count(dst, NULL, &cnt) == NBASE_OK);
  CHECK(cnt == 1ULL);
  CHECK(nbase_contains(dst, 10ULL));

  nbase_http_server_stop(srv_dst);
  nbase_close(dst);
  nbase_http_server_stop(srv_src);
  nbase_close(src);
  rm_rf(bdir);
}

static void test_verify_manifest_and_missing_file(const char *backup_bin) {
  char tpl[] = "/tmp/nbase-bkp-man-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  char missing[512];
  snprintf(missing, sizeof(missing), "%s/does-not-exist.ndjson", dir);
  char cmd[1024];
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, missing);
  CHECK(run_prog(cmd) == 3);

  char valid[512];
  char manifest[544];
  snprintf(valid, sizeof(valid), "%s/valid.ndjson", dir);
  snprintf(manifest, sizeof(manifest), "%s.manifest.json", valid);
  FILE *fp = fopen(valid, "wb");
  CHECK(fp != NULL);
  fprintf(fp, "{\"id\":1,\"vector\":[1,2,3]}\n{\"id\":2,\"vector\":[4,5,6]}\n");
  fclose(fp);

  const char *bad_manifests[] = {
      "",
      "{\"sha256\":\"truncated",
      "[]",
      "{\"sha256\":123}",
      "{\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}",
      "{\"record_count\":-1}",
      "{\"record_count\":2.5}",
      "{\"record_count\":\"2\"}",
      "{\"record_count\":99}",
      "{\"dim\":\"3\"}",
      "{\"dim\":-3}",
      "{\"dim\":4}",
  };
  for (size_t i = 0U; i < sizeof(bad_manifests) / sizeof(bad_manifests[0]); i++) {
    fp = fopen(manifest, "wb");
    CHECK(fp != NULL);
    if (bad_manifests[i][0] != '\0') {
      fputs(bad_manifests[i], fp);
    }
    fclose(fp);
    snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, valid);
    CHECK(run_prog(cmd) == 3);
  }

  /* Restore must also reject a backup with a corrupt manifest before sending HTTP requests */
  snprintf(cmd, sizeof(cmd), "\"%s\" restore http://127.0.0.1:1 \"%s\" >/dev/null 2>&1", backup_bin, valid);
  CHECK(run_prog(cmd) == 3);

  /* Valid matching manifest passes */
  fp = fopen(manifest, "wb");
  CHECK(fp != NULL);
  fprintf(fp, "{\"record_count\":2,\"dim\":3}\n");
  fclose(fp);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null", backup_bin, valid);
  CHECK(run_prog(cmd) == 0);

  rm_rf(dir);
}

static int http_req_simple(uint16_t port, const char *method, const char *path,
                           const char *body, char *out, size_t out_cap) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(port);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
    close(fd);
    return -1;
  }
  size_t blen = body ? strlen(body) : 0U;
  char req[2048];
  int rlen = snprintf(
      req, sizeof(req),
      "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nContent-Type: application/json\r\n"
      "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
      method, path, (unsigned)port, blen, body ? body : "");
  if (rlen <= 0 || (size_t)rlen >= sizeof(req)) {
    close(fd);
    return -1;
  }
  size_t sent = 0U;
  while (sent < (size_t)rlen) {
    ssize_t w = send(fd, req + sent, (size_t)rlen - sent, 0);
    if (w <= 0) { close(fd); return -1; }
    sent += (size_t)w;
  }
  size_t tot = 0U;
  char buf[4096];
  while (tot + 1U < sizeof(buf)) {
    ssize_t r = recv(fd, buf + tot, sizeof(buf) - 1U - tot, 0);
    if (r <= 0) break;
    tot += (size_t)r;
  }
  close(fd);
  buf[tot] = '\0';
  int status = 0;
  (void)sscanf(buf, "HTTP/%*d.%*d %d", &status);
  if (out && out_cap > 0U) {
    const char *sep = strstr(buf, "\r\n\r\n");
    const char *b = sep ? (sep + 4) : "";
    snprintf(out, out_cap, "%s", b);
  }
  return status;
}

static void test_backup_multi_collection_and_cli(const char *backup_bin) {
  char cmd[2048];
  snprintf(cmd, sizeof(cmd), "\"%s\" --version >/dev/null", backup_bin);
  CHECK(run_prog(cmd) == 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" --help >/dev/null", backup_bin);
  CHECK(run_prog(cmd) == 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:1 /tmp --collection \"../bad\" >/dev/null 2>&1", backup_bin);
  CHECK(run_prog(cmd) == 2);
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:1 /tmp --collection >/dev/null 2>&1", backup_bin);
  CHECK(run_prog(cmd) == 2);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify /tmp/x.ndjson --collection docs >/dev/null 2>&1", backup_bin);
  CHECK(run_prog(cmd) == 2);

  char bdir_tpl[] = "/tmp/nbase-bkp-col-XXXXXX";
  char sdir_tpl[] = "/tmp/nbase-bkp-srcd-XXXXXX";
  char ddir_tpl[] = "/tmp/nbase-bkp-dstd-XXXXXX";
  char *bdir = mkdtemp(bdir_tpl);
  char *sdir = mkdtemp(sdir_tpl);
  char *ddir = mkdtemp(ddir_tpl);
  CHECK(bdir != NULL && sdir != NULL && ddir != NULL);

  nbase_config_t cfg = nbase_config_default(3U);
  nbase_db_t *src = NULL;
  CHECK(nbase_create(&cfg, &src) == NBASE_OK);
  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.port = 0U;
  hcfg.num_workers = 2U;
  hcfg.save_dir = sdir;
  nbase_http_server_t *srv_src = NULL;
  CHECK(nbase_http_server_start(src, &hcfg, &srv_src) == NBASE_OK);
  uint16_t src_port = nbase_http_server_port(srv_src);

  char body[512];
  CHECK(http_req_simple(src_port, "POST", "/api/collections",
                        "{\"name\":\"docs\",\"dim\":3,\"metric\":\"cosine\"}",
                        body, sizeof(body)) == 201);
  CHECK(http_req_simple(src_port, "POST", "/api/collections",
                        "{\"name\":\"kv_tbl\",\"dim\":0,\"kind\":\"table\"}",
                        body, sizeof(body)) == 201);
  CHECK(http_req_simple(src_port, "POST", "/api/collections/docs/vectors",
                        "{\"id\":77,\"vector\":[1.0,2.0,3.0],\"text\":\"secondary doc\"}",
                        body, sizeof(body)) == 201);

  /* Table collection (dim=0) rejects vector backup cleanly with EXIT_INVALID_DATA (3) */
  snprintf(cmd, sizeof(cmd),
           "\"%s\" backup http://127.0.0.1:%u \"%s\" --collection kv_tbl >/dev/null 2>&1",
           backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 3);

  snprintf(cmd, sizeof(cmd),
           "\"%s\" backup http://127.0.0.1:%u \"%s\" --collection docs >/dev/null",
           backup_bin, src_port, bdir);
  CHECK(run_prog(cmd) == 0);

  char ndjson_path[512];
  CHECK(find_ndjson_file(bdir, ndjson_path));
  CHECK(strstr(ndjson_path, "nbase-backup-docs-") != NULL);

  char man_path[544];
  snprintf(man_path, sizeof(man_path), "%s.manifest.json", ndjson_path);
  FILE *mfp = fopen(man_path, "rb");
  CHECK(mfp != NULL);
  char mbuf[512] = {0};
  size_t mread = fread(mbuf, 1U, sizeof(mbuf) - 1U, mfp);
  fclose(mfp);
  mbuf[mread] = '\0';
  CHECK(strstr(mbuf, "\"collection\":\"docs\"") != NULL);

  /* Restore into fresh target server's secondary collection */
  nbase_db_t *dst = NULL;
  CHECK(nbase_create(&cfg, &dst) == NBASE_OK);
  nbase_http_config_t dhcfg = nbase_http_config_default();
  dhcfg.port = 0U;
  dhcfg.num_workers = 2U;
  dhcfg.save_dir = ddir;
  nbase_http_server_t *srv_dst = NULL;
  CHECK(nbase_http_server_start(dst, &dhcfg, &srv_dst) == NBASE_OK);
  uint16_t dst_port = nbase_http_server_port(srv_dst);

  CHECK(http_req_simple(dst_port, "POST", "/api/collections",
                        "{\"name\":\"docs\",\"dim\":3,\"metric\":\"cosine\"}",
                        body, sizeof(body)) == 201);
  char out_log[512];
  snprintf(out_log, sizeof(out_log), "%s/restore.out", bdir);
  snprintf(cmd, sizeof(cmd),
           "\"%s\" restore http://127.0.0.1:%u \"%s\" --collection docs >\"%s\"",
           backup_bin, dst_port, ndjson_path, out_log);
  CHECK(run_prog(cmd) == 0);
  FILE *rfp = fopen(out_log, "rb");
  CHECK(rfp != NULL);
  char rbuf[512] = {0};
  size_t rread = fread(rbuf, 1U, sizeof(rbuf) - 1U, rfp);
  fclose(rfp);
  rbuf[rread] = '\0';
  CHECK(strstr(rbuf, "(collection=docs)") != NULL);

  /* --json parity on verify and restore --upsert */
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" --json >\"%s\"", backup_bin, ndjson_path, out_log);
  CHECK(run_prog(cmd) == 0);
  rfp = fopen(out_log, "rb");
  CHECK(rfp != NULL);
  rread = fread(rbuf, 1U, sizeof(rbuf) - 1U, rfp);
  fclose(rfp);
  rbuf[rread] = '\0';
  CHECK(strstr(rbuf, "\"status\":\"ok\"") != NULL && strstr(rbuf, "\"records\":1") != NULL &&
        strstr(rbuf, "\"dim\":3") != NULL);

  snprintf(cmd, sizeof(cmd),
           "\"%s\" restore http://127.0.0.1:%u \"%s\" --collection docs --upsert --json >\"%s\"",
           backup_bin, dst_port, ndjson_path, out_log);
  CHECK(run_prog(cmd) == 0);
  rfp = fopen(out_log, "rb");
  CHECK(rfp != NULL);
  rread = fread(rbuf, 1U, sizeof(rbuf) - 1U, rfp);
  fclose(rfp);
  rbuf[rread] = '\0';
  CHECK(strstr(rbuf, "\"status\":\"ok\"") != NULL && strstr(rbuf, "\"collection\":\"docs\"") != NULL &&
        strstr(rbuf, "\"records\":1") != NULL);

  /* Empty vector collection (0 records, dim=5): backup --json, verify, and restore must succeed */
  CHECK(http_req_simple(src_port, "POST", "/api/collections",
                        "{\"name\":\"empty_vec\",\"dim\":5,\"metric\":\"cosine\"}",
                        body, sizeof(body)) == 201);
  char ebdir_tpl[] = "/tmp/nbase-bkp-empty-XXXXXX";
  char *ebdir = mkdtemp(ebdir_tpl);
  CHECK(ebdir != NULL);
  snprintf(cmd, sizeof(cmd),
           "\"%s\" backup http://127.0.0.1:%u \"%s\" --collection empty_vec --json >\"%s\"",
           backup_bin, src_port, ebdir, out_log);
  CHECK(run_prog(cmd) == 0);
  char endjson[512];
  CHECK(find_ndjson_file(ebdir, endjson));
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" --json >\"%s\"", backup_bin, endjson, out_log);
  CHECK(run_prog(cmd) == 0);
  rfp = fopen(out_log, "rb");
  CHECK(rfp != NULL);
  rread = fread(rbuf, 1U, sizeof(rbuf) - 1U, rfp);
  fclose(rfp);
  rbuf[rread] = '\0';
  CHECK(strstr(rbuf, "\"records\":0") != NULL && strstr(rbuf, "\"dim\":5") != NULL);
  snprintf(cmd, sizeof(cmd),
           "\"%s\" restore http://127.0.0.1:%u \"%s\" --collection empty_vec --json >\"%s\"",
           backup_bin, dst_port, endjson, out_log);
  CHECK(run_prog(cmd) == 0);
  rm_rf(ebdir);

  /* Empty --api-key and directory verify rejections */
  snprintf(cmd, sizeof(cmd), "\"%s\" backup http://127.0.0.1:1 \"%s\" --api-key \"\" >/dev/null 2>&1", backup_bin, bdir);
  CHECK(run_prog(cmd) == 2);
  snprintf(cmd, sizeof(cmd), "\"%s\" verify \"%s\" >/dev/null 2>&1", backup_bin, bdir);
  CHECK(run_prog(cmd) == 3);

  CHECK(http_req_simple(dst_port, "GET", "/api/collections/docs/vectors/77?includeText=true",
                        NULL, body, sizeof(body)) == 200);
  CHECK(strstr(body, "secondary doc") != NULL);

  nbase_http_server_stop(srv_dst);
  nbase_close(dst);
  nbase_http_server_stop(srv_src);
  nbase_close(src);
  rm_rf(bdir);
  rm_rf(sdir);
  rm_rf(ddir);
}

int main(void) {
  const char *backup_bin = getenv("NBASE_BACKUP_BIN");
  if (!backup_bin || backup_bin[0] == '\0') {
    backup_bin = "./nbase-backup";
  }
  test_backup_verify_restore_roundtrip(backup_bin);
  test_verify_invalid_and_legacy(backup_bin);
  test_backup_auth_and_url_validation(backup_bin);
  test_verify_manifest_and_missing_file(backup_bin);
  test_backup_multi_collection_and_cli(backup_bin);
  if (g_failures > 0) {
    fprintf(stderr, "test_backup_c: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_backup_c: ALL PASSED\n");
  return 0;
}
