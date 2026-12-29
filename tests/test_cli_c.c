#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static bool run_capture(const char *cmd, int *out_rc, char *out_buf, size_t out_cap) {
  if (out_buf && out_cap > 0U) out_buf[0] = '\0';
  FILE *fp = popen(cmd, "r");
  if (!fp) return false;
  size_t len = 0U;
  if (out_buf && out_cap > 1U) {
    size_t n;
    while (len + 1U < out_cap && (n = fread(out_buf + len, 1U, out_cap - len - 1U, fp)) > 0U) {
      len += n;
    }
    out_buf[len] = '\0';
  }
  int st = pclose(fp);
  if (out_rc) {
    *out_rc = (st >= 0 && WIFEXITED(st)) ? WEXITSTATUS(st) : -1;
  }
  return true;
}

static void rm_rf(const char *dir) {
  char cmd[512];
  snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", dir);
  int rc = system(cmd);
  (void)rc;
}

static void test_cli_full_workflow(const char *cli) {
  char tpl[] = "/tmp/nbase-cli-c-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  char cmd[1024];
  char out[8192];
  int rc = -1;

  snprintf(cmd, sizeof(cmd), "\"%s\" version", cli);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "nbase-cli") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" init \"%s\" --dim 3 --metric cosine --ef-construction 100", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"hnsw_ef_construction\":100") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" add \"%s\" 1 1,0,0", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" add \"%s\" 2 0,1,0", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" upsert \"%s\" 1 0.9,0.1,0", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" set-meta \"%s\" 1 '{\"cat\":\"ai\",\"score\":10}'", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" get-meta \"%s\" 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "ai") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" set-text \"%s\" 1 \"pure c11 vector database\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" get-text \"%s\" 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "pure c11 vector database") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" search \"%s\" 1,0,0 --k 2 --json", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"id\":1") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" search-text \"%s\" \"vector\" --k 1 --json", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"id\":1") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" count \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "2") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" exists \"%s\" 1,999", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  char exp[512];
  snprintf(exp, sizeof(exp), "%s/export.ndjson", dir);
  snprintf(cmd, sizeof(cmd), "\"%s\" export \"%s\" \"%s\" --include-meta --include-text", cli, dir, exp);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" delete \"%s\" 2", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" count \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "1") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" import \"%s\" \"%s\" --upsert", cli, dir, exp);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" count \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "2") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" delete-text \"%s\" 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" delete-meta \"%s\" 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" rebuild \"%s\" --threads 2 --ef-construction 160", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"hnsw_ef_construction\":160") != NULL);
  CHECK(strstr(out, "3") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" rebuild \"%s\" --ef-construction 0 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  rm_rf(dir);
}

static void test_cli_compact_checkpoint_and_rebuild_lifecycle(const char *cli) {
  char tpl[] = "/tmp/nbase-cli-lc-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  char cmd[1024];
  char out[8192];
  int rc = -1;

  snprintf(cmd, sizeof(cmd), "\"%s\" init \"%s\" --dim 4 --metric euclidean --ef-construction 64", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  for (int i = 1; i <= 6; i++) {
    snprintf(cmd, sizeof(cmd), "\"%s\" add \"%s\" %d %d,0,0,1", cli, dir, i, i);
    CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  }
  snprintf(cmd, sizeof(cmd), "\"%s\" set-meta \"%s\" 2 '{\"tier\":\"gold\",\"rank\":2}'", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" set-text \"%s\" 2 \"checkpoint compact lifecycle doc\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  /* Delete half the vectors to create tombstones */
  for (int i = 3; i <= 5; i++) {
    snprintf(cmd, sizeof(cmd), "\"%s\" delete \"%s\" %d", cli, dir, i);
    CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  }

  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"active_vectors\":3") != NULL);
  CHECK(strstr(out, "\"tombstones\":3") != NULL);
  CHECK(strstr(out, "\"total_slots\":6") != NULL);

  /* Compact should eliminate tombstones and shrink total_slots while keeping records intact */
  snprintf(cmd, sizeof(cmd), "\"%s\" compact \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "Compacted") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"active_vectors\":3") != NULL);
  CHECK(strstr(out, "\"tombstones\":0") != NULL);
  CHECK(strstr(out, "\"total_slots\":3") != NULL);
  CHECK(strstr(out, "\"hnsw_active_nodes\":3") != NULL);
  CHECK(strstr(out, "\"text_docs\":1") != NULL);

  /* Checkpoint should truncate wal.nbw cleanly to its 64-byte header */
  snprintf(cmd, sizeof(cmd), "\"%s\" checkpoint \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "Checkpointed WAL") != NULL);

  char wal_path[512];
  snprintf(wal_path, sizeof(wal_path), "%s/wal.nbw", dir);
  struct stat st;
  CHECK(stat(wal_path, &st) == 0);
  CHECK(st.st_size == 64);

  /* Rebuild with new ef_construction and verify data/meta/text/search integrity */
  snprintf(cmd, sizeof(cmd), "\"%s\" rebuild \"%s\" --threads 2 --ef-construction 128", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"hnsw_ef_construction\":128") != NULL);
  CHECK(strstr(out, "\"active_vectors\":3") != NULL);
  CHECK(strstr(out, "\"tombstones\":0") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" get-meta \"%s\" 2", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "gold") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" get-text \"%s\" 2", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "checkpoint compact lifecycle doc") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" search \"%s\" 2,0,0,1 --k 1 --json", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"id\":2") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" search-text \"%s\" \"lifecycle\" --k 1 --json", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"id\":2") != NULL);

  /* Invalid arg counts should fail cleanly */
  snprintf(cmd, sizeof(cmd), "\"%s\" compact 2>&1", cli);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" checkpoint 2>&1", cli);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  rm_rf(dir);
}

static void test_cli_check_update_validation(const char *cli) {
  char cmd[512];
  char out[1024];
  int rc = -1;
  snprintf(cmd, sizeof(cmd), "\"%s\" check-update --repo \"invalid repo\" 2>&1", cli);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "invalid repository") != NULL);
}

static void test_cli_ef_construction_bounds(const char *cli) {
  char tpl[] = "/tmp/nbase-cli-ef-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);

  char cmd[1024];
  char out[2048];
  int rc = -1;

  const char *bad_vals[] = {"0", "100001", "abc", "-5"};
  for (size_t i = 0; i < sizeof(bad_vals) / sizeof(bad_vals[0]); i++) {
    snprintf(cmd, sizeof(cmd), "\"%s\" init \"%s\" --dim 3 --ef-construction %s 2>&1", cli, dir, bad_vals[i]);
    CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
    CHECK(strstr(out, "Invalid --ef-construction") != NULL);
  }
  snprintf(cmd, sizeof(cmd), "\"%s\" init \"%s\" --dim 3 --ef-construction 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" init \"%s\" --dim 3 --ef-construction 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" info \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"hnsw_ef_construction\":1") != NULL);

  for (size_t i = 0; i < sizeof(bad_vals) / sizeof(bad_vals[0]); i++) {
    snprintf(cmd, sizeof(cmd), "\"%s\" rebuild \"%s\" --ef-construction %s 2>&1", cli, dir, bad_vals[i]);
    CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
    CHECK(strstr(out, "Invalid --ef-construction") != NULL);
  }
  snprintf(cmd, sizeof(cmd), "\"%s\" rebuild \"%s\" --ef-construction 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  rm_rf(dir);
}

static void test_cli_table_workflow(const char *cli) {
  char tpl[] = "/tmp/nbase-cli-tbl-XXXXXX";
  char *dir = mkdtemp(tpl);
  CHECK(dir != NULL);
  rmdir(dir);

  char cmd[1024];
  char out[8192];
  int rc = -1;

  /* Missing directory must fail cleanly for read/upsert/admin commands */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-get \"%s\" user:1 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "not found") != NULL);

  /* table-init creates dim=0 table directory + snapshot */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-init \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"dim\":0") != NULL && strstr(out, "\"kind\":\"table\"") != NULL);

  /* Upsert rows with JSON fields and --if-absent guard */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:alice\" '{\"role\":\"admin\",\"score\":20}' --ttl 600 --if-absent", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"created\":true") != NULL && strstr(out, "\"role\":\"admin\"") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:alice\" '{\"score\":99}' --if-absent 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:bob\" '{\"role\":\"member\",\"score\":50}'", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  /* CAS --if-match and --atomic-inc counters + validation rejections */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:bob\" '{\"tag\":\"v2\"}' --if-match '{\"score\":50}' --atomic-inc '{\"score\":7}'", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"score\":57") != NULL && strstr(out, "\"tag\":\"v2\"") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:bob\" '{\"tag\":\"v3\"}' --if-match '{\"score\":50}' 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:bob\" --if-match '{\"a\":1,\"b\":2}' 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "Invalid --if-match") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:bob\" --atomic-inc '{\"tag\":\"bad\"}' 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "Invalid --atomic-inc") != NULL);

  /* Get, query (filter/sort_by/desc/limit), stats, checkpoint */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-get \"%s\" \"user:alice\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"score\":20") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-query \"%s\" --sort-by score --desc --limit 1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"total\":2") != NULL && strstr(out, "\"count\":1") != NULL && strstr(out, "user:bob") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-query \"%s\" --filter '{\"role\":\"admin\"}'", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"total\":1") != NULL && strstr(out, "user:alice") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-stats \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"active_rows\":2") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-checkpoint \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"success\":true") != NULL);

  /* Delete, sweep, compact */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-delete \"%s\" \"user:alice\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"deleted\":true") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-get \"%s\" \"user:alice\" 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-sweep \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"swept\":0") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-compact \"%s\"", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  /* Invalid bounds rejected */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-query \"%s\" --limit 2000 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "Invalid --limit") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:x\" --ttl -2 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  CHECK(strstr(out, "Invalid --ttl") != NULL);

  /* table-export -> file & stdout, plus table-import into a second table dir */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-upsert \"%s\" \"user:carol\" '{\"role\":\"admin\",\"score\":88,\"active\":true}' --ttl 3600", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  char ndjson[512];
  snprintf(ndjson, sizeof(ndjson), "%s-export.ndjson", dir);
  snprintf(cmd, sizeof(cmd), "\"%s\" table-export \"%s\" \"%s\" --filter '{\"role\":\"admin\"}' --sort-by score --desc", cli, dir, ndjson);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"exported\":1") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-export \"%s\" -", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"pk\":\"user:carol\"") != NULL && strstr(out, "\"pk\":\"user:bob\"") != NULL);

  /* Append one expired record & one future ttl_sec record, import into dst dir */
  FILE *nfp = fopen(ndjson, "a");
  CHECK(nfp != NULL);
  fprintf(nfp, "{\"pk\":\"user:expired\",\"expires_at_ms\":1000,\"fields\":{\"role\":\"old\"}}\n");
  fprintf(nfp, "{\"pk\":\"user:ttl\",\"ttl_sec\":120,\"fields\":{\"score\":5,\"ratio\":1.5}}\n");
  fclose(nfp);

  char dst_tpl[] = "/tmp/nbase-cli-tbl-dst-XXXXXX";
  char *dst_dir = mkdtemp(dst_tpl);
  CHECK(dst_dir != NULL);
  rmdir(dst_dir);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-init \"%s\"", cli, dst_dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-import \"%s\" \"%s\"", cli, dst_dir, ndjson);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"imported\":2") != NULL && strstr(out, "\"skipped_expired\":1") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-get \"%s\" \"user:carol\"", cli, dst_dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc == 0);
  CHECK(strstr(out, "\"score\":88") != NULL && strstr(out, "\"active\":true") != NULL);

  snprintf(cmd, sizeof(cmd), "\"%s\" table-get \"%s\" \"user:expired\" 2>&1", cli, dst_dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  /* --if-absent rejects duplicate primary key */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-import \"%s\" \"%s\" --if-absent 2>&1", cli, dst_dir, ndjson);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  /* Reject directory output path & malformed filter flag */
  snprintf(cmd, sizeof(cmd), "\"%s\" table-export \"%s\" \"%s\" 2>&1", cli, dir, dst_dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);
  snprintf(cmd, sizeof(cmd), "\"%s\" table-export \"%s\" - --filter 2>&1", cli, dir);
  CHECK(run_capture(cmd, &rc, out, sizeof(out)) && rc != 0);

  remove(ndjson);
  rm_rf(dst_dir);
  rm_rf(dir);
}

int main(void) {
  const char *cli = getenv("NBASE_CLI_BIN");
  if (!cli || cli[0] == '\0') {
    cli = "./nbase-cli";
  }
  test_cli_full_workflow(cli);
  test_cli_compact_checkpoint_and_rebuild_lifecycle(cli);
  test_cli_check_update_validation(cli);
  test_cli_ef_construction_bounds(cli);
  test_cli_table_workflow(cli);
  if (g_failures > 0) {
    fprintf(stderr, "test_cli_c: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test_cli_c: ALL PASSED\n");
  return 0;
}
