#include "studio_cli.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <direct.h>
#define nb_mkdir(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define nb_mkdir(p) mkdir(p, 0755)
#endif

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, \
                   #cond);                                                   \
      std::abort();                                                          \
    }                                                                        \
  } while (0)

static void write_rel_snap(const std::string &path, uint64_t active_rows) {
#pragma pack(push, 1)
  struct RelSnapHdr {
    uint8_t magic[8];
    uint32_t version;
    uint32_t reserved;
    uint64_t active_rows;
    uint64_t payload_bytes;
    uint32_t payload_crc32;
    uint32_t header_crc32;
  };
#pragma pack(pop)
  RelSnapHdr hdr;
  std::memset(&hdr, 0, sizeof(hdr));
  std::memcpy(hdr.magic, "NBASETB1", 8);
  hdr.version = 1U;
  hdr.active_rows = active_rows;
  FILE *fp = std::fopen(path.c_str(), "wb");
  CHECK(fp != nullptr);
  CHECK(std::fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
  std::fclose(fp);
}

static void write_rel_wal(const std::string &path, size_t extra_bytes) {
#pragma pack(push, 1)
  struct RelWalHdr {
    uint8_t magic[8];
    uint32_t version;
    uint32_t header_crc32;
  };
#pragma pack(pop)
  RelWalHdr hdr;
  std::memset(&hdr, 0, sizeof(hdr));
  std::memcpy(hdr.magic, "NBASETW1", 8);
  hdr.version = 1U;
  FILE *fp = std::fopen(path.c_str(), "wb");
  CHECK(fp != nullptr);
  CHECK(std::fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
  for (size_t i = 0; i < extra_bytes; i++) {
    CHECK(std::fputc(0xAA, fp) != EOF);
  }
  std::fclose(fp);
}

static void write_nbv_hdr(const std::string &path, uint32_t dim, uint32_t metric,
                          uint64_t slots, uint64_t active) {
  struct NbvHdr {
    uint8_t magic[8];
    uint32_t version;
    uint32_t dim;
    uint32_t metric;
    uint32_t flags;
    uint64_t slot_count;
    uint64_t active_count;
  };
  NbvHdr hdr;
  std::memset(&hdr, 0, sizeof(hdr));
  std::memcpy(hdr.magic, "NBASEVC1", 8);
  hdr.version = 1U;
  hdr.dim = dim;
  hdr.metric = metric;
  hdr.slot_count = slots;
  hdr.active_count = active;
  FILE *fp = std::fopen(path.c_str(), "wb");
  CHECK(fp != nullptr);
  CHECK(std::fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
  std::fclose(fp);
}

static void test_parse_valid_and_flags() {
  char p0[] = "nbase-studio";
  char p1[] = "--data-dir";
  char p2[] = "/tmp/nb_data";
  char p3[] = "--port";
  char p4[] = "2307";
  char p5[] = "--dim";
  char p6[] = "384";
  char p7[] = "--dump-status";
  char *argv[] = {p0, p1, p2, p3, p4, p5, p6, p7};

  nbase_studio_cli::StudioCliOptions opts;
  std::string err;
  CHECK(nbase_studio_cli::parse_studio_args(8, argv, "./default", opts, err));
  CHECK(err.empty());
  CHECK(opts.data_dir == "/tmp/nb_data");
  CHECK(opts.port == 2307U);
  CHECK(opts.dim == 384U);
  CHECK(opts.dump_status);
  CHECK(!opts.show_help);
  CHECK(!opts.show_version);

  char h1[] = "--help";
  char *hargv[] = {p0, h1};
  CHECK(nbase_studio_cli::parse_studio_args(2, hargv, "./default", opts, err));
  CHECK(opts.show_help);
  CHECK(opts.data_dir == "./default");
  CHECK(opts.port == 1307U);
  CHECK(opts.dim == 128U);

  char v1[] = "-v";
  char *vargv[] = {p0, v1};
  CHECK(nbase_studio_cli::parse_studio_args(2, vargv, "./default", opts, err));
  CHECK(opts.show_version);
}

static void test_parse_rejections() {
  nbase_studio_cli::StudioCliOptions opts;
  std::string err;
  char p0[] = "nbase-studio";

  const char *bad_ports[] = {"0", "65536", "abc", "80x", "-1"};
  for (const char *bp : bad_ports) {
    char fl[] = "--port";
    char val[32];
    std::snprintf(val, sizeof(val), "%s", bp);
    char *argv[] = {p0, fl, val};
    CHECK(!nbase_studio_cli::parse_studio_args(3, argv, "./d", opts, err));
    CHECK(err.find("Invalid --port") != std::string::npos);
  }

  const char *bad_dims[] = {"0", "65537", "nope", "12a"};
  for (const char *bd : bad_dims) {
    char fl[] = "--dim";
    char val[32];
    std::snprintf(val, sizeof(val), "%s", bd);
    char *argv[] = {p0, fl, val};
    CHECK(!nbase_studio_cli::parse_studio_args(3, argv, "./d", opts, err));
    CHECK(err.find("Invalid --dim") != std::string::npos);
  }

  char mp[] = "--port";
  char *mp_argv[] = {p0, mp};
  CHECK(!nbase_studio_cli::parse_studio_args(2, mp_argv, "./d", opts, err));
  CHECK(err.find("Missing value for --port") != std::string::npos);

  char md[] = "--dim";
  char *md_argv[] = {p0, md};
  CHECK(!nbase_studio_cli::parse_studio_args(2, md_argv, "./d", opts, err));
  CHECK(err.find("Missing value for --dim") != std::string::npos);

  char mdd[] = "--data-dir";
  char *mdd_argv[] = {p0, mdd};
  CHECK(!nbase_studio_cli::parse_studio_args(2, mdd_argv, "./d", opts, err));
  CHECK(err.find("Missing value for --data-dir") != std::string::npos);

  char edd[] = "";
  char *edd_argv[] = {p0, mdd, edd};
  CHECK(!nbase_studio_cli::parse_studio_args(3, edd_argv, "./d", opts, err));
  CHECK(err.find("Empty --data-dir") != std::string::npos);

  char unk[] = "--bogus";
  char *unk_argv[] = {p0, unk};
  CHECK(!nbase_studio_cli::parse_studio_args(2, unk_argv, "./d", opts, err));
  CHECK(err.find("Unknown option") != std::string::npos);
}

static void test_dir_inspection_and_json() {
#ifdef _WIN32
  std::string base = ".\\nb_studio_cli_test_dir";
  const char sep = '\\';
#else
  std::string base = "/tmp/nb_studio_cli_test_dir";
  const char sep = '/';
#endif
  (void)nb_mkdir(base.c_str());
  std::string cols = base + sep + "collections";
  (void)nb_mkdir(cols.c_str());
  std::string vec_col = cols + sep + "docs_vec";
  std::string tbl_col = cols + sep + "kv_state";
  (void)nb_mkdir(vec_col.c_str());
  (void)nb_mkdir(tbl_col.c_str());

  write_nbv_hdr(base + sep + "vectors.nbv", 64U, NBASE_METRIC_COSINE, 100ULL, 42ULL);
  write_nbv_hdr(vec_col + sep + "vectors.nbv", 384U, NBASE_METRIC_EUCLIDEAN, 20ULL, 15ULL);
  write_rel_snap(tbl_col + sep + "table.nbt", 77ULL);
  write_rel_wal(tbl_col + sep + "table.nbwt", 48U);

  nbase_studio_cli::RelTableHeaderInfo rel;
  CHECK(nbase_studio_cli::inspect_rel_table_dir(tbl_col, rel));
  CHECK(rel.present && rel.has_snapshot && rel.has_wal);
  CHECK(rel.active_rows == 77ULL);
  CHECK(rel.snapshot_bytes > 0ULL && rel.wal_bytes == 64ULL);
  CHECK(rel.size_bytes == rel.snapshot_bytes + rel.wal_bytes);

  nbase_studio_cli::NbvHeaderInfo nbv;
  CHECK(nbase_studio_cli::inspect_nbv_dir(vec_col, nbv));
  CHECK(nbv.present && nbv.dim == 384U && nbv.active_count == 15ULL);

  nbase_studio_cli::StudioCliOptions opts;
  opts.port = 1308U;
  opts.dim = 64U;
  opts.data_dir = base + "\\\"quoted";
  const std::string esc = nbase_studio_cli::build_status_json(opts);
  CHECK(esc.find("\\\\\\\"quoted") != std::string::npos);

  opts.data_dir = base;
  const std::string json = nbase_studio_cli::build_status_json(opts);
  CHECK(json.find("\"name\":\"nbase-studio\"") != std::string::npos);
  CHECK(json.find("\"initialized\":true") != std::string::npos);
  CHECK(json.find("\"table_wal_bytes\":64") != std::string::npos);
  CHECK(json.find("\"vector_collections\":1") != std::string::npos);
  CHECK(json.find("\"table_collections\":1") != std::string::npos);
  CHECK(json.find("\"active\":42") != std::string::npos);
  CHECK(json.find("\"metric\":\"cosine\"") != std::string::npos);
  CHECK(json.find("\"collections\":[") != std::string::npos);
  CHECK(json.find("\"name\":\"docs_vec\",\"kind\":\"vector\",\"dim\":384") != std::string::npos);
  CHECK(json.find("\"name\":\"kv_state\",\"kind\":\"table\",\"dim\":0,\"metric\":\"none\",\"active\":77") != std::string::npos);
  CHECK(json.find("\"wal_bytes\":64") != std::string::npos);

  CHECK(nbase_studio_cli::format_size_human(512ULL) == "0.5 KB");
  CHECK(nbase_studio_cli::format_size_human(2ULL * 1024ULL * 1024ULL) == "2.00 MB");

  std::remove((tbl_col + sep + "table.nbwt").c_str());
  std::remove((tbl_col + sep + "table.nbt").c_str());
  std::remove((vec_col + sep + "vectors.nbv").c_str());
  std::remove((base + sep + "vectors.nbv").c_str());
}

static void test_create_collection_dir() {
#ifdef _WIN32
  std::string base = ".\\nb_studio_create_test_dir";
  const char sep = '\\';
#else
  std::string base = "/tmp/nb_studio_create_test_dir";
  const char sep = '/';
#endif
  (void)nb_mkdir(base.c_str());
  std::string err;

  /* Reject invalid names, 'default', and oversized dim */
  CHECK(!nbase_studio_cli::create_collection_dir(base, "default", 0U, NBASE_METRIC_COSINE, err) && !err.empty());
  CHECK(!nbase_studio_cli::create_collection_dir(base, "../bad", 64U, NBASE_METRIC_COSINE, err) && !err.empty());
  CHECK(!nbase_studio_cli::create_collection_dir(base, "too_big", 65537U, NBASE_METRIC_COSINE, err) && !err.empty());

  /* Create dim=0 table collection and vector collection */
  CHECK(nbase_studio_cli::create_collection_dir(base, "kv_studio_tbl", 0U, NBASE_METRIC_COSINE, err));
  CHECK(err.empty());
  CHECK(nbase_studio_cli::create_collection_dir(base, "emb_studio_vec", 32U, NBASE_METRIC_EUCLIDEAN, err));
  CHECK(err.empty());

  /* Duplicate rejection */
  CHECK(!nbase_studio_cli::create_collection_dir(base, "kv_studio_tbl", 0U, NBASE_METRIC_COSINE, err));
  CHECK(err.find("already exists") != std::string::npos);

  const nbase_studio_cli::DataDirSummary sum = nbase_studio_cli::inspect_data_dir(base);
  CHECK(sum.table_collections == 1U);
  CHECK(sum.vector_collections == 1U);

  std::string tdir = base + sep + "collections" + sep + "kv_studio_tbl";
  std::string vdir = base + sep + "collections" + sep + "emb_studio_vec";
  std::remove((tdir + sep + "table.nbwt").c_str());
  std::remove((vdir + sep + "vectors.nbv").c_str());
  std::remove((vdir + sep + "hnsw.nbi").c_str());
  std::remove((vdir + sep + "meta.nbm").c_str());
  std::remove((vdir + sep + "bm25.nbbm").c_str());
  std::remove((vdir + sep + "snapshot.man").c_str());
}

static void test_maintain_table_collection_dir() {
#ifdef _WIN32
  std::string base = ".\\nb_studio_maint_test_dir";
  const char sep = '\\';
#else
  std::string base = "/tmp/nb_studio_maint_test_dir";
  const char sep = '/';
#endif
  (void)nb_mkdir(base.c_str());
  std::string err;
  CHECK(nbase_studio_cli::create_collection_dir(base, "maint_tbl", 0U, NBASE_METRIC_COSINE, err));
  std::string tdir = base + sep + "collections" + sep + "maint_tbl";

  nbase_rel_table_t *tbl = nullptr;
  CHECK(nbase_rel_table_open(tdir.c_str(), &tbl) == NBASE_OK && tbl != nullptr);
  nbase_meta_field_t f;
  std::memset(&f, 0, sizeof(f));
  f.key = "role";
  f.value.type = NBASE_META_STRING;
  f.value.as.str = "admin";
  nbase_rel_upsert_opts_t opts;
  std::memset(&opts, 0, sizeof(opts));
  CHECK(nbase_rel_table_upsert(tbl, "k_keep", &f, 1U, &opts, 1000LL, nullptr) == NBASE_OK);
  CHECK(nbase_rel_table_upsert(tbl, "k_del", &f, 1U, &opts, 1000LL, nullptr) == NBASE_OK);
  CHECK(nbase_rel_table_delete(tbl, "k_del", 1000LL) == NBASE_OK);
  opts.ttl_sec = 1LL;
  CHECK(nbase_rel_table_upsert(tbl, "k_exp", &f, 1U, &opts, 1000LL, nullptr) == NBASE_OK);
  nbase_rel_table_close(tbl);

  nbase_studio_cli::RelTableHeaderInfo pre;
  CHECK(nbase_studio_cli::inspect_rel_table_dir(tdir, pre));
  CHECK(pre.has_wal && pre.wal_bytes > 16ULL);

  std::string ui_msg;
  CHECK(nbase_studio_cli::maintain_collection_ui(base, "maint_tbl", "default", nullptr, nullptr, ui_msg));
  CHECK(ui_msg.find("Table 'maint_tbl': 1 rows, swept 1, tombstones 0") != std::string::npos);

  nbase_studio_cli::RelTableHeaderInfo post;
  CHECK(nbase_studio_cli::inspect_rel_table_dir(tdir, post));
  CHECK(post.has_snapshot && post.active_rows == 1ULL && post.wal_bytes == 16ULL);

  nbase_studio_cli::RelTableMaintenanceResult non_tbl;
  CHECK(!nbase_studio_cli::maintain_table_collection_dir(base, non_tbl, err) && !err.empty());

  std::remove((tdir + sep + "table.nbt").c_str());
  std::remove((tdir + sep + "table.nbwt").c_str());
}

static void test_preview_table_and_inspect_collection() {
#ifdef _WIN32
  std::string base = ".\\nb_studio_inspect_test_dir";
  const char sep = '\\';
#else
  std::string base = "/tmp/nb_studio_inspect_test_dir";
  const char sep = '/';
#endif
  (void)nb_mkdir(base.c_str());
  std::string err;
  CHECK(nbase_studio_cli::create_collection_dir(base, "insp_tbl", 0U, NBASE_METRIC_COSINE, err));
  CHECK(nbase_studio_cli::create_collection_dir(base, "insp_vec", 16U, NBASE_METRIC_COSINE, err));
  std::string tdir = base + sep + "collections" + sep + "insp_tbl";
  std::string vdir = base + sep + "collections" + sep + "insp_vec";

  nbase_rel_table_t *tbl = nullptr;
  CHECK(nbase_rel_table_open(tdir.c_str(), &tbl) == NBASE_OK && tbl != nullptr);
  nbase_meta_field_t flds[4];
  std::memset(flds, 0, sizeof(flds));
  flds[0].key = "name";
  flds[0].value.type = NBASE_META_STRING;
  flds[0].value.as.str = "alice";
  flds[1].key = "score";
  flds[1].value.type = NBASE_META_INT64;
  flds[1].value.as.i64 = 42LL;
  flds[2].key = "ratio";
  flds[2].value.type = NBASE_META_DOUBLE;
  flds[2].value.as.f64 = 0.75;
  flds[3].key = "active";
  flds[3].value.type = NBASE_META_BOOL;
  flds[3].value.as.b = true;
  nbase_rel_upsert_opts_t opts;
  std::memset(&opts, 0, sizeof(opts));
  opts.ttl_sec = 60LL;
  CHECK(nbase_rel_table_upsert(tbl, "user:alice", flds, 4U, &opts, nbase_rel_now_ms(), nullptr) == NBASE_OK);
  nbase_rel_table_close(tbl);

  std::string title, body;
  CHECK(nbase_studio_cli::inspect_collection_ui(base, "insp_tbl", "default", nullptr, 20U, title, body, err));
  CHECK(title == "Table Collection: insp_tbl");
  CHECK(body.find("Kind: Table (dim: 0)") != std::string::npos);
  CHECK(body.find("pk=\"user:alice\"") != std::string::npos);
  CHECK(body.find("name=\"alice\"") != std::string::npos);
  CHECK(body.find("score=42") != std::string::npos);
  CHECK(body.find("ratio=0.75") != std::string::npos);
  CHECK(body.find("active=true") != std::string::npos);

  CHECK(nbase_studio_cli::inspect_collection_ui(base, "insp_vec", "default", nullptr, 20U, title, body, err));
  CHECK(title == "Vector Collection: insp_vec");
  CHECK(body.find("Kind: Vector (on-disk)") != std::string::npos);
  CHECK(body.find("Dim: 16") != std::string::npos);

  CHECK(!nbase_studio_cli::inspect_collection_ui(base, "nonexistent", "default", nullptr, 20U, title, body, err) && !err.empty());
  CHECK(!nbase_studio_cli::preview_table_collection_dir(vdir, 20U, body, err) && !err.empty());

  std::string dmsg;
  CHECK(!nbase_studio_cli::delete_collection_ui(base, "default", "default", nullptr, dmsg));
  CHECK(!nbase_studio_cli::delete_collection_ui(base, "insp_tbl", "insp_tbl", nullptr, dmsg));
  CHECK(!nbase_studio_cli::delete_collection_ui(base, "../bad", "default", nullptr, dmsg));
  CHECK(!nbase_studio_cli::delete_collection_ui(base, "missing_col", "default", nullptr, dmsg));
  CHECK(nbase_studio_cli::delete_collection_ui(base, "insp_tbl", "default", nullptr, dmsg));
  CHECK(!nbase_studio_cli::inspect_collection_ui(base, "insp_tbl", "default", nullptr, 20U, title, body, err));
  CHECK(nbase_studio_cli::delete_collection_ui(base, "insp_vec", "default", nullptr, dmsg));
  CHECK(!nbase_studio_cli::inspect_collection_ui(base, "insp_vec", "default", nullptr, 20U, title, body, err));
  (void)nbase_studio_cli::remove_dir_recursive(base);
}

static void test_export_collection_ndjson_ui() {
#ifdef _WIN32
  std::string base = ".\\nb_studio_export_test_dir";
  std::string out_tbl = ".\\nb_studio_export_tbl.ndjson";
  std::string out_vec = ".\\nb_studio_export_vec.ndjson";
  std::string dir_target = ".";
  const char sep = '\\';
#else
  std::string base = "/tmp/nb_studio_export_test_dir";
  std::string out_tbl = "/tmp/nb_studio_export_tbl.ndjson";
  std::string out_vec = "/tmp/nb_studio_export_vec.ndjson";
  std::string dir_target = "/tmp";
  const char sep = '/';
#endif
  (void)nbase_studio_cli::remove_dir_recursive(base);
  std::remove(out_tbl.c_str());
  std::remove(out_vec.c_str());
  CHECK(nb_mkdir(base.c_str()) == 0);

  std::string err;
  CHECK(nbase_studio_cli::create_collection_dir(base, "exp_tbl", 0U, NBASE_METRIC_COSINE, err));
  CHECK(nbase_studio_cli::create_collection_dir(base, "exp_vec", 4U, NBASE_METRIC_COSINE, err));
  std::string tdir = base + sep + "collections" + sep + "exp_tbl";
  std::string vdir = base + sep + "collections" + sep + "exp_vec";

  nbase_rel_table_t *tbl = nullptr;
  CHECK(nbase_rel_table_open(tdir.c_str(), &tbl) == NBASE_OK && tbl != nullptr);
  nbase_meta_field_t tf[2];
  std::memset(tf, 0, sizeof(tf));
  tf[0].key = "note";
  tf[0].value.type = NBASE_META_STRING;
  tf[0].value.as.str = "a\"b\\c";
  tf[1].key = "count";
  tf[1].value.type = NBASE_META_INT64;
  tf[1].value.as.i64 = 7LL;
  nbase_rel_upsert_opts_t topts;
  std::memset(&topts, 0, sizeof(topts));
  CHECK(nbase_rel_table_upsert(tbl, "row:1", tf, 2U, &topts, nbase_rel_now_ms(), nullptr) == NBASE_OK);
  nbase_rel_table_close(tbl);

  nbase_db_t *vdb = nullptr;
  CHECK(nbase_open_wal(vdir.c_str(), &vdb) == NBASE_OK && vdb != nullptr);
  const float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  const float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  CHECK(nbase_upsert(vdb, 10ULL, v1, 4U) == NBASE_OK);
  CHECK(nbase_set_text(vdb, 10ULL, "hello \"world\"") == NBASE_OK);
  nbase_meta_field_t mf;
  std::memset(&mf, 0, sizeof(mf));
  mf.key = "tag";
  mf.value.type = NBASE_META_STRING;
  mf.value.as.str = "alpha";
  CHECK(nbase_set_meta(vdb, 10ULL, &mf, 1U) == NBASE_OK);
  CHECK(nbase_upsert(vdb, 20ULL, v2, 4U) == NBASE_OK);
  CHECK(nbase_save(vdb, vdir.c_str()) == NBASE_OK);
  CHECK(nbase_wal_checkpoint(vdb) == NBASE_OK);
  nbase_close(vdb);

  auto read_all = [](const std::string &p) -> std::string {
    FILE *fp = std::fopen(p.c_str(), "rb");
    if (!fp) return "";
    std::string s;
    char buf[1024];
    size_t n = 0;
    while ((n = std::fread(buf, 1U, sizeof(buf), fp)) > 0U) s.append(buf, n);
    std::fclose(fp);
    return s;
  };

  uint64_t exported = 0ULL;
  std::string msg;
  CHECK(nbase_studio_cli::export_collection_ndjson_ui(
      base, "exp_tbl", "default", nullptr, out_tbl, exported, msg));
  CHECK(exported == 1ULL);
  std::string t_ndjson = read_all(out_tbl);
  CHECK(t_ndjson.find("\"pk\":\"row:1\"") != std::string::npos);
  CHECK(t_ndjson.find("\"note\":\"a\\\"b\\\\c\"") != std::string::npos);
  CHECK(t_ndjson.find("\"count\":7") != std::string::npos);

  CHECK(nbase_studio_cli::export_collection_ndjson_ui(
      base, "exp_vec", "default", nullptr, out_vec, exported, msg));
  CHECK(exported == 2ULL);
  std::string v_ndjson = read_all(out_vec);
  CHECK(v_ndjson.find("\"id\":10") != std::string::npos);
  CHECK(v_ndjson.find("\"text\":\"hello \\\"world\\\"\"") != std::string::npos);
  CHECK(v_ndjson.find("\"tag\":\"alpha\"") != std::string::npos);
  CHECK(v_ndjson.find("\"id\":20") != std::string::npos);

  CHECK(!nbase_studio_cli::export_collection_ndjson_ui(
      base, "../bad", "default", nullptr, out_tbl, exported, msg));
  CHECK(!nbase_studio_cli::export_collection_ndjson_ui(
      base, "exp_tbl", "default", nullptr, "", exported, msg));
  CHECK(!nbase_studio_cli::export_collection_ndjson_ui(
      base, "exp_tbl", "default", nullptr, dir_target, exported, msg));
  CHECK(!nbase_studio_cli::export_collection_ndjson_ui(
      base, "missing_col", "default", nullptr, out_tbl, exported, msg));

  std::remove(out_tbl.c_str());
  std::remove(out_vec.c_str());
  (void)nbase_studio_cli::remove_dir_recursive(base);
}

static void test_run_studio_search() {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_COSINE;
  nbase_db_t *db = nullptr;
  CHECK(nbase_create(&cfg, &db) == NBASE_OK && db != nullptr);

  const float v1[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  const float v2[4] = {0.99f, 0.14f, 0.0f, 0.0f};
  const float v3[4] = {0.98f, 0.19f, 0.0f, 0.0f};
  const float v4[4] = {0.6f, 0.8f, 0.0f, 0.0f};
  CHECK(nbase_upsert(db, 1ULL, v1, 4U) == NBASE_OK);
  CHECK(nbase_upsert(db, 2ULL, v2, 4U) == NBASE_OK);
  CHECK(nbase_upsert(db, 3ULL, v3, 4U) == NBASE_OK);
  CHECK(nbase_upsert(db, 4ULL, v4, 4U) == NBASE_OK);
  CHECK(nbase_set_text(db, 1ULL, "alpha server cluster") == NBASE_OK);
  CHECK(nbase_set_text(db, 2ULL, "alpha server node") == NBASE_OK);
  CHECK(nbase_set_text(db, 4ULL, "distinct vector topic") == NBASE_OK);

  std::vector<nbase_scored_id_t> res;
  std::string err;

  /* Standard vector search returns near-duplicates 1 then 2. */
  CHECK(nbase_studio_cli::run_studio_search(db, 1, "", v1, 4U, 2U, false, 0.5f, res, err));
  CHECK(res.size() == 2U && res[0].id == 1ULL && res[1].id == 2ULL);

  /* Diversity (MMR) with low lambda promotes orthogonal vector 4 ahead of duplicates. */
  CHECK(nbase_studio_cli::run_studio_search(db, 1, "", v1, 4U, 2U, true, 0.2f, res, err));
  CHECK(res.size() == 2U && res[0].id == 1ULL && res[1].id == 4ULL);

  /* BM25 and Hybrid modes with MMR reranking. */
  CHECK(nbase_studio_cli::run_studio_search(db, 0, "alpha", nullptr, 0U, 2U, true, 0.5f, res, err));
  CHECK(res.size() == 2U && err.empty());
  CHECK(nbase_studio_cli::run_studio_search(db, 2, "alpha", v1, 4U, 2U, true, 0.5f, res, err));
  CHECK(res.size() == 2U && err.empty());

  /* Invalid arguments rejected cleanly. */
  CHECK(!nbase_studio_cli::run_studio_search(nullptr, 0, "alpha", nullptr, 0U, 2U, false, 0.5f, res, err) && !err.empty());
  CHECK(!nbase_studio_cli::run_studio_search(db, 1, "alpha", nullptr, 0U, 2U, false, 0.5f, res, err) && !err.empty());
  CHECK(!nbase_studio_cli::run_studio_search(db, 1, "", v1, 4U, 2U, true, 1.5f, res, err) && !err.empty());

  nbase_close(db);
}

static void test_dir_and_file_uri_helpers() {
#ifdef _WIN32
  const std::string dir = ".\\nb_studio_dir_uri_test";
  const char sep = '\\';
#else
  const std::string dir = "/tmp/nb_studio_dir_uri_test";
  const char sep = '/';
#endif
  (void)nbase_studio_cli::remove_dir_recursive(dir);
  CHECK(nb_mkdir(dir.c_str()) == 0);
  CHECK(nbase_studio_cli::is_existing_dir_path(dir));
  CHECK(!nbase_studio_cli::is_existing_dir_path(dir + sep + "missing_sub"));
  CHECK(!nbase_studio_cli::is_existing_dir_path(""));

  const std::string fpath = dir + sep + "not_a_dir.txt";
  {
    FILE *fp = std::fopen(fpath.c_str(), "wb");
    CHECK(fp != nullptr);
    if (fp) std::fclose(fp);
  }
  CHECK(!nbase_studio_cli::is_existing_dir_path(fpath));

  std::string uri;
  CHECK(nbase_studio_cli::path_to_file_uri("/tmp/nbase data/dir#1?x=2", uri));
  CHECK(uri == "file:///tmp/nbase%20data/dir%231%3Fx%3D2");
  CHECK(nbase_studio_cli::path_to_file_uri("C:\\Users\\Demo User\\nbase", uri));
  CHECK(uri == "file:///C:/Users/Demo%20User/nbase");

  CHECK(!nbase_studio_cli::path_to_file_uri("", uri) && uri.empty());
  CHECK(!nbase_studio_cli::path_to_file_uri("relative/path", uri) && uri.empty());
  CHECK(!nbase_studio_cli::path_to_file_uri("C:relative", uri) && uri.empty());
  CHECK(!nbase_studio_cli::path_to_file_uri("/tmp/bad\nline", uri) && uri.empty());

  (void)nbase_studio_cli::remove_dir_recursive(dir);
}

static void test_compute_overview_rates() {
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  double cache_pct = -1.0;
  double slot_pct = -1.0;
  nbase_studio_cli::compute_overview_rates(st, cache_pct, slot_pct);
  CHECK(cache_pct == 0.0 && slot_pct == 0.0);

  st.cache_hits = 3ULL;
  st.cache_misses = 1ULL;
  st.active_vectors = 50ULL;
  st.total_slots = 200ULL;
  nbase_studio_cli::compute_overview_rates(st, cache_pct, slot_pct);
  CHECK(cache_pct > 74.9 && cache_pct < 75.1);
  CHECK(slot_pct > 24.9 && slot_pct < 25.1);

  /* Overflow clamping */
  st.active_vectors = 300ULL;
  st.total_slots = 200ULL;
  nbase_studio_cli::compute_overview_rates(st, cache_pct, slot_pct);
  CHECK(slot_pct == 100.0);

  st.hnsw_active_nodes = 1234ULL;
  st.hnsw_deleted_nodes = 7ULL;
  st.cache_capacity = 512U;
  const auto kv = nbase_studio_cli::format_overview_kv(st);
  CHECK(kv.hnsw_nodes == "1234");
  CHECK(kv.hnsw_deleted == "7");
  CHECK(kv.cache_capacity == "512");
}

static void test_status_tone_helpers() {
  CHECK(std::string(nbase_studio_cli::status_tone_from_code(NBASE_OK)) == "ok");
  CHECK(std::string(nbase_studio_cli::status_tone_from_code(NBASE_ERR_IO)) == "err");
  CHECK(std::string(nbase_studio_cli::status_tone_from_code(NBASE_ERR_INVALID_ARG)) == "err");
  CHECK(std::string(nbase_studio_cli::action_tone(true)) == "ok");
  CHECK(std::string(nbase_studio_cli::action_tone(false)) == "err");

  const nbase_studio_cli::EmptyStateCopy idle = nbase_studio_cli::search_empty_state_copy(false);
  const nbase_studio_cli::EmptyStateCopy miss = nbase_studio_cli::search_empty_state_copy(true);
  CHECK(idle.title != nullptr && std::string(idle.title).find("Ready to Search") != std::string::npos);
  CHECK(idle.description != nullptr && idle.description[0] != '\0');
  CHECK(miss.title != nullptr && std::string(miss.title).find("No Matching") != std::string::npos);
  CHECK(miss.description != nullptr && miss.description[0] != '\0');

  const nbase_studio_cli::EmptyStateCopy vempty = nbase_studio_cli::vectors_empty_state_copy(false);
  const nbase_studio_cli::EmptyStateCopy vmiss = nbase_studio_cli::vectors_empty_state_copy(true);
  CHECK(vempty.title != nullptr && std::string(vempty.title).find("No Vectors") != std::string::npos);
  CHECK(vempty.description != nullptr && vempty.description[0] != '\0');
  CHECK(vmiss.title != nullptr && std::string(vmiss.title).find("Not Found") != std::string::npos);
  CHECK(vmiss.description != nullptr && vmiss.description[0] != '\0');
}

static void test_select_option_tables() {
  size_t n_modes = 0U;
  const char *const *modes = nbase_studio_cli::search_mode_options(&n_modes);
  CHECK(n_modes == 3U && modes != nullptr);
  CHECK(std::string(nbase_studio_cli::option_label_at(modes, n_modes, 0)) == "BM25 Text");
  CHECK(std::string(nbase_studio_cli::option_label_at(modes, n_modes, 2)) == "Hybrid (RRF)");
  CHECK(std::string(nbase_studio_cli::option_label_at(modes, n_modes, 99, "fallback")) == "fallback");
  CHECK(std::string(nbase_studio_cli::option_label_at(modes, n_modes, -1, "neg")) == "neg");

  size_t n_rerank = 0U;
  const char *const *reranks = nbase_studio_cli::search_rerank_options(&n_rerank);
  CHECK(n_rerank == 2U && reranks != nullptr);
  CHECK(std::string(nbase_studio_cli::option_label_at(reranks, n_rerank, 1)) == "Diversity (MMR)");

  size_t n_metrics = 0U;
  const char *const *metrics = nbase_studio_cli::collection_metric_options(&n_metrics);
  CHECK(n_metrics == 7U && metrics != nullptr);
  CHECK(std::string(nbase_studio_cli::option_label_at(metrics, n_metrics, 0)) == "cosine");
  CHECK(std::string(nbase_studio_cli::option_label_at(metrics, n_metrics, 6)) == "hamming");
}

static void test_curl_quickstart() {
  const std::string pub = nbase_studio_cli::build_curl_quickstart("", "");
  CHECK(pub == "curl -sS \"http://127.0.0.1:1307/health\"");

  const std::string auth = nbase_studio_cli::build_curl_quickstart("http://127.0.0.1:9999", "tok_123");
  CHECK(auth == "curl -sS -H \"Authorization: Bearer tok_123\" \"http://127.0.0.1:9999/stats\"");

  const std::string esc = nbase_studio_cli::build_curl_quickstart("http://127.0.0.1:1307", "bad\"\n$tok");
  CHECK(esc.find('\n') == std::string::npos);
  CHECK(esc.find("\\\"\\$tok") != std::string::npos);
}

static void test_overview_alert_helpers() {
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  st.mmap_backed = 1;
  st.hnsw_enabled = 1;

  const auto empty_al = nbase_studio_cli::format_overview_alert(st, 0ULL);
  CHECK(empty_al.tone == "neutral");
  CHECK(empty_al.title == "Workspace Ready (Empty Collection)");

  st.active_vectors = 120ULL;
  st.total_slots = 140ULL;
  st.tombstones = 4ULL;
  st.text_docs = 40ULL;
  st.hnsw_active_nodes = 120ULL;
  st.hnsw_deleted_nodes = 2ULL;
  const auto ok_al = nbase_studio_cli::format_overview_alert(st, 0ULL);
  CHECK(ok_al.tone == "ok");
  CHECK(ok_al.title == "Engine Healthy");
  CHECK(ok_al.description.find("120 active vectors") != std::string::npos);

  const auto wal_al = nbase_studio_cli::format_overview_alert(st, 4096ULL);
  CHECK(wal_al.tone == "warn");
  CHECK(wal_al.title == "Uncheckpointed Table WAL Detected");

  st.total_slots = 100ULL;
  st.tombstones = 30ULL;
  const auto tomb_al = nbase_studio_cli::format_overview_alert(st, 0ULL);
  CHECK(tomb_al.tone == "err");
  CHECK(tomb_al.title == "Storage Compaction Recommended");

  st.tombstones = 2ULL;
  st.hnsw_active_nodes = 100ULL;
  st.hnsw_deleted_nodes = 30ULL;
  const auto hnsw_al = nbase_studio_cli::format_overview_alert(st, 0ULL);
  CHECK(hnsw_al.tone == "warn");
  CHECK(hnsw_al.title == "HNSW Graph Rebuild Advised");
}

static void test_studio_tab_meta() {
  size_t cnt = 0U;
  const char *const *labels = nbase_studio_cli::studio_tab_labels(&cnt);
  CHECK(cnt == 5U && nbase_studio_cli::studio_tab_count() == 5U && labels != nullptr);
  for (int i = 0; i < 5; i++) {
    const auto m = nbase_studio_cli::studio_tab_meta(i);
    CHECK(m.name != nullptr && m.name[0] != '\0');
    CHECK(m.label != nullptr && std::string(m.label) == labels[i]);
    CHECK(m.title != nullptr && m.title[0] != '\0');
    CHECK(m.subtitle != nullptr && m.subtitle[0] != '\0');
  }
  CHECK(std::string(nbase_studio_cli::studio_tab_meta(-1).name) == "overview");
  CHECK(std::string(nbase_studio_cli::studio_tab_meta(99).name) == "overview");
}

static void test_studio_button_variant() {
  using nbase_studio_cli::StudioButtonVariant;
  CHECK(nbase_studio_cli::classify_studio_button_variant(false, false) == StudioButtonVariant::SECONDARY);
  CHECK(nbase_studio_cli::classify_studio_button_variant(true, false) == StudioButtonVariant::PRIMARY);
  CHECK(nbase_studio_cli::classify_studio_button_variant(false, true) == StudioButtonVariant::DANGER);
  CHECK(nbase_studio_cli::classify_studio_button_variant(true, true) == StudioButtonVariant::DANGER);
  CHECK(std::string(nbase_studio_cli::studio_button_variant_name(StudioButtonVariant::SECONDARY)) == "secondary");
  CHECK(std::string(nbase_studio_cli::studio_button_variant_name(StudioButtonVariant::PRIMARY)) == "primary");
  CHECK(std::string(nbase_studio_cli::studio_button_variant_name(StudioButtonVariant::DANGER)) == "danger");
}

static void test_collections_table_helpers() {
  size_t col_cnt = 0U;
  const char *const *cols = nbase_studio_cli::collections_table_columns(&col_cnt);
  CHECK(col_cnt == 5U && cols != nullptr);
  CHECK(std::string(cols[0]) == "COLLECTION" && std::string(cols[4]) == "STATE");

  const auto vec_row = nbase_studio_cli::format_collection_table_cells(
      "default", false, 384U, "cosine", 42ULL, 2048ULL, false, true);
  CHECK(vec_row.name == "default" && vec_row.type_dim == "384d cosine");
  CHECK(vec_row.records == "42 vecs" && vec_row.state == "ACTIVE" && vec_row.active);
  CHECK(vec_row.storage == "2.0 KB");

  const auto tbl_row = nbase_studio_cli::format_collection_table_cells(
      "events", true, 0U, nullptr, 15ULL, 4096ULL, true, false);
  CHECK(tbl_row.name == "events" && tbl_row.type_dim == "table (dim: 0)");
  CHECK(tbl_row.records == "15 rows" && tbl_row.storage == "4.0 KB [+WAL]");
  CHECK(tbl_row.state == "ON-DISK" && !tbl_row.active);

  const auto empty_row = nbase_studio_cli::format_collection_table_cells(
      "", false, 0U, nullptr, 0ULL, 0ULL, false, false);
  CHECK(empty_row.name == "default" && empty_row.type_dim == "on-disk");
  CHECK(empty_row.records == "-" && empty_row.storage == "-");
}

static void test_studio_section_copy() {
  const auto sec = nbase_studio_cli::studio_section_copy();
  CHECK(sec.collections_create_divider != nullptr && sec.collections_create_divider[0] != '\0');
  CHECK(sec.mcp_setup_divider != nullptr && sec.mcp_setup_divider[0] != '\0');
  CHECK(sec.vectors_toolbar != nullptr && sec.vectors_toolbar[0] != '\0');
  CHECK(sec.search_toolbar != nullptr && sec.search_toolbar[0] != '\0');
}

static void test_format_search_result_list_item() {
  const auto full = nbase_studio_cli::format_search_result_list_item(
      42ULL, 0.912346f, "Hello vector", "src=doc.md");
  CHECK(full.title.find("#42") != std::string::npos);
  CHECK(full.title.find("Hello vector") != std::string::npos);
  CHECK(full.subtitle == "src=doc.md");
  CHECK(full.badge == "score: 0.91235");

  const auto min = nbase_studio_cli::format_search_result_list_item(
      7ULL, 0.0f, nullptr, nullptr);
  CHECK(min.title == "#7");
  CHECK(min.subtitle.find("(no metadata)") != std::string::npos);
  CHECK(min.badge == "score: 0.00000");
}

static void test_format_studio_pagination() {
  const auto empty_pg = nbase_studio_cli::format_studio_pagination(0ULL, 0ULL, 0ULL, 50ULL);
  CHECK(empty_pg.page == 1ULL && empty_pg.total_pages == 1ULL);
  CHECK(!empty_pg.can_prev && !empty_pg.can_next);
  CHECK(empty_pg.info == "Page 1 of 1  (0 vectors)");

  const auto p1 = nbase_studio_cli::format_studio_pagination(0ULL, 50ULL, 125ULL, 50ULL);
  CHECK(p1.page == 1ULL && p1.total_pages == 3ULL);
  CHECK(!p1.can_prev && p1.can_next);
  CHECK(p1.info == "Page 1 of 3  (1-50 of 125)");

  const auto p3 = nbase_studio_cli::format_studio_pagination(100ULL, 25ULL, 125ULL, 50ULL);
  CHECK(p3.page == 3ULL && p3.total_pages == 3ULL);
  CHECK(p3.can_prev && !p3.can_next);
  CHECK(p3.info == "Page 3 of 3  (101-125 of 125)");
}

static void test_confirm_copy_helpers() {
  const auto dc = nbase_studio_cli::confirm_delete_collection_copy("events");
  CHECK(dc.title == "Delete Collection");
  CHECK(dc.message == "Delete collection 'events' and all its files permanently?");
  CHECK(std::strcmp(dc.confirm_label, "Delete") == 0);

  const auto dc_empty = nbase_studio_cli::confirm_delete_collection_copy("");
  CHECK(dc_empty.message.find("'collection'") != std::string::npos);

  const auto dv = nbase_studio_cli::confirm_delete_vector_copy(42ULL);
  CHECK(dv.title == "Delete Vector");
  CHECK(dv.message == "Delete vector #42 permanently?");
  CHECK(std::strcmp(dv.confirm_label, "Delete") == 0);
}

static void test_format_vector_list_item() {
  const float vals[5] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f};
  const auto full = nbase_studio_cli::format_vector_list_item(
      99ULL, 5U, vals, "hello\nworld", "tag=docs");
  CHECK(full.title == "#99  \xE2\x80\x94  hello world");
  CHECK(full.subtitle == "tag=docs");
  CHECK(full.badge.find("[0.100, 0.200, 0.300, 0.400") != std::string::npos);
  CHECK(full.badge.find("\xE2\x80\xA6]") != std::string::npos);

  const float vals2[2] = {1.0f, -2.5f};
  const auto small = nbase_studio_cli::format_vector_list_item(
      7ULL, 2U, vals2, nullptr, nullptr);
  CHECK(small.title == "#7");
  CHECK(small.subtitle.find("(no metadata)") != std::string::npos);
  CHECK(small.badge == "[1.000, -2.500]");

  const auto empty = nbase_studio_cli::format_vector_list_item(1ULL, 0U, nullptr, "", "");
  CHECK(empty.badge.empty());
}

static void test_studio_search_input_helpers() {
  const auto sc = nbase_studio_cli::search_tab_input_copy();
  CHECK(std::strcmp(sc.placeholder, "Enter BM25, semantic, or hybrid query...") == 0);
  CHECK(std::strcmp(sc.button_label, "Run Search") == 0);

  const auto vc = nbase_studio_cli::vectors_lookup_input_copy();
  CHECK(std::strcmp(vc.placeholder, "Lookup by ID (uint64)...") == 0);
  CHECK(std::strcmp(vc.button_label, "Find") == 0);

  CHECK(nbase_studio_cli::format_search_results_status(3U, 0, false) ==
        "BM25 search returned 3 result(s). Double-click a card to inspect.");
  CHECK(nbase_studio_cli::format_search_results_status(2U, 2, true) ==
        "Hybrid search (MMR diversity) returned 2 result(s). Double-click a card to inspect.");
  CHECK(nbase_studio_cli::format_search_results_status(0U, 1, false) ==
        "No matching documents found (Vector).");
  CHECK(std::strcmp(nbase_studio_cli::search_result_tone(3U), "ok") == 0);
  CHECK(std::strcmp(nbase_studio_cli::search_result_tone(0U), "warn") == 0);
  CHECK(nbase_studio_cli::format_search_mmr_toggle_status(true) ==
        "MMR diversity rerank ON (lambda 0.50).");
  CHECK(nbase_studio_cli::format_search_mmr_toggle_status(false) ==
        "MMR diversity rerank OFF (standard relevance ranking).");
}

static void test_collection_filter_helpers() {
  using nbase_studio_cli::CollectionFilterMode;
  CHECK(nbase_studio_cli::collection_filter_index(CollectionFilterMode::ALL) == 0);
  CHECK(nbase_studio_cli::collection_filter_index(CollectionFilterMode::VECTOR) == 1);
  CHECK(nbase_studio_cli::collection_filter_index(CollectionFilterMode::TABLE) == 2);
  CHECK(nbase_studio_cli::parse_collection_filter_index(1) == CollectionFilterMode::VECTOR);
  CHECK(nbase_studio_cli::parse_collection_filter_index(2) == CollectionFilterMode::TABLE);
  CHECK(nbase_studio_cli::parse_collection_filter_index(99) == CollectionFilterMode::ALL);
  CHECK(std::strcmp(nbase_studio_cli::collection_filter_chip_label(0), "All") == 0);
  CHECK(std::strcmp(nbase_studio_cli::collection_filter_chip_label(1), "Vector") == 0);
  CHECK(std::strcmp(nbase_studio_cli::collection_filter_chip_label(2), "Table") == 0);
  CHECK(std::strcmp(nbase_studio_cli::collection_filter_chip_label(-1), "All") == 0);

  CHECK(nbase_studio_cli::collection_matches_filter(false, CollectionFilterMode::ALL));
  CHECK(nbase_studio_cli::collection_matches_filter(true, CollectionFilterMode::ALL));
  CHECK(nbase_studio_cli::collection_matches_filter(false, CollectionFilterMode::VECTOR));
  CHECK(!nbase_studio_cli::collection_matches_filter(true, CollectionFilterMode::VECTOR));
  CHECK(nbase_studio_cli::collection_matches_filter(true, CollectionFilterMode::TABLE));
  CHECK(!nbase_studio_cli::collection_matches_filter(false, CollectionFilterMode::TABLE));

  nbase_studio_cli::CollectionFilterCounts counts;
  nbase_studio_cli::tally_collection_filter_counts(false, &counts);
  nbase_studio_cli::tally_collection_filter_counts(false, &counts);
  nbase_studio_cli::tally_collection_filter_counts(true, &counts);
  CHECK(counts.all == 3U && counts.vector == 2U && counts.table == 1U);

  CHECK(nbase_studio_cli::format_collection_filter_status(1U, 3U, CollectionFilterMode::TABLE) ==
        "Showing 1 / 3 collections (Table).");
}

static void test_header_health_status() {
  using nbase_studio_cli::summarize_header_health_status;

  const auto init_st = summarize_header_health_status(false, nullptr, 0ULL);
  CHECK(init_st.label == "Connecting...");
  CHECK(std::strcmp(init_st.tone, "neutral") == 0);

  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  st.active_vectors = 12ULL;
  st.total_slots = 32ULL;
  st.tombstones = 1ULL;
  st.hnsw_enabled = 1;
  st.hnsw_active_nodes = 12ULL;
  st.hnsw_deleted_nodes = 0ULL;
  st.mmap_backed = 1;

  const auto ok_st = summarize_header_health_status(true, &st, 0ULL);
  CHECK(ok_st.label == "Engine Online");
  CHECK(std::strcmp(ok_st.tone, "ok") == 0);

  const auto wal_st = summarize_header_health_status(true, &st, 64ULL);
  CHECK(wal_st.label == "WAL Pending");
  CHECK(std::strcmp(wal_st.tone, "warn") == 0);

  nbase_stats_t hnsw_st = st;
  hnsw_st.hnsw_active_nodes = 20ULL;
  hnsw_st.hnsw_deleted_nodes = 6ULL;
  const auto reb_st = summarize_header_health_status(true, &hnsw_st, 0ULL);
  CHECK(reb_st.label == "Rebuild Advised");
  CHECK(std::strcmp(reb_st.tone, "warn") == 0);

  nbase_stats_t cmp_st = st;
  cmp_st.total_slots = 20ULL;
  cmp_st.tombstones = 6ULL;
  const auto err_st = summarize_header_health_status(true, &cmp_st, 0ULL);
  CHECK(err_st.label == "Compact Needed");
  CHECK(std::strcmp(err_st.tone, "err") == 0);
}

static void test_curl_accordion_copy() {
  using nbase_studio_cli::format_curl_accordion_copy;

  const auto a1 = format_curl_accordion_copy(true, false);
  CHECK(std::strcmp(a1.title, "cURL Quickstart") == 0);
  CHECK(std::strcmp(a1.gtk_title, "cURL Quickstart (HTTP /api/health)") == 0);
  CHECK(std::strcmp(a1.summary, "Open Access | Open") == 0);

  const auto a2 = format_curl_accordion_copy(false, true);
  CHECK(std::strcmp(a2.summary, "Bearer | Closed") == 0);
}

static void test_studio_breadcrumbs() {
  using nbase_studio_cli::format_studio_breadcrumbs;

  const auto b0 = format_studio_breadcrumbs(0);
  CHECK(std::strcmp(b0.root_label, "nbase Studio") == 0);
  CHECK(std::strcmp(b0.section_label, "Overview") == 0);
  CHECK(std::strcmp(b0.page_label, "Engine Overview & Administration") == 0);

  const auto b2 = format_studio_breadcrumbs(2);
  CHECK(std::strcmp(b2.section_label, "Vectors") == 0);
  CHECK(std::strcmp(b2.page_label, "Vector Records Browser") == 0);

  const auto b4 = format_studio_breadcrumbs(4);
  CHECK(std::strcmp(b4.section_label, "Configuration") == 0);
  CHECK(std::strcmp(b4.page_label, "Configuration & Token") == 0);

  const auto b_oob = format_studio_breadcrumbs(99);
  CHECK(std::strcmp(b_oob.section_label, "Overview") == 0);
}

static void test_update_stepper() {
  using nbase_studio_cli::format_update_stepper;

  const auto s0 = format_update_stepper("not_checked");
  CHECK(std::strcmp(s0.labels[0], "Check") == 0);
  CHECK(std::strcmp(s0.labels[1], "Verify SHA-256") == 0);
  CHECK(std::strcmp(s0.labels[2], "Install") == 0);
  CHECK(s0.states[0] == 0 && s0.states[1] == 0 && s0.states[2] == 0);

  const auto s_null = format_update_stepper(nullptr);
  CHECK(s_null.states[0] == 0 && s_null.states[1] == 0 && s_null.states[2] == 0);

  const auto s_chk = format_update_stepper("checking");
  CHECK(s_chk.states[0] == 1 && s_chk.states[1] == 0 && s_chk.states[2] == 0);

  const auto s_upd = format_update_stepper("update_available");
  CHECK(s_upd.states[0] == 2 && s_upd.states[1] == 1 && s_upd.states[2] == 0);

  const auto s_ok = format_update_stepper("up_to_date");
  CHECK(s_ok.states[0] == 2 && s_ok.states[1] == 2 && s_ok.states[2] == 2);

  const auto s_err = format_update_stepper("error");
  CHECK(s_err.states[0] == 1 && s_err.states[1] == 0 && s_err.states[2] == 0);
}

static void test_activity_spinner() {
  using nbase_studio_cli::format_activity_spinner;

  const auto init = format_activity_spinner(false, false, "not_checked");
  CHECK(init.active);
  CHECK(init.size_px == 16);
  CHECK(std::strcmp(init.label, "Loading engine telemetry...") == 0);

  const auto chk = format_activity_spinner(true, true, "checking");
  CHECK(chk.active);
  CHECK(chk.size_px == 14);
  CHECK(std::strcmp(chk.label, "Checking GitHub Releases...") == 0);

  const auto dl = format_activity_spinner(true, true, "update_available");
  CHECK(dl.active);
  CHECK(dl.size_px == 14);
  CHECK(std::strcmp(dl.label, "Downloading & verifying SHA-256...") == 0);

  const auto idle = format_activity_spinner(true, false, "up_to_date");
  CHECK(!idle.active);
  CHECK(std::strcmp(idle.label, "") == 0);
}

static void test_studio_shortcuts() {
  using nbase_studio_cli::StudioShortcutAction;
  using nbase_studio_cli::resolve_studio_shortcut;
  using nbase_studio_cli::shortcut_target_tab;

  const auto *hints = nbase_studio_cli::studio_shortcut_hints();
  CHECK(nbase_studio_cli::studio_shortcut_hint_count() == 4U);
  CHECK(hints != nullptr);
  CHECK(std::strcmp(hints[0].keys[0], "Ctrl") == 0 && std::strcmp(hints[0].keys[1], "1-5") == 0);
  CHECK(std::strcmp(hints[1].label, "Refresh") == 0);
  CHECK(std::strcmp(hints[2].label, "Search") == 0);
  CHECK(std::strcmp(hints[3].label, "Theme") == 0);

  CHECK(resolve_studio_shortcut(false, 'r', false) == StudioShortcutAction::NONE);
  CHECK(resolve_studio_shortcut(false, 0U, true) == StudioShortcutAction::REFRESH);
  CHECK(resolve_studio_shortcut(true, 'r', false) == StudioShortcutAction::REFRESH);
  CHECK(resolve_studio_shortcut(true, 'R', false) == StudioShortcutAction::REFRESH);
  CHECK(resolve_studio_shortcut(true, 'd', false) == StudioShortcutAction::TOGGLE_THEME);
  CHECK(resolve_studio_shortcut(true, 'F', false) == StudioShortcutAction::FOCUS_SEARCH);
  CHECK(resolve_studio_shortcut(true, '1', false) == StudioShortcutAction::TAB_OVERVIEW);
  CHECK(resolve_studio_shortcut(true, '5', false) == StudioShortcutAction::TAB_CONFIG);
  CHECK(resolve_studio_shortcut(true, 'z', false) == StudioShortcutAction::NONE);

  CHECK(shortcut_target_tab(StudioShortcutAction::TAB_OVERVIEW) == 0);
  CHECK(shortcut_target_tab(StudioShortcutAction::TAB_COLLECTIONS) == 1);
  CHECK(shortcut_target_tab(StudioShortcutAction::TAB_VECTORS) == 2);
  CHECK(shortcut_target_tab(StudioShortcutAction::TAB_SEARCH) == 3);
  CHECK(shortcut_target_tab(StudioShortcutAction::TAB_CONFIG) == 4);
  CHECK(shortcut_target_tab(StudioShortcutAction::FOCUS_SEARCH) == 3);
  CHECK(shortcut_target_tab(StudioShortcutAction::REFRESH) == -1);
}

static void test_format_copy_button_label() {
  using nbase_studio_cli::format_copy_button_label;

  CHECK(std::strcmp(format_copy_button_label("Copy cURL", false), "Copy cURL") == 0);
  CHECK(std::strcmp(format_copy_button_label("Copy cURL", true), "Copied!") == 0);
  CHECK(std::strcmp(format_copy_button_label("Copy", false), "Copy") == 0);
  CHECK(std::strcmp(format_copy_button_label(nullptr, false), "Copy") == 0);
  CHECK(std::strcmp(format_copy_button_label("", false), "Copy") == 0);
  CHECK(std::strcmp(format_copy_button_label(nullptr, true), "Copied!") == 0);
}

static void test_format_collection_filter_tag() {
  using nbase_studio_cli::CollectionFilterMode;
  using nbase_studio_cli::format_collection_filter_tag;

  const auto all_t = format_collection_filter_tag(CollectionFilterMode::ALL, 3U, 3U);
  CHECK(all_t.label == "All: 3/3" && std::strcmp(all_t.tone, "neutral") == 0);

  const auto vec_t = format_collection_filter_tag(CollectionFilterMode::VECTOR, 2U, 3U);
  CHECK(vec_t.label == "Vector: 2/3" && std::strcmp(vec_t.tone, "ok") == 0);

  const auto tbl_t = format_collection_filter_tag(CollectionFilterMode::TABLE, 1U, 3U);
  CHECK(tbl_t.label == "Table: 1/3" && std::strcmp(tbl_t.tone, "warn") == 0);
}

static void test_format_collection_avatar() {
  using nbase_studio_cli::format_collection_avatar;

  const auto def_active = format_collection_avatar("default", true);
  CHECK(def_active.label == "default" && def_active.initials == "D" &&
        std::strcmp(def_active.tone, "ok") == 0);

  const auto snake_idle = format_collection_avatar("docs_v2", false);
  CHECK(snake_idle.label == "docs_v2" && snake_idle.initials == "DV" &&
        std::strcmp(snake_idle.tone, "neutral") == 0);

  const auto dash_active = format_collection_avatar("my-index-prod", true);
  CHECK(dash_active.label == "my-index-prod" && dash_active.initials == "MI" &&
        std::strcmp(dash_active.tone, "ok") == 0);

  const auto empty_idle = format_collection_avatar("", false);
  CHECK(empty_idle.label == "?" && empty_idle.initials == "?" &&
        std::strcmp(empty_idle.tone, "neutral") == 0);
}

static void test_build_studio_timeline() {
  const auto items = nbase_studio_cli::build_studio_timeline(true, "docs", 42U, "up_to_date");
  CHECK(items.size() == 3U);
  CHECK(items[0].title == "HTTP Service" && std::strcmp(items[0].tone, "ok") == 0);
  CHECK(items[1].title == "Active Collection" && items[1].desc == "docs (42 vectors)" &&
        std::strcmp(items[1].tone, "ok") == 0);
  CHECK(items[2].title == "Updater" && std::strcmp(items[2].tone, "ok") == 0);

  const auto off = nbase_studio_cli::build_studio_timeline(false, "", 0U, "error");
  CHECK(off.size() == 3U);
  CHECK(std::strcmp(off[0].tone, "err") == 0);
  CHECK(off[1].desc == "default (0 vectors)" && std::strcmp(off[1].tone, "neutral") == 0);
  CHECK(std::strcmp(off[2].tone, "err") == 0);

  const auto avail = nbase_studio_cli::build_studio_timeline(true, "main", 5U, "update_available");
  CHECK(std::strcmp(avail[2].tone, "warn") == 0);
  const auto chk = nbase_studio_cli::build_studio_timeline(true, "main", 5U, "checking");
  CHECK(std::strcmp(chk[2].tone, "neutral") == 0);
}

static void test_format_token_callout() {
  const auto set_co = nbase_studio_cli::format_token_callout(true);
  CHECK(std::strcmp(set_co.tone, "ok") == 0);
  CHECK(set_co.title == "API Token Configured");
  CHECK(set_co.body.find("Authorization: Bearer") != std::string::npos);

  const auto unset_co = nbase_studio_cli::format_token_callout(false);
  CHECK(std::strcmp(unset_co.tone, "warn") == 0);
  CHECK(unset_co.title == "API Token Not Set");
  CHECK(unset_co.body.find("nbase.env") != std::string::npos);
}

static void test_collection_filter_segmented_labels() {
  size_t count = 0U;
  const char *const *labels = nbase_studio_cli::collection_filter_segmented_labels(&count);
  CHECK(labels != nullptr && count == 3U);
  CHECK(std::strcmp(labels[0], "All") == 0);
  CHECK(std::strcmp(labels[1], "Vector") == 0);
  CHECK(std::strcmp(labels[2], "Table") == 0);
  CHECK(nbase_studio_cli::collection_filter_segmented_labels(nullptr) == labels);
}

int main() {
  test_parse_valid_and_flags();
  test_parse_rejections();
  test_dir_inspection_and_json();
  test_create_collection_dir();
  test_maintain_table_collection_dir();
  test_preview_table_and_inspect_collection();
  test_export_collection_ndjson_ui();
  test_run_studio_search();
  test_dir_and_file_uri_helpers();
  test_compute_overview_rates();
  test_status_tone_helpers();
  test_select_option_tables();
  test_curl_quickstart();
  test_overview_alert_helpers();
  test_studio_tab_meta();
  test_studio_button_variant();
  test_collections_table_helpers();
  test_studio_section_copy();
  test_format_search_result_list_item();
  test_format_studio_pagination();
  test_confirm_copy_helpers();
  test_format_vector_list_item();
  test_studio_search_input_helpers();
  test_collection_filter_helpers();
  test_header_health_status();
  test_curl_accordion_copy();
  test_studio_breadcrumbs();
  test_update_stepper();
  test_activity_spinner();
  test_studio_shortcuts();
  test_format_copy_button_label();
  test_format_collection_filter_tag();
  test_format_collection_avatar();
  test_build_studio_timeline();
  test_format_token_callout();
  test_collection_filter_segmented_labels();
  std::printf("test_studio_cli: ALL PASSED\n");
  return 0;
}
