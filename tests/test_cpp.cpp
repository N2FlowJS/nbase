#include "nbase.hpp"

#include <arpa/inet.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <limits>
#include <netinet/in.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

int g_cpp_tests_run = 0;
int g_cpp_tests_failed = 0;

#define CPP_CHECK(cond)                                                     \
  do {                                                                      \
    if (!(cond)) {                                                          \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
      return false;                                                         \
    }                                                                       \
  } while (0)

#define CPP_CHECK_THROWS_STATUS(expr, expected_status)                       \
  do {                                                                       \
    bool caught = false;                                                   \
    try {                                                                    \
      (void)(expr);                                                          \
    } catch (const nbase::Error &e) {                                        \
      caught = (e.status() == (expected_status));                            \
      if (!caught) {                                                         \
        std::fprintf(stderr,                                                 \
                     "FAIL %s:%d: expected status %d, got %d (%s)\n",        \
                     __FILE__,                                               \
                     __LINE__,                                               \
                     static_cast<int>(expected_status),                      \
                     static_cast<int>(e.status()),                           \
                     e.what());                                              \
        return false;                                                        \
      }                                                                      \
    }                                                                        \
    if (!caught) {                                                           \
      std::fprintf(stderr,                                                   \
                   "FAIL %s:%d: expected nbase::Error(%d), nothing thrown\n",\
                   __FILE__,                                                 \
                   __LINE__,                                                 \
                   static_cast<int>(expected_status));                       \
      return false;                                                          \
    }                                                                        \
  } while (0)

void rm_rf(const std::string &path) {
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0) {
    return;
  }
  if (!S_ISDIR(st.st_mode)) {
    unlink(path.c_str());
    return;
  }
  DIR *dir = opendir(path.c_str());
  if (!dir) {
    return;
  }
  struct dirent *ent = nullptr;
  while ((ent = readdir(dir)) != nullptr) {
    if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    rm_rf(path + "/" + ent->d_name);
  }
  closedir(dir);
  rmdir(path.c_str());
}

class TempDir {
 public:
  TempDir() {
    char tmpl[] = "/tmp/libnbase-cpp-test-XXXXXX";
    char *res = mkdtemp(tmpl);
    if (res != nullptr) {
      path_ = res;
    }
  }
  TempDir(const TempDir &) = delete;
  TempDir &operator=(const TempDir &) = delete;
  ~TempDir() {
    if (!path_.empty()) {
      rm_rf(path_);
    }
  }
  const std::string &path() const noexcept { return path_; }
  bool valid() const noexcept { return !path_.empty(); }

 private:
  std::string path_;
};

nbase_meta_field_t make_str_field(const char *key, const char *val) {
  nbase_meta_field_t f{};
  f.key = key;
  f.value.type = NBASE_META_STRING;
  f.value.as.str = val;
  return f;
}

nbase_meta_field_t make_i64_field(const char *key, int64_t val) {
  nbase_meta_field_t f{};
  f.key = key;
  f.value.type = NBASE_META_INT64;
  f.value.as.i64 = val;
  return f;
}

nbase_meta_field_t make_f64_field(const char *key, double val) {
  nbase_meta_field_t f{};
  f.key = key;
  f.value.type = NBASE_META_DOUBLE;
  f.value.as.f64 = val;
  return f;
}

nbase_meta_field_t make_bool_field(const char *key, bool val) {
  nbase_meta_field_t f{};
  f.key = key;
  f.value.type = NBASE_META_BOOL;
  f.value.as.b = val;
  return f;
}

bool count_meta_cb(const char *key, const nbase_meta_value_t *val, void *ctx) {
  if (key == nullptr || val == nullptr || ctx == nullptr) {
    return false;
  }
  auto *cnt = static_cast<uint32_t *>(ctx);
  ++(*cnt);
  return true;
}

bool stop_after_one_cb(const char *key, const nbase_meta_value_t *val, void *ctx) {
  (void)key;
  (void)val;
  auto *cnt = static_cast<uint32_t *>(ctx);
  ++(*cnt);
  return false;
}

nbase_meta_cond_t make_str_cond(const char *key, nbase_meta_op_t op, const char *val) {
  nbase_meta_cond_t c{};
  c.key = key;
  c.op = op;
  c.value.type = NBASE_META_STRING;
  c.value.as.str = val;
  return c;
}

bool filter_even_ids(uint64_t id, void * /*ctx*/) {
  return (id % 2ULL) == 0ULL;
}

std::vector<float> make_unit_vecs(uint32_t count, uint32_t dim) {
  std::vector<float> out(static_cast<size_t>(count) * dim, 0.0f);
  for (uint32_t i = 0U; i < count; ++i) {
    for (uint32_t d = 0U; d < dim; ++d) {
      float angle = 0.17f * static_cast<float>(i + 1U) + 0.31f * static_cast<float>(d + 1U);
      out[static_cast<size_t>(i) * dim + d] = std::sin(angle) + 0.1f * static_cast<float>((i + d) % 5U);
    }
  }
  return out;
}

bool test_error_and_distance_batch() {
  CPP_CHECK(nbase::version() != nullptr && std::strcmp(nbase::version(), nbase_version()) == 0);
  CPP_CHECK(nbase::simd_backend() != nullptr &&
            std::strcmp(nbase::simd_backend(), nbase_simd_backend()) == 0);

  nbase::Error err(NBASE_ERR_NOT_FOUND);
  CPP_CHECK(err.status() == NBASE_ERR_NOT_FOUND);
  CPP_CHECK(err.what() != nullptr);
  CPP_CHECK(std::string(err.what()).size() > 0U);

  std::vector<float> q = {1.0f, 0.0f, 0.0f, 0.0f};
  std::vector<float> b = {0.0f, 1.0f, 0.0f, 0.0f};
  CPP_CHECK(std::fabs(nbase::distance(NBASE_METRIC_SQUARED_EUCLIDEAN, q, b) - 2.0f) < 1e-5f);
  CPP_CHECK(std::fabs(nbase::distance(NBASE_METRIC_EUCLIDEAN, q.data(), b.data(), 4U) -
                      std::sqrt(2.0f)) < 1e-5f);
  CPP_CHECK(std::fabs(nbase::distance_scalar(NBASE_METRIC_MANHATTAN, q, b) - 2.0f) < 1e-5f);
  CPP_CHECK(std::fabs(nbase::distance_scalar(NBASE_METRIC_MANHATTAN, q.data(), b.data(), 4U) -
                      2.0f) < 1e-5f);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance(NBASE_METRIC_EUCLIDEAN, std::vector<float>{}, b), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance(NBASE_METRIC_EUCLIDEAN, q, std::vector<float>{1.0f, 2.0f}),
      NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance_scalar(NBASE_METRIC_EUCLIDEAN, std::vector<float>{}, b),
      NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance_scalar(NBASE_METRIC_EUCLIDEAN, q, std::vector<float>{1.0f}),
      NBASE_ERR_DIM_MISMATCH);

  std::vector<float> vecs = {
      1.0f, 0.0f, 0.0f, 0.0f,
      0.0f, 1.0f, 0.0f, 0.0f,
      1.0f, 1.0f, 0.0f, 0.0f,
  };
  std::vector<float> dists = nbase::distance_batch(NBASE_METRIC_SQUARED_EUCLIDEAN, q, vecs);
  CPP_CHECK(dists.size() == 3U);
  CPP_CHECK(std::fabs(dists[0] - 0.0f) < 1e-5f);
  CPP_CHECK(std::fabs(dists[1] - 2.0f) < 1e-5f);
  CPP_CHECK(std::fabs(dists[2] - 1.0f) < 1e-5f);

  std::vector<float> empty_vecs;
  std::vector<float> empty_dists = nbase::distance_batch(NBASE_METRIC_COSINE, q, empty_vecs);
  CPP_CHECK(empty_dists.empty());

  CPP_CHECK_THROWS_STATUS(
      nbase::distance_batch(NBASE_METRIC_EUCLIDEAN, std::vector<float>{}, vecs),
      NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance_batch(NBASE_METRIC_EUCLIDEAN, q, std::vector<float>{1.0f, 2.0f}),
      NBASE_ERR_DIM_MISMATCH);

  /* hybrid_rrf */
  std::vector<nbase_result_t> vec_res = {{10ULL, 0.1f}, {20ULL, 0.5f}};
  std::vector<nbase_scored_id_t> txt_res = {{20ULL, 3.5f}, {30ULL, 2.0f}};
  std::vector<nbase_scored_id_t> fused = nbase::hybrid_rrf(vec_res, txt_res, 3U, 0.5f, 60.0f);
  CPP_CHECK(fused.size() == 3U && fused[0].id == 20ULL);
  CPP_CHECK(nbase::hybrid_rrf({}, {}, 5U).empty());
  CPP_CHECK_THROWS_STATUS(nbase::hybrid_rrf(vec_res, txt_res, 3U, -0.1f, 60.0f),
                          NBASE_ERR_INVALID_ARG);

  /* kmeans_train */
  std::vector<float> km_vecs = {
      0.0f, 0.0f,
      0.1f, 0.0f,
      10.0f, 10.0f,
      10.1f, 10.0f,
  };
  nbase::KMeansResult km = nbase::kmeans_train(km_vecs, 2U, 2U, 15U, 42ULL);
  CPP_CHECK(km.centroids.size() == 4U && km.assignments.size() == 4U);
  CPP_CHECK(km.assignments[0] == km.assignments[1]);
  CPP_CHECK(km.assignments[2] == km.assignments[3]);
  CPP_CHECK(km.assignments[0] != km.assignments[2]);
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train({}, 2U, 1U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train(km_vecs, 3U, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train(km_vecs, 2U, 10U), NBASE_ERR_INVALID_ARG);
  return true;
}

bool test_database_raii_crud_search_meta_text_and_wal() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());

  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_SQUARED_EUCLIDEAN;
  cfg.cache_capacity = 32U;

  nbase::Database db = nbase::Database::create(cfg);
  CPP_CHECK(db.raw() != nullptr);

  /* Move constructor & move assignment */
  nbase::Database moved_db(std::move(db));
  CPP_CHECK(db.raw() == nullptr);
  CPP_CHECK(moved_db.raw() != nullptr);

  nbase::Database assigned_db = nbase::Database::create(4U);
  assigned_db = std::move(moved_db);
  CPP_CHECK(moved_db.raw() == nullptr);
  CPP_CHECK(assigned_db.raw() != nullptr);

  const std::string wal_dir = tmp.path() + "/wal_db";
  assigned_db.wal_enable(wal_dir);

  /* Single and batch add/upsert with _ex counts */
  assigned_db.add(1ULL, std::vector<float>{1.0f, 0.0f, 0.0f, 0.0f});
  const float v2[4] = {0.0f, 1.0f, 0.0f, 0.0f};
  assigned_db.add(2ULL, v2, 4U);

  uint32_t out_added = 0U;
  assigned_db.add_batch_ex(
      {3ULL, 4ULL, 5ULL},
      {
          0.9f, 0.1f, 0.0f, 0.0f,
          0.8f, 0.2f, 0.0f, 0.0f,
          0.0f, 0.0f, 1.0f, 0.0f,
      },
      4U,
      2U,
      &out_added);
  CPP_CHECK(out_added == 3U);

  assigned_db.upsert(5ULL, std::vector<float>{0.0f, 0.0f, 0.9f, 0.1f});
  uint32_t out_applied = 0U;
  assigned_db.upsert_batch_ex(
      {5ULL, 6ULL},
      {
          0.0f, 0.0f, 1.0f, 0.0f,
          0.7f, 0.3f, 0.0f, 0.0f,
      },
      4U,
      2U,
      &out_applied);
  CPP_CHECK(out_applied == 2U);

  CPP_CHECK(assigned_db.contains(1ULL));
  CPP_CHECK(!assigned_db.contains(999ULL));
  uint32_t exist_cnt = 0U;
  std::vector<bool> found_flags =
      assigned_db.contains_batch({1ULL, 999ULL, 6ULL, 0ULL}, &exist_cnt);
  CPP_CHECK(exist_cnt == 2U);
  CPP_CHECK(found_flags == (std::vector<bool>{true, false, true, false}));
  CPP_CHECK(assigned_db.contains_batch({}, &exist_cnt).empty());
  CPP_CHECK(exist_cnt == 0U);

  std::vector<float> got1 = assigned_db.get(1ULL, 4U);
  CPP_CHECK(got1.size() == 4U && std::fabs(got1[0] - 1.0f) < 1e-6f);

  std::vector<float> batch_vecs;
  std::vector<bool> batch_found;
  assigned_db.get_batch({1ULL, 42ULL, 6ULL}, 4U, batch_vecs, batch_found);
  CPP_CHECK(batch_found == (std::vector<bool>{true, false, true}));
  CPP_CHECK(batch_vecs.size() == 12U);

  uint64_t total_ids = 0ULL;
  std::vector<uint64_t> ids = assigned_db.list_ids(0ULL, 10U, &total_ids);
  CPP_CHECK(total_ids == 6ULL && ids.size() == 6U);
  CPP_CHECK(assigned_db.count() == 6ULL);

  /* Metadata: set/update/query with prefix/suffix and pagination */
  nbase_meta_field_t m1[2] = {
      make_str_field("tag", "alpha-prod"),
      make_i64_field("score", 90),
  };
  assigned_db.set_meta(1ULL, m1, 2U);

  nbase_meta_field_t m3 = make_str_field("tag", "alpha-stage");
  nbase_meta_field_t m4 = make_str_field("tag", "beta-prod");
  nbase_meta_field_t m6 = make_str_field("tag", "alpha-dev");
  nbase_meta_field_t m3_score = make_i64_field("score", 50);
  nbase_meta_field_t m4_score = make_i64_field("score", 80);
  nbase_meta_field_t m6_score = make_i64_field("score", 70);
  assigned_db.set_meta_batch({
      {3ULL, &m3, 1U},
      {4ULL, &m4, 1U},
      {6ULL, &m6, 1U},
  });
  assigned_db.update_meta(1ULL, &m1[1], 1U);
  assigned_db.update_meta_batch({
      {3ULL, &m3_score, 1U},
      {4ULL, &m4_score, 1U},
      {6ULL, &m6_score, 1U},
  });

  nbase_meta_cond_t prefix_cond = make_str_cond("tag", NBASE_OP_PREFIX, "alpha-");
  nbase_meta_filter_t prefix_filter = {&prefix_cond, 1U};
  uint64_t meta_total = 0ULL;
  std::vector<uint64_t> page1 = assigned_db.query_meta(&prefix_filter, 0ULL, 2U, &meta_total);
  CPP_CHECK(meta_total == 3ULL && page1.size() == 2U);
  std::vector<uint64_t> page2 = assigned_db.query_meta(&prefix_filter, 2ULL, 2U, &meta_total);
  CPP_CHECK(meta_total == 3ULL && page2.size() == 1U);
  CPP_CHECK(assigned_db.query_meta(&prefix_filter, 10U).size() == 3U);

  nbase_meta_cond_t suffix_cond = make_str_cond("tag", NBASE_OP_SUFFIX, "-prod");
  nbase_meta_filter_t suffix_filter = {&suffix_cond, 1U};
  CPP_CHECK(assigned_db.count(&suffix_filter) == 2ULL);

  /* get_meta, foreach_meta, get_all_meta (including long string > 256 bytes) */
  std::string long_note(400U, 'x');
  nbase_meta_field_t extra_meta[3] = {
      make_f64_field("weight", 2.25),
      make_bool_field("active", true),
      make_str_field("note", long_note.c_str()),
  };
  assigned_db.update_meta(1ULL, extra_meta, 3U);
  nbase::MetaValue mv_str = assigned_db.get_meta(1ULL, "tag");
  CPP_CHECK(mv_str.type == NBASE_META_STRING && mv_str.str == "alpha-prod");
  nbase::MetaValue mv_long = assigned_db.get_meta(1ULL, "note");
  CPP_CHECK(mv_long.type == NBASE_META_STRING && mv_long.str == long_note);
  nbase::MetaValue mv_i64 = assigned_db.get_meta(1ULL, "score");
  CPP_CHECK(mv_i64.type == NBASE_META_INT64 && mv_i64.i64 == 90);
  nbase::MetaValue mv_f64 = assigned_db.get_meta(1ULL, "weight");
  CPP_CHECK(mv_f64.type == NBASE_META_DOUBLE && std::fabs(mv_f64.f64 - 2.25) < 1e-9);
  nbase::MetaValue mv_bool = assigned_db.get_meta(1ULL, "active");
  CPP_CHECK(mv_bool.type == NBASE_META_BOOL && mv_bool.b);
  CPP_CHECK_THROWS_STATUS(assigned_db.get_meta(1ULL, "missing_key"), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.get_meta(1ULL, ""), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.get_meta(999ULL, "tag"), NBASE_ERR_NOT_FOUND);

  uint32_t meta_iter_cnt = 0U;
  assigned_db.foreach_meta(1ULL, count_meta_cb, &meta_iter_cnt);
  CPP_CHECK(meta_iter_cnt == 5U);
  uint32_t early_cnt = 0U;
  assigned_db.foreach_meta(1ULL, stop_after_one_cb, &early_cnt);
  CPP_CHECK(early_cnt == 1U);
  std::vector<nbase::MetaEntry> all_meta = assigned_db.get_all_meta(1ULL);
  CPP_CHECK(all_meta.size() == 5U);
  CPP_CHECK(assigned_db.get_all_meta(2ULL).empty());
  CPP_CHECK_THROWS_STATUS(assigned_db.get_all_meta(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.foreach_meta(999ULL, count_meta_cb, &meta_iter_cnt),
                          NBASE_ERR_NOT_FOUND);
  CPP_CHECK(assigned_db.query_meta(nullptr, 0U).empty());

  /* Text + BM25 + Hybrid */
  assigned_db.set_text(1ULL, "alpha neural search engine");
  assigned_db.set_text_batch({3ULL, 4ULL, 6ULL}, {
      "alpha vector database index",
      "beta graph analytics",
      "alpha hybrid fulltext search",
  });
  CPP_CHECK(assigned_db.get_text(1ULL) == "alpha neural search engine");
  std::vector<std::string> got_texts;
  std::vector<bool> got_text_found;
  assigned_db.get_text_batch({1ULL, 999ULL, 6ULL}, got_texts, got_text_found);
  CPP_CHECK(got_text_found == (std::vector<bool>{true, false, true}));
  CPP_CHECK(got_texts[2] == "alpha hybrid fulltext search");

  /* Vector search, radius, batch, find_similar, find_similar_radius[_batch] */
  std::vector<nbase_result_t> hits = assigned_db.search({1.0f, 0.0f, 0.0f, 0.0f}, 3U);
  CPP_CHECK(!hits.empty() && hits[0].id == 1ULL);

  std::vector<nbase_result_t> rad_hits =
      assigned_db.search_radius({1.0f, 0.0f, 0.0f, 0.0f}, 0.2f, 10U);
  CPP_CHECK(rad_hits.size() >= 3U);

  std::vector<std::vector<nbase_result_t>> rad_batch = assigned_db.search_radius_batch(
      {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}, 2U, 4U, 0.2f, 5U);
  CPP_CHECK(rad_batch.size() == 2U && !rad_batch[0].empty() && !rad_batch[1].empty());

  std::vector<std::vector<nbase_result_t>> s_batch = assigned_db.search_batch(
      {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}, 2U, 4U, 2U);
  CPP_CHECK(s_batch.size() == 2U && s_batch[0][0].id == 1ULL && s_batch[1][0].id == 5ULL);

  std::vector<nbase_result_t> sim = assigned_db.find_similar(1ULL, 3U);
  CPP_CHECK(sim.size() == 3U && sim[0].id != 1ULL);

  std::vector<nbase_result_t> sim_rad = assigned_db.find_similar_radius(1ULL, 0.2f, 10U);
  CPP_CHECK(!sim_rad.empty());
  for (const auto &r : sim_rad) {
    CPP_CHECK(r.id != 1ULL && r.distance <= 0.2001f);
  }

  std::vector<std::vector<nbase_result_t>> sim_batch =
      assigned_db.find_similar_batch({1ULL, 5ULL}, 2U);
  CPP_CHECK(sim_batch.size() == 2U && sim_batch[0].size() == 2U);

  std::vector<std::vector<nbase_result_t>> sim_rad_batch =
      assigned_db.find_similar_radius_batch({1ULL, 6ULL}, 0.25f, 5U);
  CPP_CHECK(sim_rad_batch.size() == 2U && !sim_rad_batch[0].empty());

  std::vector<nbase_scored_id_t> thits = assigned_db.search_text("alpha", 5U, &prefix_filter);
  CPP_CHECK(thits.size() == 3U);
  std::vector<std::vector<nbase_scored_id_t>> tbatch =
      assigned_db.search_text_batch({"alpha", "beta"}, 3U, 2U);
  CPP_CHECK(tbatch.size() == 2U && !tbatch[0].empty() && !tbatch[1].empty());

  std::vector<nbase_scored_id_t> hhits =
      assigned_db.search_hybrid({1.0f, 0.0f, 0.0f, 0.0f}, "alpha", 3U);
  CPP_CHECK(!hhits.empty());
  std::vector<std::vector<nbase_scored_id_t>> hbatch = assigned_db.search_hybrid_batch(
      {1.0f, 0.0f, 0.0f, 0.0f, 0.7f, 0.3f, 0.0f, 0.0f}, 4U, {"alpha", "search"}, 2U, 3U);
  CPP_CHECK(hbatch.size() == 2U && !hbatch[0].empty());

  /* Reranking & Graph analytics */
  std::vector<nbase_result_t> mmr = assigned_db.rerank_mmr(hits, 2U, 0.5f);
  CPP_CHECK(mmr.size() == 2U);
  std::vector<nbase_rerank_weight_t> rw = {{"score", 0.01f}};
  std::vector<nbase_result_t> weighted = assigned_db.rerank_weighted(hits, rw, 2U);
  CPP_CHECK(weighted.size() == 2U);
  std::vector<nbase_edge_t> edges = assigned_db.extract_relationships(2U, 10.0f);
  CPP_CHECK(!edges.empty());
  uint32_t comm_count = 0U;
  std::vector<uint32_t> labels =
      nbase::Database::extract_communities(ids, edges, &comm_count);
  CPP_CHECK(labels.size() == ids.size() && comm_count >= 1U);

  /* k == 0 / max_results == 0, NBASE_ERR_NOT_FOUND, dim mismatch & non-finite guards */
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float qinf = std::numeric_limits<float>::infinity();
  const std::vector<float> q1 = {1.0f, 0.0f, 0.0f, 0.0f};
  const std::vector<float> q2 = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
  const std::vector<float> q_nan = {qnan, 0.0f, 0.0f, 0.0f};
  const std::vector<float> q_inf = {0.0f, qinf, 0.0f, 0.0f};
  CPP_CHECK(assigned_db.search(q1, 0U).empty());
  auto db_zb = assigned_db.search_batch(q2, 2U, 4U, 0U);
  CPP_CHECK(db_zb.size() == 2U && db_zb[0].empty() && db_zb[1].empty());
  CPP_CHECK(assigned_db.search_radius(q1, 0.5f, 0U).empty());
  auto db_zrb = assigned_db.search_radius_batch(q2, 2U, 4U, 0.5f, 0U);
  CPP_CHECK(db_zrb.size() == 2U && db_zrb[0].empty() && db_zrb[1].empty());
  CPP_CHECK(assigned_db.find_similar(1ULL, 0U).empty());
  auto db_zfsb = assigned_db.find_similar_batch({1ULL, 5ULL}, 0U);
  CPP_CHECK(db_zfsb.size() == 2U && db_zfsb[0].empty() && db_zfsb[1].empty());
  CPP_CHECK(assigned_db.find_similar_radius(1ULL, 0.5f, 0U).empty());
  auto db_zfsrb = assigned_db.find_similar_radius_batch({1ULL, 6ULL}, 0.5f, 0U);
  CPP_CHECK(db_zfsrb.size() == 2U && db_zfsrb[0].empty() && db_zfsrb[1].empty());
  CPP_CHECK(assigned_db.search_text("alpha", 0U).empty());
  auto db_ztb = assigned_db.search_text_batch({"alpha", "beta"}, 0U);
  CPP_CHECK(db_ztb.size() == 2U && db_ztb[0].empty() && db_ztb[1].empty());
  CPP_CHECK(assigned_db.search_hybrid(q1, "alpha", 0U).empty());
  auto db_zhb = assigned_db.search_hybrid_batch(q2, 4U, {"alpha", "search"}, 2U, 0U);
  CPP_CHECK(db_zhb.size() == 2U && db_zhb[0].empty() && db_zhb[1].empty());
  CPP_CHECK(assigned_db.rerank_mmr(hits, 0U, 0.5f).empty());
  CPP_CHECK(assigned_db.rerank_weighted(hits, rw, 0U).empty());
  CPP_CHECK(assigned_db.rerank_mmr({}, 2U, 0.5f).empty());
  CPP_CHECK(assigned_db.rerank_weighted({}, rw, 2U).empty());
  CPP_CHECK(assigned_db.rerank_weighted(hits, {}, 2U).size() == 2U);

  nbase_meta_cond_t rel_cond = make_str_cond("tag", NBASE_OP_EQ, "beta-prod");
  nbase_meta_filter_t rel_flt = {&rel_cond, 1U};
  CPP_CHECK(assigned_db.extract_relationships(2U, 10.0f, &rel_flt).empty());
  CPP_CHECK(assigned_db.extract_relationships(2U, -1.0f).empty());
  CPP_CHECK(nbase::Database::extract_communities({}, {}, &comm_count).empty() &&
            comm_count == 0U);
  uint32_t iso_count = 0U;
  std::vector<uint32_t> iso_labels =
      nbase::Database::extract_communities({1ULL, 2ULL, 3ULL}, {}, &iso_count);
  CPP_CHECK(iso_labels.size() == 3U && iso_count == 3U);
  CPP_CHECK(nbase::Database::extract_communities({1ULL, 2ULL}, {}).size() == 2U);

  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_mmr(hits, 2U, -0.1f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_mmr(hits, 2U, 1.5f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_mmr(hits, 2U, qnan), NBASE_ERR_INVALID_ARG);
  std::vector<nbase_result_t> bad_cand = {{1ULL, qinf}};
  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_mmr(bad_cand, 1U, 0.5f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_weighted(bad_cand, rw, 1U), NBASE_ERR_INVALID_ARG);
  std::vector<nbase_rerank_weight_t> bad_rw = {{"", 1.0f}};
  CPP_CHECK_THROWS_STATUS(assigned_db.rerank_weighted(hits, bad_rw, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.extract_relationships(0U, 10.0f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.extract_relationships(2U, qnan), NBASE_ERR_INVALID_ARG);

  CPP_CHECK_THROWS_STATUS(assigned_db.get(999ULL, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.remove(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.get_text(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.find_similar(999ULL, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.find_similar(999ULL, 0U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.find_similar_radius(999ULL, 0.5f, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.find_similar_batch({1ULL, 999ULL}, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(
      assigned_db.find_similar_radius_batch({1ULL, 999ULL}, 0.5f, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(assigned_db.search({1.0f, 0.0f}, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(assigned_db.add(998ULL, {1.0f, 0.0f}), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(assigned_db.add(998ULL, q_nan), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(assigned_db.upsert(998ULL, q_inf), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(assigned_db.search(q_nan, 2U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(assigned_db.search_radius(q1, qnan, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      assigned_db.search_radius_batch(q2, 2U, 4U, qinf, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(assigned_db.find_similar_radius(1ULL, qnan, 2U), NBASE_ERR_INVALID_ARG);

  /* Cache, maintenance, deletions, WAL checkpoint, reopen & mmap */
  assigned_db.cache_configure(16U);
  (void)assigned_db.search({1.0f, 0.0f, 0.0f, 0.0f}, 2U);
  (void)assigned_db.search({1.0f, 0.0f, 0.0f, 0.0f}, 2U);
  nbase_stats_t st = assigned_db.stats();
  CPP_CHECK(st.active_vectors == 6ULL && st.cache_hits >= 1ULL);
  assigned_db.cache_clear();

  assigned_db.delete_text(4ULL);
  CPP_CHECK(assigned_db.delete_text_batch({3ULL}) == 1U);
  assigned_db.delete_meta(6ULL);
  CPP_CHECK(assigned_db.delete_meta_batch({3ULL}) == 1U);
  assigned_db.remove(2ULL);
  CPP_CHECK(assigned_db.delete_batch({5ULL}) == 1U);
  nbase_meta_cond_t beta_cond = make_str_cond("tag", NBASE_OP_EQ, "beta-prod");
  nbase_meta_filter_t beta_filter = {&beta_cond, 1U};
  CPP_CHECK(assigned_db.delete_by_filter(beta_filter) == 1U);

  assigned_db.compact();
  CPP_CHECK(assigned_db.hnsw_ef_construction() == 200U);
  assigned_db.rebuild_hnsw_mt(2U);
  CPP_CHECK(assigned_db.hnsw_ef_construction() == 200U);
  assigned_db.rebuild_hnsw_ex(2U, 120U);
  CPP_CHECK(assigned_db.hnsw_ef_construction() == 120U);
  assigned_db.wal_checkpoint();

  const std::string saved_dir = tmp.path() + "/saved_db";
  assigned_db.save(saved_dir);
  assigned_db.reset();

  nbase::Database reopened = nbase::Database::open(saved_dir);
  CPP_CHECK(reopened.count() == 3ULL);
  nbase::Database mmap_db = nbase::Database::open_mmap(saved_dir);
  CPP_CHECK(mmap_db.stats().mmap_backed);
  nbase::Database wal_reopened = nbase::Database::open_wal(wal_dir);
  CPP_CHECK(wal_reopened.count() == 3ULL);

  const std::string wal_file = wal_dir + "/wal.nbw";
  struct stat wal_st;
  CPP_CHECK(::stat(wal_file.c_str(), &wal_st) == 0 && wal_st.st_size == 64);

  /* Mutate via upsert_batch, metadata/text batches, and delete_by_filter without checkpoint. */
  wal_reopened.upsert_batch(
      {1ULL, 10ULL, 11ULL},
      {
          0.9f, 0.1f, 0.0f, 0.0f,
          0.0f, 1.0f, 0.0f, 0.0f,
          0.0f, 0.0f, 1.0f, 0.0f,
      },
      4U);
  nbase_meta_field_t wmeta10 = make_str_field("tier", "purge");
  nbase_meta_field_t wmeta11 = make_str_field("tier", "keep");
  wal_reopened.set_meta_batch({
      {10ULL, &wmeta10, 1U},
      {11ULL, &wmeta11, 1U},
  });
  wal_reopened.set_text_batch({10ULL, 11ULL}, {"wal temp doc", "wal durable replay doc"});
  nbase_meta_cond_t purge_cond = make_str_cond("tier", NBASE_OP_EQ, "purge");
  nbase_meta_filter_t purge_filter = {&purge_cond, 1U};
  CPP_CHECK(wal_reopened.delete_by_filter(purge_filter) == 1U);
  CPP_CHECK(::stat(wal_file.c_str(), &wal_st) == 0 && wal_st.st_size > 64);
  wal_reopened.reset();

  /* Reopen with open_wal before checkpoint -> replay restores mutations cleanly. */
  nbase::Database wal_replayed = nbase::Database::open_wal(wal_dir);
  CPP_CHECK(wal_replayed.count() == 4ULL);
  CPP_CHECK(!wal_replayed.contains(10ULL) && wal_replayed.contains(11ULL));
  std::vector<float> v1_replayed = wal_replayed.get(1ULL, 4U);
  CPP_CHECK(v1_replayed.size() == 4U && std::fabs(v1_replayed[0] - 0.9f) < 1e-6f);
  CPP_CHECK(wal_replayed.get_meta(1ULL, "tag").str == "alpha-prod");
  CPP_CHECK(wal_replayed.get_meta(11ULL, "tier").str == "keep");
  CPP_CHECK(wal_replayed.get_text(11ULL) == "wal durable replay doc");
  auto wal_text_hits = wal_replayed.search_text("durable", 2U);
  CPP_CHECK(!wal_text_hits.empty() && wal_text_hits[0].id == 11ULL);

  /* Checkpoint truncates WAL back to 64-byte header while preserving replayed state. */
  wal_replayed.wal_checkpoint();
  CPP_CHECK(::stat(wal_file.c_str(), &wal_st) == 0 && wal_st.st_size == 64);
  wal_replayed.reset();

  nbase::Database wal_after_ckpt = nbase::Database::open_wal(wal_dir);
  CPP_CHECK(wal_after_ckpt.count() == 4ULL);
  CPP_CHECK(!wal_after_ckpt.contains(10ULL) && wal_after_ckpt.contains(11ULL));
  CPP_CHECK(wal_after_ckpt.get_text(11ULL) == "wal durable replay doc");

  /* Uncheckpointed WAL mutations + backup save() to another dir leave wal.nbw intact. */
  wal_after_ckpt.add(12ULL, std::vector<float>{0.2f, 0.8f, 0.0f, 0.0f});
  nbase_meta_field_t wmeta12 = make_str_field("tier", "wal12");
  wal_after_ckpt.set_meta(12ULL, &wmeta12, 1U);
  wal_after_ckpt.set_text(12ULL, "wal twelve old");
  const std::string extra_saved_dir = tmp.path() + "/extra_saved_db";
  wal_after_ckpt.save(extra_saved_dir);
  const std::string extra_wal_file = extra_saved_dir + "/wal.nbw";
  CPP_CHECK(::stat(extra_wal_file.c_str(), &wal_st) != 0);
  CPP_CHECK(::stat(wal_file.c_str(), &wal_st) == 0 && wal_st.st_size > 64);
  wal_after_ckpt.reset();

  /* Database::open() -> mutate/clear/remove -> save() resets superseded wal.nbw to 64 bytes. */
  nbase::Database no_wal_db = nbase::Database::open(wal_dir);
  CPP_CHECK(no_wal_db.contains(12ULL));
  CPP_CHECK(no_wal_db.get_text(12ULL) == "wal twelve old");
  no_wal_db.upsert(12ULL, std::vector<float>{0.0f, 0.2f, 0.8f, 0.0f});
  nbase_meta_field_t snap12 = make_str_field("tier", "snap12");
  no_wal_db.set_meta(12ULL, &snap12, 1U);
  no_wal_db.delete_text(12ULL);
  no_wal_db.remove(11ULL);
  no_wal_db.save(wal_dir);
  no_wal_db.reset();
  CPP_CHECK(::stat(wal_file.c_str(), &wal_st) == 0 && wal_st.st_size == 64);

  /* Subsequent open_wal must preserve snapshot updates and allow new WAL appends. */
  nbase::Database post_save_wal = nbase::Database::open_wal(wal_dir);
  CPP_CHECK(post_save_wal.count() == 4ULL);
  CPP_CHECK(!post_save_wal.contains(11ULL) && post_save_wal.contains(12ULL));
  std::vector<float> v12_got = post_save_wal.get(12ULL, 4U);
  CPP_CHECK(v12_got.size() == 4U && std::fabs(v12_got[1] - 0.2f) < 1e-6f &&
            std::fabs(v12_got[2] - 0.8f) < 1e-6f);
  CPP_CHECK(post_save_wal.get_meta(12ULL, "tier").str == "snap12");
  CPP_CHECK_THROWS_STATUS(post_save_wal.get_text(12ULL), NBASE_ERR_NOT_FOUND);

  post_save_wal.add(13ULL, std::vector<float>{0.0f, 0.0f, 0.5f, 0.5f});
  post_save_wal.reset();
  nbase::Database final_cpp = nbase::Database::open(wal_dir);
  CPP_CHECK(final_cpp.count() == 5ULL);
  CPP_CHECK(final_cpp.contains(12ULL) && final_cpp.contains(13ULL));
  CPP_CHECK(!final_cpp.contains(11ULL));
  return true;
}

bool test_partitioned_database() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());

  nbase_pdb_config_t cfg = nbase_pdb_config_default(4U);
  cfg.partition_capacity = 3ULL;
  cfg.max_active_partitions = 2U;

  nbase::PartitionedDatabase pdb = nbase::PartitionedDatabase::open(tmp.path() + "/pdb", cfg);
  nbase::PartitionedDatabase pdb2(std::move(pdb));
  CPP_CHECK(pdb.raw() == nullptr);
  pdb = std::move(pdb2);
  CPP_CHECK(pdb.raw() != nullptr);

  pdb.add(1ULL, std::vector<float>{1.0f, 0.0f, 0.0f, 0.0f});
  uint32_t added = 0U;
  pdb.add_batch_ex(
      {2ULL, 3ULL, 4ULL, 5ULL, 6ULL},
      {
          0.95f, 0.05f, 0.0f, 0.0f,
          0.0f, 1.0f, 0.0f, 0.0f,
          0.0f, 0.9f, 0.1f, 0.0f,
          0.0f, 0.0f, 1.0f, 0.0f,
          0.0f, 0.0f, 0.9f, 0.1f,
      },
      4U,
      2U,
      &added);
  CPP_CHECK(added == 5U);

  uint32_t applied = 0U;
  pdb.upsert_batch_ex(
      {6ULL, 7ULL},
      {
          0.0f, 0.0f, 0.95f, 0.05f,
          0.9f, 0.1f, 0.0f, 0.0f,
      },
      4U,
      2U,
      &applied);
  CPP_CHECK(applied == 2U);

  CPP_CHECK(pdb.contains(1ULL));
  uint32_t exist_cnt = 0U;
  std::vector<bool> cbatch = pdb.contains_batch({1ULL, 5ULL, 999ULL}, &exist_cnt);
  CPP_CHECK(exist_cnt == 2U && cbatch == (std::vector<bool>{true, true, false}));
  CPP_CHECK(pdb.get(1ULL, 4U).size() == 4U);

  std::vector<float> bvecs;
  std::vector<bool> bfound;
  pdb.get_batch({1ULL, 4ULL, 999ULL}, 4U, bvecs, bfound);
  CPP_CHECK(bfound == (std::vector<bool>{true, true, false}));

  uint64_t total = 0ULL;
  CPP_CHECK(pdb.list_ids(0ULL, 10U, &total).size() == 7U && total == 7ULL);
  CPP_CHECK(pdb.count() == 7ULL);

  /* Metadata & text across partitions */
  nbase_meta_field_t f1 = make_str_field("grp", "p1-a");
  nbase_meta_field_t f4 = make_str_field("grp", "p2-a");
  nbase_meta_field_t f7 = make_str_field("grp", "p3-a");
  nbase_meta_field_t w1 = make_f64_field("w", 1.5);
  pdb.set_meta(1ULL, &f1, 1U);
  pdb.set_meta_batch({{4ULL, &f4, 1U}, {7ULL, &f7, 1U}});
  pdb.update_meta(1ULL, &w1, 1U);
  pdb.update_meta_batch({{4ULL, &w1, 1U}});

  nbase_meta_cond_t suffix_cond = make_str_cond("grp", NBASE_OP_SUFFIX, "-a");
  nbase_meta_filter_t suffix_filter = {&suffix_cond, 1U};
  uint64_t qtotal = 0ULL;
  std::vector<uint64_t> qpage = pdb.query_meta(&suffix_filter, 1ULL, 2U, &qtotal);
  CPP_CHECK(qtotal == 3ULL && qpage.size() == 2U);
  CPP_CHECK(pdb.query_meta(&suffix_filter, 10U).size() == 3U);
  CPP_CHECK(pdb.query_meta(&suffix_filter, 0U).empty());

  std::string pdb_long_note(700U, 'p');
  nbase_meta_field_t f_long = make_str_field("long_note", pdb_long_note.c_str());
  pdb.update_meta(4ULL, &f_long, 1U);
  nbase::MetaValue pmv_long = pdb.get_meta(4ULL, "long_note");
  CPP_CHECK(pmv_long.type == NBASE_META_STRING && pmv_long.str == pdb_long_note);

  nbase::MetaValue pmv = pdb.get_meta(1ULL, "grp");
  CPP_CHECK(pmv.type == NBASE_META_STRING && pmv.str == "p1-a");
  nbase::MetaValue pmv_w = pdb.get_meta(1ULL, "w");
  CPP_CHECK(pmv_w.type == NBASE_META_DOUBLE && std::fabs(pmv_w.f64 - 1.5) < 1e-9);
  CPP_CHECK_THROWS_STATUS(pdb.get_meta(1ULL, "missing_key"), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.get_meta(1ULL, ""), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.get_meta(999ULL, "grp"), NBASE_ERR_NOT_FOUND);
  uint32_t pmeta_cnt = 0U;
  pdb.foreach_meta(4ULL, count_meta_cb, &pmeta_cnt);
  CPP_CHECK(pmeta_cnt == 3U);
  uint32_t pdb_early = 0U;
  pdb.foreach_meta(4ULL, stop_after_one_cb, &pdb_early);
  CPP_CHECK(pdb_early == 1U);
  CPP_CHECK_THROWS_STATUS(pdb.foreach_meta(999ULL, count_meta_cb, &pmeta_cnt), NBASE_ERR_NOT_FOUND);
  CPP_CHECK(pdb.get_all_meta(1ULL).size() == 2U);
  CPP_CHECK(pdb.get_all_meta(2ULL).empty());
  CPP_CHECK(pdb.get_all_meta(7ULL).size() == 1U);
  CPP_CHECK_THROWS_STATUS(pdb.get_all_meta(999ULL), NBASE_ERR_NOT_FOUND);

  pdb.set_text(1ULL, "partitioned neural vector");
  pdb.set_text_batch({4ULL, 7ULL}, {"partitioned graph search", "neural hybrid engine"});
  CPP_CHECK(pdb.get_text(1ULL) == "partitioned neural vector");
  std::vector<std::string> texts;
  std::vector<bool> tfound;
  pdb.get_text_batch({1ULL, 99ULL, 7ULL}, texts, tfound);
  CPP_CHECK(tfound == (std::vector<bool>{true, false, true}));

  /* Search variants */
  std::vector<nbase_result_t> sh = pdb.search({1.0f, 0.0f, 0.0f, 0.0f}, 3U);
  CPP_CHECK(!sh.empty());
  CPP_CHECK(pdb.search_radius({1.0f, 0.0f, 0.0f, 0.0f}, 0.1f, 5U).size() >= 2U);
  CPP_CHECK(pdb.search_radius_batch(
                {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}, 2U, 4U, 0.1f, 5U)
                .size() == 2U);
  CPP_CHECK(pdb.search_batch({}, 0U, 4U, 2U).empty());
  CPP_CHECK_THROWS_STATUS(
      pdb.search_batch({1.0f, 2.0f}, 1U, 4U, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK(pdb.search_batch(
                {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}, 2U, 4U, 2U)
                .size() == 2U);

  CPP_CHECK(!pdb.find_similar(1ULL, 2U).empty());
  CPP_CHECK(!pdb.find_similar_radius(1ULL, 0.1f, 5U).empty());
  CPP_CHECK(pdb.find_similar_batch({1ULL, 5ULL}, 2U).size() == 2U);
  CPP_CHECK(pdb.find_similar_radius_batch({1ULL, 5ULL}, 0.1f, 5U).size() == 2U);

  CPP_CHECK(pdb.search_text("neural", 5U).size() == 2U);
  CPP_CHECK(pdb.search_text_batch({"neural", "graph"}, 3U).size() == 2U);
  CPP_CHECK(!pdb.search_hybrid({1.0f, 0.0f, 0.0f, 0.0f}, "neural", 3U).empty());
  CPP_CHECK(pdb.search_hybrid_batch(
                {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}, 4U, {"neural", "graph"}, 2U, 3U)
                .size() == 2U);

  CPP_CHECK(pdb.rerank_mmr(sh, 2U, 0.5f).size() == 2U);
  std::vector<nbase_rerank_weight_t> rw = {{"w", 0.1f}};
  CPP_CHECK(pdb.rerank_weighted(sh, rw, 2U).size() == 2U);
  CPP_CHECK(!pdb.extract_relationships(2U, 10.0f).empty());

  /* k == 0 / max_results == 0 edge cases on populated PartitionedDatabase */
  const std::vector<float> q1 = {1.0f, 0.0f, 0.0f, 0.0f};
  const std::vector<float> q2 = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
  CPP_CHECK(pdb.search(q1, 0U).empty());
  auto z_sbatch = pdb.search_batch(q2, 2U, 4U, 0U);
  CPP_CHECK(z_sbatch.size() == 2U && z_sbatch[0].empty() && z_sbatch[1].empty());
  CPP_CHECK(pdb.search_radius(q1, 1.0f, 0U).empty());
  auto z_rbatch = pdb.search_radius_batch(q2, 2U, 4U, 1.0f, 0U);
  CPP_CHECK(z_rbatch.size() == 2U && z_rbatch[0].empty() && z_rbatch[1].empty());
  CPP_CHECK(pdb.search_text("neural", 0U).empty());
  auto z_tbatch = pdb.search_text_batch({"neural", "graph"}, 0U);
  CPP_CHECK(z_tbatch.size() == 2U && z_tbatch[0].empty() && z_tbatch[1].empty());
  CPP_CHECK(pdb.search_hybrid(q1, "neural", 0U).empty());
  auto z_hbatch = pdb.search_hybrid_batch(q2, 4U, {"neural", "graph"}, 2U, 0U);
  CPP_CHECK(z_hbatch.size() == 2U && z_hbatch[0].empty() && z_hbatch[1].empty());
  CPP_CHECK(pdb.find_similar(1ULL, 0U).empty());
  auto z_simbatch = pdb.find_similar_batch({1ULL, 5ULL}, 0U);
  CPP_CHECK(z_simbatch.size() == 2U && z_simbatch[0].empty() && z_simbatch[1].empty());
  CPP_CHECK(pdb.find_similar_radius(1ULL, 0.5f, 0U).empty());
  auto z_simrbatch = pdb.find_similar_radius_batch({1ULL, 5ULL}, 0.5f, 0U);
  CPP_CHECK(z_simrbatch.size() == 2U && z_simrbatch[0].empty() && z_simrbatch[1].empty());
  CPP_CHECK(pdb.rerank_mmr(sh, 0U, 0.5f).empty());
  CPP_CHECK(pdb.rerank_weighted(sh, rw, 0U).empty());
  CPP_CHECK(pdb.rerank_mmr({}, 2U, 0.5f).empty());
  CPP_CHECK(pdb.rerank_weighted({}, rw, 2U).empty());
  CPP_CHECK(pdb.rerank_weighted(sh, {}, 2U).size() == 2U);
  nbase_pdb_search_opts_t rel_opts = nbase_pdb_search_opts_default();
  rel_opts.search_all_partitions = true;
  rel_opts.search.meta_filter = &suffix_filter;
  std::vector<nbase_edge_t> pdb_flt_edges = pdb.extract_relationships(2U, 10.0f, &rel_opts);
  CPP_CHECK(!pdb_flt_edges.empty());
  CPP_CHECK(pdb.extract_relationships(2U, -1.0f).empty());

  /* NBASE_ERR_NOT_FOUND & invalid-parameter edges */
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float qinf = std::numeric_limits<float>::infinity();
  CPP_CHECK_THROWS_STATUS(pdb.get(999ULL, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.remove(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.set_meta(999ULL, &f1, 1U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.update_meta(999ULL, &w1, 1U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.delete_meta(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.set_text(999ULL, "missing"), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.get_text(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.delete_text(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar(999ULL, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar(999ULL, 0U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius(999ULL, 0.5f, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius(999ULL, 0.5f, 0U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_batch({1ULL, 999ULL}, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_batch({1ULL, 999ULL}, 0U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius_batch({1ULL, 999ULL}, 0.5f, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius_batch({1ULL, 999ULL}, 0.5f, 0U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(pdb.search({1.0f, 0.0f}, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(pdb.search_radius(q1, qnan, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_radius_batch(q2, 2U, 4U, qinf, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius(1ULL, qnan, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius_batch({}, qnan, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.rerank_mmr(sh, 2U, -0.1f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.rerank_mmr(sh, 2U, qnan), NBASE_ERR_INVALID_ARG);
  std::vector<nbase_result_t> pdb_bad_cand = {{1ULL, qinf}};
  CPP_CHECK_THROWS_STATUS(pdb.rerank_mmr(pdb_bad_cand, 1U, 0.5f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.rerank_weighted(pdb_bad_cand, rw, 1U), NBASE_ERR_INVALID_ARG);
  std::vector<nbase_rerank_weight_t> pdb_bad_rw = {{"w", qnan}};
  CPP_CHECK_THROWS_STATUS(pdb.rerank_weighted(sh, pdb_bad_rw, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.extract_relationships(0U, 10.0f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.extract_relationships(2U, qnan), NBASE_ERR_INVALID_ARG);

  pdb.delete_text(4ULL);
  CPP_CHECK(pdb.delete_text_batch({7ULL}) == 1U);
  pdb.delete_meta(7ULL);
  CPP_CHECK(pdb.delete_meta_batch({4ULL}) == 1U);
  pdb.remove(3ULL);
  CPP_CHECK(pdb.delete_batch({6ULL}) == 1U);
  nbase_meta_cond_t p1_cond = make_str_cond("grp", NBASE_OP_PREFIX, "p1-");
  nbase_meta_filter_t p1_filter = {&p1_cond, 1U};
  CPP_CHECK(pdb.delete_by_filter(p1_filter) == 1U);

  pdb.compact();
  pdb.rebuild_hnsw_mt(2U);
  CPP_CHECK(pdb.hnsw_ef_construction() == cfg.hnsw_ef_construction);
  pdb.rebuild_hnsw_ex(2U, 72U);
  CPP_CHECK(pdb.hnsw_ef_construction() == 72U);
  pdb.save();
  nbase_pdb_stats_t pstats = pdb.stats();
  CPP_CHECK(pstats.total_vectors == 4ULL && pstats.eviction_count >= 1ULL);
  pdb.reset();

  nbase::PartitionedDatabase reopened = nbase::PartitionedDatabase::open(tmp.path() + "/pdb", cfg);
  CPP_CHECK(reopened.count() == 4ULL);
  CPP_CHECK(reopened.hnsw_ef_construction() == 72U);
  return true;
}

bool test_partitioned_uint64_boundaries() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());

  const uint32_t dim = 3U;
  nbase_pdb_config_t cfg = nbase_pdb_config_default(dim);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.seed = 9001ULL;
  cfg.partition_capacity = 2ULL;
  cfg.max_active_partitions = 1U;

  const uint64_t umax = std::numeric_limits<uint64_t>::max();
  const uint64_t umax_m1 = umax - 1ULL;
  const std::string pdb_dir = tmp.path() + "/pdb_u64";

  nbase::PartitionedDatabase pdb = nbase::PartitionedDatabase::open(pdb_dir, cfg);
  pdb.add(0ULL, std::vector<float>{1.0f, 0.0f, 0.0f});
  pdb.add(10ULL, std::vector<float>{0.0f, 1.0f, 0.0f});
  pdb.add(umax_m1, std::vector<float>{0.5f, 0.5f, 0.0f});
  pdb.add(umax, std::vector<float>{0.99f, 0.01f, 0.0f});

  nbase_meta_field_t mf_edge[2] = {
      make_str_field("tier", "edge"),
      make_bool_field("keep", true),
  };
  nbase_meta_field_t mf_mid = make_str_field("tier", "mid");
  nbase_meta_field_t mf_drop = make_str_field("tier", "drop");
  pdb.set_meta(0ULL, mf_edge, 2U);
  pdb.set_meta(10ULL, &mf_mid, 1U);
  pdb.set_meta(umax_m1, &mf_drop, 1U);
  pdb.set_meta(umax, mf_edge, 2U);

  pdb.set_text(0ULL, "cpp boundary zero consensus");
  pdb.set_text(10ULL, "cpp middle vector");
  pdb.set_text(umax_m1, "cpp drop near max");
  pdb.set_text(umax, "cpp boundary max consensus");

  pdb.upsert(umax, std::vector<float>{0.95f, 0.05f, 0.0f});

  uint64_t total_ids = 0ULL;
  std::vector<uint64_t> ids = pdb.list_ids(0ULL, 10U, &total_ids);
  CPP_CHECK(total_ids == 4ULL && ids.size() == 4U);
  CPP_CHECK(ids[0] == 0ULL && ids[1] == 10ULL && ids[2] == umax_m1 && ids[3] == umax);

  uint32_t exist_cnt = 0U;
  std::vector<bool> cb = pdb.contains_batch({0ULL, umax, 999ULL}, &exist_cnt);
  CPP_CHECK(exist_cnt == 2U && cb == (std::vector<bool>{true, true, false}));

  std::vector<float> bvecs;
  std::vector<bool> bfound;
  pdb.get_batch({0ULL, umax, 999ULL}, dim, bvecs, bfound);
  CPP_CHECK(bfound == (std::vector<bool>{true, true, false}));
  CPP_CHECK(bvecs.size() == 9U && std::fabs(bvecs[0] - 1.0f) < 1e-6f &&
            std::fabs(bvecs[3] - 0.95f) < 1e-5f);

  nbase_pdb_search_opts_t sopts = nbase_pdb_search_opts_default();
  sopts.search_all_partitions = true;
  auto sres = pdb.search(std::vector<float>{1.0f, 0.0f, 0.0f}, 2U, &sopts);
  CPP_CHECK(sres.size() == 2U && sres[0].id == 0ULL && sres[1].id == umax);

  auto sim = pdb.find_similar(umax, 2U, &sopts);
  CPP_CHECK(sim.size() == 2U && sim[0].id == 0ULL);

  auto thits = pdb.search_text("consensus", 4U, &sopts);
  CPP_CHECK(thits.size() == 2U &&
            ((thits[0].id == 0ULL && thits[1].id == umax) ||
             (thits[0].id == umax && thits[1].id == 0ULL)));

  auto hhits = pdb.search_hybrid(
      std::vector<float>{1.0f, 0.0f, 0.0f}, "consensus", 2U, 0.5f, 60.0f, &sopts);
  CPP_CHECK(hhits.size() == 2U && hhits[0].id == 0ULL && hhits[1].id == umax);

  nbase_meta_cond_t edge_cond = make_str_cond("tier", NBASE_OP_EQ, "edge");
  nbase_meta_filter_t edge_flt = {&edge_cond, 1U};
  nbase_pdb_search_opts_t eopts = nbase_pdb_search_opts_default();
  eopts.search_all_partitions = true;
  eopts.search.meta_filter = &edge_flt;
  std::vector<nbase_edge_t> edges = pdb.extract_relationships(1U, 0.25f, &eopts);
  CPP_CHECK(edges.size() == 1U &&
            ((edges[0].src_id == 0ULL && edges[0].dst_id == umax) ||
             (edges[0].src_id == umax && edges[0].dst_id == 0ULL)));

  nbase_pdb_stats_t st_before = pdb.stats();
  CPP_CHECK(st_before.eviction_count >= 1ULL && st_before.total_partitions == 2ULL);
  pdb.save();
  pdb.reset();

  nbase::PartitionedDatabase reopened = nbase::PartitionedDatabase::open(pdb_dir, cfg);
  nbase_meta_cond_t drop_cond = make_str_cond("tier", NBASE_OP_EQ, "drop");
  nbase_meta_filter_t drop_flt = {&drop_cond, 1U};
  CPP_CHECK(reopened.delete_by_filter(drop_flt) == 1U);
  CPP_CHECK(reopened.delete_batch({0ULL, 10ULL}) == 2U);
  reopened.save();
  reopened.reset();

  nbase::PartitionedDatabase final_pdb = nbase::PartitionedDatabase::open(pdb_dir, cfg);
  CPP_CHECK(final_pdb.count() == 1ULL);
  CPP_CHECK(final_pdb.contains(umax) && !final_pdb.contains(0ULL) && !final_pdb.contains(umax_m1));
  CPP_CHECK(final_pdb.get_meta(umax, "keep").b);
  CPP_CHECK(final_pdb.get_text(umax) == "cpp boundary max consensus");
  return true;
}

bool test_clustered_database() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());
  const uint32_t dim = 8U;
  const uint32_t n = 40U;
  std::vector<float> vecs = make_unit_vecs(n, dim);
  std::vector<uint64_t> ids(n);
  for (uint32_t i = 0U; i < n; ++i) {
    ids[i] = static_cast<uint64_t>(i + 1U);
  }

  nbase::ClusteredDatabase cl = nbase::ClusteredDatabase::create(dim);
  cl.add(100ULL, std::vector<float>(dim, 0.25f));
  cl.add_batch(ids, vecs, dim);
  cl.upsert(100ULL, std::vector<float>(dim, 0.5f));
  cl.upsert_batch({100ULL, 101ULL}, std::vector<float>(2U * dim, 0.4f), dim);

  CPP_CHECK(cl.contains(1ULL) && cl.contains(101ULL));
  uint32_t ex = 0U;
  std::vector<bool> cb = cl.contains_batch({1ULL, 9999ULL, 101ULL}, &ex);
  CPP_CHECK(ex == 2U && cb == (std::vector<bool>{true, false, true}));
  CPP_CHECK(cl.get(100ULL, dim).size() == dim);

  std::vector<bool> gf;
  std::vector<float> gv = cl.get_batch({1ULL, 9999ULL}, dim, &gf);
  CPP_CHECK(gf == (std::vector<bool>{true, false}) && gv.size() == 2U * dim);

  cl.recluster(4U);
  uint64_t total = 0ULL;
  CPP_CHECK(cl.list_ids(0ULL, 100U, &total).size() == 42U && total == 42ULL);

  std::vector<float> q(vecs.begin(), vecs.begin() + dim);
  std::vector<float> q2(vecs.begin(), vecs.begin() + 2U * dim);
  CPP_CHECK(!cl.search(q, 5U, 4U).empty());
  CPP_CHECK(!cl.search_filtered(q, 5U, 4U, filter_even_ids, nullptr).empty());
  CPP_CHECK(!cl.search_radius(q, 10.0f, 10U, 4U).empty());
  CPP_CHECK(cl.search_radius_batch(q2, 2U, dim, 10.0f, 5U, 4U).size() == 2U);
  CPP_CHECK(!cl.find_similar(1ULL, 3U, 4U).empty());
  CPP_CHECK(cl.find_similar_batch({1ULL, 2ULL}, 3U, 4U, 2U).size() == 2U);
  CPP_CHECK(!cl.find_similar_radius(1ULL, 10.0f, 5U, 4U).empty());
  CPP_CHECK(cl.find_similar_radius_batch({1ULL, 2ULL}, 10.0f, 5U, 4U, 2U).size() == 2U);
  CPP_CHECK(cl.search_batch(q2, 2U, dim, 3U, 4U, 2U).size() == 2U);
  CPP_CHECK(cl.search_batch_filtered(q2, 2U, dim, 3U, 4U, filter_even_ids, nullptr, 2U).size() == 2U);

  /* k == 0 / max_results == 0 edge cases on populated ClusteredDatabase */
  CPP_CHECK(cl.search(q, 0U, 4U).empty());
  CPP_CHECK(cl.search_filtered(q, 0U, 4U, filter_even_ids, nullptr).empty());
  CPP_CHECK(cl.search_radius(q, 10.0f, 0U, 4U).empty());
  auto cl_zb = cl.search_batch(q2, 2U, dim, 0U, 4U, 2U);
  CPP_CHECK(cl_zb.size() == 2U && cl_zb[0].empty() && cl_zb[1].empty());
  auto cl_zbf = cl.search_batch_filtered(q2, 2U, dim, 0U, 4U, filter_even_ids, nullptr, 2U);
  CPP_CHECK(cl_zbf.size() == 2U && cl_zbf[0].empty() && cl_zbf[1].empty());
  auto cl_zrb = cl.search_radius_batch(q2, 2U, dim, 10.0f, 0U, 4U, nullptr, nullptr, 2U);
  CPP_CHECK(cl_zrb.size() == 2U && cl_zrb[0].empty() && cl_zrb[1].empty());
  CPP_CHECK(cl.find_similar(1ULL, 0U, 4U).empty());
  auto cl_zfsb = cl.find_similar_batch({1ULL, 2ULL}, 0U, 4U, 2U);
  CPP_CHECK(cl_zfsb.size() == 2U && cl_zfsb[0].empty() && cl_zfsb[1].empty());
  CPP_CHECK(cl.find_similar_radius(1ULL, 10.0f, 0U, 4U).empty());
  auto cl_zfsrb = cl.find_similar_radius_batch({1ULL, 2ULL}, 10.0f, 0U, 4U, 2U);
  CPP_CHECK(cl_zfsrb.size() == 2U && cl_zfsrb[0].empty() && cl_zfsrb[1].empty());

  /* NBASE_ERR_NOT_FOUND, NBASE_ERR_DIM_MISMATCH & non-finite float guards */
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float qinf = std::numeric_limits<float>::infinity();
  std::vector<float> q_nan = q;
  q_nan[0] = qnan;
  std::vector<float> q_inf = q;
  q_inf[0] = qinf;
  CPP_CHECK_THROWS_STATUS(cl.get(9999ULL, dim), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.remove(9999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.find_similar(9999ULL, 3U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.find_similar(9999ULL, 0U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_radius(9999ULL, 10.0f, 5U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_radius(9999ULL, 10.0f, 0U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_batch({1ULL, 9999ULL}, 3U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(
      cl.find_similar_radius_batch({1ULL, 9999ULL}, 10.0f, 5U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(cl.search({1.0f, 0.0f}, 3U, 4U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      cl.search_filtered({1.0f, 0.0f}, 3U, 4U, filter_even_ids), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      cl.search_radius({1.0f, 0.0f}, 10.0f, 5U, 4U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(cl.add(9998ULL, q_nan), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(cl.upsert(9998ULL, q_inf), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(cl.search(q_nan, 3U, 4U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(cl.search_radius(q, qnan, 5U, 4U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      cl.search_radius_batch(q2, 2U, dim, qinf, 5U, 4U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_radius(1ULL, qnan, 5U, 4U), NBASE_ERR_INVALID_ARG);

  cl.remove(101ULL);
  CPP_CHECK(cl.delete_batch({100ULL}) == 1U);
  cl.compact();
  CPP_CHECK(cl.stats().active_vectors == 40ULL);

  const std::string path = tmp.path() + "/clustered.nbcl";
  cl.save(path);
  nbase::ClusteredDatabase loaded = nbase::ClusteredDatabase::load(path);
  CPP_CHECK(loaded.stats().active_vectors == 40ULL);
  return true;
}

bool test_ivfpq_and_lsh() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());
  const uint32_t dim = 8U;
  const uint32_t n = 64U;
  std::vector<float> vecs = make_unit_vecs(n, dim);
  std::vector<uint64_t> ids(n);
  for (uint32_t i = 0U; i < n; ++i) {
    ids[i] = static_cast<uint64_t>(i + 1U);
  }

  /* IVF-PQ */
  nbase_ivfpq_config_t icfg = nbase_ivfpq_config_default(dim, 4U, 2U);
  icfg.num_centroids = 8U;
  icfg.max_iters = 5U;

  nbase::IvfPq ivf = nbase::IvfPq::train(icfg, vecs.data(), n);
  ivf.add(ids, vecs);
  ivf.upsert(100ULL, std::vector<float>(dim, 0.3f));
  ivf.upsert_batch({100ULL, 101ULL}, std::vector<float>(2U * dim, 0.25f));
  CPP_CHECK(ivf.contains(100ULL));
  uint32_t ex = 0U;
  CPP_CHECK(ivf.contains_batch({1ULL, 9999ULL, 101ULL}, &ex) ==
            (std::vector<bool>{true, false, true}));
  CPP_CHECK(ex == 2U);
  CPP_CHECK(ivf.reconstruct(1ULL).size() == dim);
  std::vector<float> rvecs;
  std::vector<bool> rfound;
  ivf.reconstruct_batch({1ULL, 9999ULL}, rvecs, rfound);
  CPP_CHECK(rfound == (std::vector<bool>{true, false}));

  std::vector<float> q(vecs.begin(), vecs.begin() + dim);
  std::vector<float> q2(vecs.begin(), vecs.begin() + 2U * dim);
  CPP_CHECK(!ivf.search(q, 5U, 4U).empty());
  CPP_CHECK(!ivf.search_filtered(q, 5U, 4U, filter_even_ids, nullptr).empty());
  CPP_CHECK(!ivf.search_radius(q, 50.0f, 10U, 4U).empty());
  CPP_CHECK(ivf.search_radius_batch(q2, 2U, 50.0f, 5U, 4U).size() == 2U);
  CPP_CHECK(!ivf.find_similar(1ULL, 3U, 4U).empty());
  CPP_CHECK(ivf.find_similar_batch({1ULL, 2ULL}, 3U, 4U, 2U).size() == 2U);
  CPP_CHECK(!ivf.find_similar_radius(1ULL, 50.0f, 5U, 4U).empty());
  CPP_CHECK(ivf.find_similar_radius_batch({1ULL, 2ULL}, 50.0f, 5U, 4U, 2U).size() == 2U);
  CPP_CHECK(ivf.search_batch(q2, 2U, 3U, 4U, 2U).size() == 2U);
  CPP_CHECK(ivf.search_batch_filtered(q2, 2U, 3U, 4U, filter_even_ids, nullptr, 2U).size() == 2U);

  /* k == 0 / max_results == 0 & error boundary cases on populated IvfPq */
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float qinf = std::numeric_limits<float>::infinity();
  std::vector<float> q_nan = q;
  q_nan[0] = qnan;
  std::vector<float> q_inf = q;
  q_inf[0] = qinf;
  CPP_CHECK(ivf.search(q, 0U, 4U).empty());
  CPP_CHECK(ivf.search_filtered(q, 0U, 4U, filter_even_ids, nullptr).empty());
  CPP_CHECK(ivf.search_radius(q, 50.0f, 0U, 4U).empty());
  auto ivf_zb = ivf.search_batch(q2, 2U, 0U, 4U, 2U);
  CPP_CHECK(ivf_zb.size() == 2U && ivf_zb[0].empty() && ivf_zb[1].empty());
  auto ivf_zbf = ivf.search_batch_filtered(q2, 2U, 0U, 4U, filter_even_ids, nullptr, 2U);
  CPP_CHECK(ivf_zbf.size() == 2U && ivf_zbf[0].empty() && ivf_zbf[1].empty());
  auto ivf_zrb = ivf.search_radius_batch(q2, 2U, 50.0f, 0U, 4U);
  CPP_CHECK(ivf_zrb.size() == 2U && ivf_zrb[0].empty() && ivf_zrb[1].empty());
  CPP_CHECK(ivf.find_similar(1ULL, 0U, 4U).empty());
  auto ivf_zfsb = ivf.find_similar_batch({1ULL, 2ULL}, 0U, 4U, 2U);
  CPP_CHECK(ivf_zfsb.size() == 2U && ivf_zfsb[0].empty() && ivf_zfsb[1].empty());
  CPP_CHECK(ivf.find_similar_radius(1ULL, 50.0f, 0U, 4U).empty());
  auto ivf_zfsrb = ivf.find_similar_radius_batch({1ULL, 2ULL}, 50.0f, 0U, 4U, 2U);
  CPP_CHECK(ivf_zfsrb.size() == 2U && ivf_zfsrb[0].empty() && ivf_zfsrb[1].empty());
  CPP_CHECK_THROWS_STATUS(ivf.reconstruct(9999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.remove(9999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar(9999ULL, 3U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar(9999ULL, 0U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar_radius(9999ULL, 50.0f, 5U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar_radius(9999ULL, 50.0f, 0U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar_batch({1ULL, 9999ULL}, 3U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(
      ivf.find_similar_radius_batch({1ULL, 9999ULL}, 50.0f, 5U, 4U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(ivf.search_radius({1.0f, 0.0f}, 50.0f, 5U, 4U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(ivf.upsert(9998ULL, q_nan), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(ivf.search(q_inf, 3U, 4U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(ivf.search_radius(q, qnan, 5U, 4U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.search_radius_batch(q2, 2U, qinf, 5U, 4U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar_radius(1ULL, qnan, 5U, 4U), NBASE_ERR_INVALID_ARG);

  ivf.remove(101ULL);
  CPP_CHECK(ivf.delete_batch({100ULL}) == 1U);
  ivf.compact();
  CPP_CHECK(ivf.list_ids(0ULL, 100U).size() == n);
  const std::string ivf_path = tmp.path() + "/idx.nbiv";
  ivf.save(ivf_path);
  nbase::IvfPq ivf_loaded = nbase::IvfPq::load(ivf_path);
  CPP_CHECK(ivf_loaded.stats().count == n);

  /* LSH */
  nbase_lsh_config_t lcfg = nbase_lsh_config_default(dim);
  lcfg.num_tables = 4U;
  lcfg.num_bits = 6U;
  nbase::Lsh lsh = nbase::Lsh::create(lcfg);
  lsh.add(200ULL, std::vector<float>(dim, 0.5f));
  lsh.add_batch(ids, vecs, dim);
  lsh.upsert(200ULL, std::vector<float>(dim, 0.25f));
  lsh.upsert_batch({200ULL, 201ULL}, std::vector<float>(2U * dim, 0.1f), dim);
  CPP_CHECK(lsh.get(200ULL, dim).size() == dim);
  std::vector<float> lvecs;
  std::vector<bool> lfound;
  lsh.get_batch({1ULL, 9999ULL}, dim, lvecs, lfound);
  CPP_CHECK(lfound == (std::vector<bool>{true, false}));
  CPP_CHECK(lsh.contains(1ULL));
  CPP_CHECK(lsh.contains_batch({1ULL, 9999ULL}, &ex) == (std::vector<bool>{true, false}));
  CPP_CHECK(ex == 1U);

  CPP_CHECK(!lsh.search(q, 5U, 2U).empty());
  CPP_CHECK(!lsh.search_filtered(q, 5U, 2U, filter_even_ids, nullptr).empty());
  CPP_CHECK(!lsh.search_radius(q, 2.0f, 10U, 2U).empty());
  CPP_CHECK(lsh.search_radius_batch(q2, 2U, dim, 2.0f, 5U, 2U).size() == 2U);
  CPP_CHECK(!lsh.find_similar(1ULL, 3U, 2U).empty());
  CPP_CHECK(lsh.find_similar_batch({1ULL, 2ULL}, 3U, 2U, 2U).size() == 2U);
  CPP_CHECK(!lsh.find_similar_radius(1ULL, 2.0f, 5U, 2U).empty());
  CPP_CHECK(lsh.find_similar_radius_batch({1ULL, 2ULL}, 2.0f, 5U, 2U, 2U).size() == 2U);
  CPP_CHECK(lsh.search_batch(q2, 2U, dim, 3U, 2U, 2U).size() == 2U);
  CPP_CHECK(lsh.search_batch_filtered(q2, 2U, dim, 3U, 2U, filter_even_ids, nullptr, 2U).size() == 2U);

  /* k == 0 / max_results == 0 & error boundary cases on populated Lsh */
  CPP_CHECK(lsh.search(q, 0U, 2U).empty());
  CPP_CHECK(lsh.search_filtered(q, 0U, 2U, filter_even_ids, nullptr).empty());
  CPP_CHECK(lsh.search_radius(q, 2.0f, 0U, 2U).empty());
  auto lsh_zb = lsh.search_batch(q2, 2U, dim, 0U, 2U, 2U);
  CPP_CHECK(lsh_zb.size() == 2U && lsh_zb[0].empty() && lsh_zb[1].empty());
  auto lsh_zbf = lsh.search_batch_filtered(q2, 2U, dim, 0U, 2U, filter_even_ids, nullptr, 2U);
  CPP_CHECK(lsh_zbf.size() == 2U && lsh_zbf[0].empty() && lsh_zbf[1].empty());
  auto lsh_zrb = lsh.search_radius_batch(q2, 2U, dim, 2.0f, 0U, 2U, nullptr, nullptr, 2U);
  CPP_CHECK(lsh_zrb.size() == 2U && lsh_zrb[0].empty() && lsh_zrb[1].empty());
  CPP_CHECK(lsh.find_similar(1ULL, 0U, 2U).empty());
  auto lsh_zfsb = lsh.find_similar_batch({1ULL, 2ULL}, 0U, 2U, 2U);
  CPP_CHECK(lsh_zfsb.size() == 2U && lsh_zfsb[0].empty() && lsh_zfsb[1].empty());
  CPP_CHECK(lsh.find_similar_radius(1ULL, 2.0f, 0U, 2U).empty());
  auto lsh_zfsrb = lsh.find_similar_radius_batch({1ULL, 2ULL}, 2.0f, 0U, 2U, 2U);
  CPP_CHECK(lsh_zfsrb.size() == 2U && lsh_zfsrb[0].empty() && lsh_zfsrb[1].empty());
  CPP_CHECK_THROWS_STATUS(lsh.get(9999ULL, dim), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.remove(9999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar(9999ULL, 3U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar(9999ULL, 0U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_radius(9999ULL, 2.0f, 5U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_radius(9999ULL, 2.0f, 0U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_batch({1ULL, 9999ULL}, 3U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(
      lsh.find_similar_radius_batch({1ULL, 9999ULL}, 2.0f, 5U, 2U), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(lsh.search({1.0f, 0.0f}, 3U, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      lsh.search_filtered({1.0f, 0.0f}, 3U, 2U, filter_even_ids), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      lsh.search_radius({1.0f, 0.0f}, 2.0f, 5U, 2U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(lsh.add(9998ULL, q_nan), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(lsh.upsert(9998ULL, q_inf), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(lsh.search(q_nan, 3U, 2U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(lsh.search_radius(q, qnan, 5U, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      lsh.search_radius_batch(q2, 2U, dim, qinf, 5U, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_radius(1ULL, qnan, 5U, 2U), NBASE_ERR_INVALID_ARG);

  lsh.remove(201ULL);
  CPP_CHECK(lsh.delete_batch({200ULL}) == 1U);
  lsh.compact();
  CPP_CHECK(lsh.list_ids(0ULL, 100U).size() == n);
  const std::string lsh_path = tmp.path() + "/idx.nblh";
  lsh.save(lsh_path);
  nbase::Lsh lsh_loaded = nbase::Lsh::load(lsh_path);
  CPP_CHECK(lsh_loaded.stats().active_vectors == n);
  return true;
}

bool test_quantizers_bm25_and_http_server() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());
  const uint32_t dim = 8U;
  const uint32_t n = 32U;
  std::vector<float> vecs = make_unit_vecs(n, dim);
  std::vector<float> q(vecs.begin(), vecs.begin() + dim);

  /* SQ8 */
  nbase::Sq8 sq8 = nbase::Sq8::train(vecs.data(), n, dim);
  CPP_CHECK(sq8.dim() == dim);
  std::vector<uint8_t> sq_codes = sq8.encode(vecs.data(), n);
  std::vector<float> sq_dec = sq8.decode(sq_codes.data(), 2U);
  CPP_CHECK(sq_dec.size() == 2U * dim);
  CPP_CHECK(sq8.l2_sq_asymmetric(q.data(), sq_codes.data()) >= 0.0f);
  CPP_CHECK(sq8.l2_sq_symmetric(sq_codes.data(), sq_codes.data() + dim) >= 0.0f);
  CPP_CHECK(sq8.l2_sq_asymmetric_batch(q, sq_codes).size() == n);
  std::vector<uint8_t> q_sq_code(sq_codes.begin(), sq_codes.begin() + dim);
  CPP_CHECK(sq8.l2_sq_symmetric_batch(q_sq_code, sq_codes).size() == n);
  const std::string sq_path = tmp.path() + "/q.nbsq";
  sq8.save(sq_path);
  CPP_CHECK(nbase::Sq8::load(sq_path).dim() == dim);
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float qinf = std::numeric_limits<float>::infinity();
  std::vector<float> q_nan = q;
  q_nan[0] = qnan;
  std::vector<float> q_inf = q;
  q_inf[0] = qinf;
  CPP_CHECK_THROWS_STATUS(nbase::Sq8::train(q_nan.data(), 1U, dim), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(sq8.encode(q_inf.data(), 1U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(
      sq8.l2_sq_asymmetric_batch(q_nan, sq_codes), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(
      sq8.l2_sq_asymmetric_batch(q, std::vector<uint8_t>(3U, 0U)), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      sq8.l2_sq_symmetric_batch(std::vector<uint8_t>(3U, 0U), sq_codes), NBASE_ERR_INVALID_ARG);

  /* BQ */
  nbase::Bq bq = nbase::Bq::train(vecs.data(), n, dim);
  CPP_CHECK(bq.dim() == dim && bq.words_per_vec() >= 1U);
  std::vector<uint64_t> bq_codes = bq.encode(vecs.data(), n);
  CPP_CHECK(bq.hamming(bq_codes.data(), bq_codes.data()) == 0U);
  std::vector<uint64_t> q_bq(bq_codes.begin(), bq_codes.begin() + bq.words_per_vec());
  std::vector<uint32_t> hbatch = bq.hamming_batch(q_bq, bq_codes);
  CPP_CHECK(hbatch.size() == n && hbatch[0] == 0U);
  const std::string bq_path = tmp.path() + "/q.nbbq";
  bq.save(bq_path);
  CPP_CHECK(nbase::Bq::load(bq_path).dim() == dim);
  CPP_CHECK_THROWS_STATUS(nbase::Bq::train(q_nan.data(), 1U, dim), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(bq.encode(q_inf.data(), 1U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(
      bq.hamming_batch(std::vector<uint64_t>{}, bq_codes), NBASE_ERR_INVALID_ARG);

  /* PQ */
  nbase::Pq pq = nbase::Pq::train(vecs.data(), n, dim, 2U, 8U, 5U, 42ULL);
  CPP_CHECK(pq.dim() == dim && pq.num_subvectors() == 2U && pq.num_centroids() == 8U);
  std::vector<uint8_t> pq_codes = pq.encode(vecs.data(), n);
  CPP_CHECK(pq.decode(pq_codes.data(), 2U).size() == 2U * dim);
  std::vector<float> lut = pq.build_lut(q);
  CPP_CHECK(pq.adc_distance(lut, pq_codes.data()) >= 0.0f);
  CPP_CHECK(pq.adc_distance_batch(lut, pq_codes).size() == n);
  const std::string pq_path = tmp.path() + "/q.nbq";
  pq.save(pq_path);
  CPP_CHECK(nbase::Pq::load(pq_path).dim() == dim);
  CPP_CHECK_THROWS_STATUS(pq.encode(q_nan.data(), 1U), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(pq.build_lut(q_inf), NBASE_ERR_INVALID_VECTOR);
  CPP_CHECK_THROWS_STATUS(pq.build_lut({1.0f, 0.0f}), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      pq.adc_distance(std::vector<float>(1U, 0.0f), pq_codes.data()), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      pq.adc_distance_batch(std::vector<float>(1U, 0.0f), pq_codes), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      pq.adc_distance_batch(lut, std::vector<uint8_t>(1U, 0U)), NBASE_ERR_INVALID_ARG);

  /* BM25 */
  nbase::Bm25 bm25 = nbase::Bm25::create(1.5f, 0.75f);
  bm25.index(1ULL, "fast vector database in C");
  bm25.index_batch({2ULL, 3ULL, 4ULL}, {
      "hybrid full text bm25 search",
      "hnsw approximate nearest neighbor",
      "fast vector quantization",
  });
  CPP_CHECK(bm25.doc_count() == 4ULL);
  CPP_CHECK(bm25.get(1ULL) == "fast vector database in C");
  std::vector<std::string> btexts;
  std::vector<bool> bfound;
  bm25.get_batch({1ULL, 99ULL, 4ULL}, btexts, bfound);
  CPP_CHECK(bfound == (std::vector<bool>{true, false, true}));
  CPP_CHECK(bm25.contains(2ULL));
  uint32_t ex = 0U;
  CPP_CHECK(bm25.contains_batch({1ULL, 99ULL, 4ULL}, &ex) ==
            (std::vector<bool>{true, false, true}));
  CPP_CHECK(ex == 2U);
  CPP_CHECK(bm25.search("fast vector", 3U).size() == 2U);
  CPP_CHECK(bm25.search_filtered("fast vector", 3U, filter_even_ids, nullptr).size() == 1U);
  CPP_CHECK(bm25.search_batch({"fast", "hybrid"}, 2U, 2U).size() == 2U);
  CPP_CHECK(bm25.search_batch_filtered({"fast", "hybrid"}, 2U, filter_even_ids, nullptr, 2U).size() == 2U);
  CPP_CHECK(bm25.search("fast vector", 0U).empty());
  CPP_CHECK(bm25.search_filtered("fast vector", 0U, filter_even_ids, nullptr).empty());
  auto bm_zb = bm25.search_batch({"fast", "hybrid"}, 0U, 2U);
  CPP_CHECK(bm_zb.size() == 2U && bm_zb[0].empty() && bm_zb[1].empty());
  auto bm_zbf = bm25.search_batch_filtered({"fast", "hybrid"}, 0U, filter_even_ids, nullptr, 2U);
  CPP_CHECK(bm_zbf.size() == 2U && bm_zbf[0].empty() && bm_zbf[1].empty());
  CPP_CHECK_THROWS_STATUS(bm25.get(999ULL), NBASE_ERR_NOT_FOUND);
  CPP_CHECK_THROWS_STATUS(bm25.remove(999ULL), NBASE_ERR_NOT_FOUND);
  bm25.remove(3ULL);
  CPP_CHECK(bm25.delete_batch({1ULL}) == 1U);
  bm25.compact();
  CPP_CHECK(bm25.list_ids(0ULL, 10U).size() == 2U);
  const std::string bm_path = tmp.path() + "/idx.nbbm";
  bm25.save(bm_path);
  nbase::Bm25 bm_loaded = nbase::Bm25::load(bm_path);
  CPP_CHECK(bm_loaded.stats().doc_count == 2ULL);

  /* HttpServer lifecycle + /health check */
  nbase::Database srv_db = nbase::Database::create(4U);
  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = 0U;
  hcfg.num_workers = 1U;
  nbase::HttpServer srv = nbase::HttpServer::start(srv_db, hcfg);
  uint16_t port = srv.port();
  CPP_CHECK(port > 0U);
  nbase::HttpServer moved_srv(std::move(srv));
  CPP_CHECK(srv.raw() == nullptr && moved_srv.port() == port);

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  CPP_CHECK(fd >= 0);
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
  CPP_CHECK(connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0);
  const char req[] = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
  CPP_CHECK(send(fd, req, sizeof(req) - 1U, 0) == static_cast<ssize_t>(sizeof(req) - 1U));
  char resp[1024];
  std::string body;
  ssize_t nr = 0;
  while ((nr = recv(fd, resp, sizeof(resp), 0)) > 0) {
    body.append(resp, static_cast<size_t>(nr));
  }
  close(fd);
  CPP_CHECK(body.find("200 OK") != std::string::npos);
  moved_srv.stop();
  CPP_CHECK(moved_srv.raw() == nullptr);
  return true;
}

bool test_edge_cases_empty_dim_zero_and_moved_from() {
  TempDir tmp;
  CPP_CHECK(tmp.valid());
  const uint32_t dim = 4U;
  std::vector<float> vecs = make_unit_vecs(16U, dim);
  std::vector<float> q(dim, 0.5f);

  /* Free functions: empty / dim == 0 / mismatch */
  CPP_CHECK_THROWS_STATUS(nbase::distance(NBASE_METRIC_EUCLIDEAN, {}, q), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance_scalar(NBASE_METRIC_EUCLIDEAN, q, {}), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      nbase::distance_batch(NBASE_METRIC_EUCLIDEAN, {}, vecs), NBASE_ERR_INVALID_ARG);
  CPP_CHECK(nbase::distance_batch(NBASE_METRIC_EUCLIDEAN, q, {}).empty());
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train({}, dim, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train(vecs, 0U, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(nbase::kmeans_train(vecs, dim, 0U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK(nbase::hybrid_rrf({}, {}, 5U).empty());

  /* Database: dim == 0, empty batches, moved-from */
  CPP_CHECK_THROWS_STATUS(nbase::Database::create(0U), NBASE_ERR_INVALID_ARG);
  nbase::Database db = nbase::Database::create(dim);
  db.add_batch({}, {}, dim);
  db.upsert_batch({}, {}, dim);
  CPP_CHECK(db.delete_batch({}) == 0U);
  std::vector<float> out_v;
  std::vector<bool> out_f;
  db.get_batch({}, dim, out_v, out_f);
  CPP_CHECK(out_v.empty() && out_f.empty());
  uint32_t ex = 99U;
  CPP_CHECK(db.contains_batch({}, &ex).empty() && ex == 0U);
  CPP_CHECK(db.search_batch({}, 0U, dim, 3U).empty());
  CPP_CHECK(db.search_radius_batch({}, 0U, dim, 1.0f, 3U).empty());
  CPP_CHECK(db.find_similar_batch({}, 3U).empty());
  CPP_CHECK(db.find_similar_radius_batch({}, 1.0f, 3U).empty());
  db.set_meta_batch({});
  CPP_CHECK(db.delete_meta_batch({}) == 0U);
  db.set_text_batch({}, {});
  std::vector<std::string> out_t;
  db.get_text_batch({}, out_t, out_f);
  CPP_CHECK(out_t.empty() && out_f.empty());
  CPP_CHECK(db.delete_text_batch({}) == 0U);
  CPP_CHECK(db.search_text_batch({}, 3U).empty());
  CPP_CHECK(db.search_hybrid_batch({}, dim, {}, 0U, 3U).empty());
  CPP_CHECK_THROWS_STATUS(db.search(std::vector<float>{}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search_radius(std::vector<float>{}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);

  nbase::Database db_moved(std::move(db));
  CPP_CHECK(db.raw() == nullptr && !db.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(db.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.count(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search(q, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search_batch({}, 0U, dim, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search_radius_batch({}, 0U, dim, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.find_similar_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search_text_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.search_hybrid_batch({}, dim, {}, 0U, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.rerank_mmr({}, 2U, 0.5f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.rerank_weighted({}, {}, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.extract_relationships(2U, 1.0f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.get_meta(1ULL, "tag"), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.foreach_meta(1ULL, count_meta_cb, &ex), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.get_all_meta(1ULL), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(db.query_meta(nullptr, 5U), NBASE_ERR_INVALID_ARG);
  db.reset();

  /* PartitionedDatabase: dim == 0, empty batches, moved-from */
  nbase_pdb_config_t pcfg = nbase_pdb_config_default(0U);
  CPP_CHECK_THROWS_STATUS(
      nbase::PartitionedDatabase::open(tmp.path() + "/pdb0", pcfg), NBASE_ERR_INVALID_ARG);
  pcfg = nbase_pdb_config_default(dim);
  nbase::PartitionedDatabase pdb = nbase::PartitionedDatabase::open(tmp.path() + "/pdb", pcfg);
  pdb.add_batch({}, {}, dim);
  pdb.upsert_batch({}, {}, dim);
  CPP_CHECK(pdb.delete_batch({}) == 0U);
  pdb.get_batch({}, dim, out_v, out_f);
  CPP_CHECK(out_v.empty() && out_f.empty());
  CPP_CHECK(pdb.contains_batch({}, &ex).empty() && ex == 0U);
  CPP_CHECK(pdb.search_batch({}, 0U, dim, 3U).empty());
  CPP_CHECK(pdb.search_radius_batch({}, 0U, dim, 1.0f, 3U).empty());
  CPP_CHECK(pdb.find_similar_batch({}, 3U).empty());
  CPP_CHECK(pdb.find_similar_radius_batch({}, 1.0f, 3U).empty());
  CPP_CHECK(pdb.search_text_batch({}, 3U).empty());
  CPP_CHECK(pdb.search_hybrid_batch({}, dim, {}, 0U, 3U).empty());
  CPP_CHECK_THROWS_STATUS(pdb.search(std::vector<float>{}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_radius(std::vector<float>{}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  nbase::PartitionedDatabase pdb_moved(std::move(pdb));
  CPP_CHECK(pdb.raw() == nullptr && !pdb.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(pdb.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_batch({}, 0U, dim, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_radius_batch({}, 0U, dim, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_text_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.search_hybrid_batch({}, dim, {}, 0U, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.rerank_mmr({}, 2U, 0.5f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.rerank_weighted({}, {}, 2U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.extract_relationships(2U, 1.0f), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.get_meta(1ULL, "grp"), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.foreach_meta(1ULL, count_meta_cb, &ex), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.get_all_meta(1ULL), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pdb.query_meta(nullptr, 5U), NBASE_ERR_INVALID_ARG);
  pdb.reset();

  /* ClusteredDatabase: dim == 0, empty batches, moved-from */
  CPP_CHECK_THROWS_STATUS(nbase::ClusteredDatabase::create(0U), NBASE_ERR_INVALID_ARG);
  nbase::ClusteredDatabase cl = nbase::ClusteredDatabase::create(dim);
  cl.add_batch({}, {}, dim);
  cl.upsert_batch({}, {}, dim);
  CPP_CHECK(cl.delete_batch({}) == 0U);
  cl.get_batch({}, dim, out_v, out_f);
  CPP_CHECK(out_v.empty() && out_f.empty());
  CPP_CHECK(cl.contains_batch({}, &ex).empty() && ex == 0U);
  CPP_CHECK(cl.search_batch({}, 0U, dim, 3U).empty());
  CPP_CHECK(cl.search_radius_batch({}, 0U, dim, 1.0f, 3U).empty());
  CPP_CHECK_THROWS_STATUS(cl.search(std::vector<float>{}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(cl.search_radius(std::vector<float>{}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  nbase::ClusteredDatabase cl_moved(std::move(cl));
  CPP_CHECK(cl.raw() == nullptr && !cl.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(cl.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(cl.search(q, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(cl.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  cl.reset();

  /* Lsh: dim == 0, empty batches, moved-from */
  nbase_lsh_config_t lcfg = nbase_lsh_config_default(0U);
  CPP_CHECK_THROWS_STATUS(nbase::Lsh::create(lcfg), NBASE_ERR_INVALID_ARG);
  lcfg = nbase_lsh_config_default(dim);
  nbase::Lsh lsh = nbase::Lsh::create(lcfg);
  lsh.add_batch({}, {}, dim);
  lsh.upsert_batch({}, {}, dim);
  CPP_CHECK(lsh.delete_batch({}) == 0U);
  lsh.get_batch({}, dim, out_v, out_f);
  CPP_CHECK(out_v.empty() && out_f.empty());
  CPP_CHECK(lsh.contains_batch({}, &ex).empty() && ex == 0U);
  CPP_CHECK(lsh.search_batch({}, 0U, dim, 3U).empty());
  CPP_CHECK(lsh.search_radius_batch({}, 0U, dim, 1.0f, 3U).empty());
  CPP_CHECK(lsh.find_similar_radius_batch({}, 1.0f, 3U).empty());
  CPP_CHECK_THROWS_STATUS(lsh.search(std::vector<float>{}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      lsh.search_filtered(std::vector<float>{}, 3U, 1U, filter_even_ids), NBASE_ERR_INVALID_ARG);
  nbase::Lsh lsh_moved(std::move(lsh));
  CPP_CHECK(lsh.raw() == nullptr && !lsh.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(lsh.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(lsh.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  lsh.reset();

  /* IvfPq: dim == 0, size mismatch guards, empty batches, moved-from */
  nbase_ivfpq_config_t icfg = nbase_ivfpq_config_default(0U, 2U, 2U);
  CPP_CHECK_THROWS_STATUS(nbase::IvfPq::train(icfg, vecs.data(), 16U), NBASE_ERR_INVALID_ARG);
  icfg = nbase_ivfpq_config_default(dim, 2U, 2U);
  icfg.num_centroids = 4U;
  icfg.max_iters = 4U;
  nbase::IvfPq ivf = nbase::IvfPq::train(icfg, vecs.data(), 16U);
  ivf.add({}, {});
  ivf.upsert_batch({}, {});
  CPP_CHECK(ivf.delete_batch({}) == 0U);
  CPP_CHECK(ivf.contains_batch({}, &ex).empty() && ex == 0U);
  ivf.reconstruct_batch({}, out_v, out_f);
  CPP_CHECK(out_v.empty() && out_f.empty());
  CPP_CHECK(ivf.search_batch({}, 0U, 3U).empty());
  CPP_CHECK(ivf.search_radius_batch({}, 0U, 1.0f, 3U).empty());
  CPP_CHECK(ivf.find_similar_batch({}, 3U).empty());
  CPP_CHECK(ivf.find_similar_radius_batch({}, 1.0f, 3U).empty());
  CPP_CHECK_THROWS_STATUS(ivf.add({}, {1.0f}), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.add({1ULL, 2ULL}, {1.0f, 2.0f}), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(ivf.search(std::vector<float>{}, 3U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(ivf.search(std::vector<float>{1.0f}, 3U), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      ivf.search_filtered(std::vector<float>{}, 3U, 2U, filter_even_ids),
      NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(
      ivf.search_filtered(std::vector<float>{1.0f}, 3U, 2U, filter_even_ids),
      NBASE_ERR_DIM_MISMATCH);
  nbase::IvfPq ivf_moved(std::move(ivf));
  CPP_CHECK(ivf.raw() == nullptr && !ivf.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(ivf.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.add({}, {}), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.search(q, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.reconstruct(1ULL), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.find_similar_radius_batch({}, 1.0f, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(ivf.search_batch({}, 0U, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      ivf.search_batch_filtered({}, 0U, 3U, 2U, filter_even_ids), NBASE_ERR_INVALID_ARG);
  ivf.reset();

  /* Bm25: empty batches, mismatch, moved-from */
  nbase::Bm25 bm = nbase::Bm25::create();
  bm.index_batch({}, {});
  CPP_CHECK_THROWS_STATUS(bm.index_batch({1ULL}, {}), NBASE_ERR_INVALID_ARG);
  bm.get_batch({}, out_t, out_f);
  CPP_CHECK(out_t.empty() && out_f.empty());
  CPP_CHECK(bm.contains_batch({}, &ex).empty() && ex == 0U);
  CPP_CHECK(bm.delete_batch({}) == 0U);
  CPP_CHECK(bm.search_batch({}, 3U).empty());
  CPP_CHECK(bm.search_batch_filtered({}, 3U, filter_even_ids).empty());
  nbase::Bm25 bm_moved(std::move(bm));
  CPP_CHECK(bm.raw() == nullptr && bm.doc_count() == 0ULL && !bm.contains(1ULL));
  CPP_CHECK_THROWS_STATUS(bm.stats(), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(bm.index(1ULL, "hi"), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(bm.search("hi", 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(bm.search_batch({}, 3U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(bm.search_batch_filtered({}, 3U, filter_even_ids), NBASE_ERR_INVALID_ARG);
  bm.reset();

  /* Sq8 / Bq / Pq: dim == 0, empty count == 0, moved-from */
  CPP_CHECK_THROWS_STATUS(nbase::Sq8::train(vecs.data(), 16U, 0U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(nbase::Sq8::train(vecs.data(), 0U, dim), NBASE_ERR_INVALID_ARG);
  nbase::Sq8 sq = nbase::Sq8::train(vecs.data(), 16U, dim);
  CPP_CHECK(sq.encode(nullptr, 0U).empty());
  CPP_CHECK(sq.decode(nullptr, 0U).empty());
  CPP_CHECK(sq.l2_sq_asymmetric_batch(q, std::vector<uint8_t>{}).empty());
  CPP_CHECK_THROWS_STATUS(
      sq.l2_sq_asymmetric_batch(std::vector<float>{}, std::vector<uint8_t>{}),
      NBASE_ERR_DIM_MISMATCH);
  std::vector<uint8_t> sq_q(dim, 0U);
  CPP_CHECK(sq.l2_sq_symmetric_batch(sq_q, std::vector<uint8_t>{}).empty());
  nbase::Sq8 sq_moved(std::move(sq));
  CPP_CHECK(sq.raw() == nullptr && sq.dim() == 0U);
  CPP_CHECK_THROWS_STATUS(sq.encode(nullptr, 0U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(
      sq.l2_sq_asymmetric_batch(q, std::vector<uint8_t>{}), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(sq.save(tmp.path() + "/moved.nbsq"), NBASE_ERR_INVALID_ARG);
  sq.reset();

  CPP_CHECK_THROWS_STATUS(nbase::Bq::train(vecs.data(), 16U, 0U), NBASE_ERR_INVALID_ARG);
  nbase::Bq bq = nbase::Bq::train(vecs.data(), 16U, dim);
  CPP_CHECK(bq.encode(nullptr, 0U).empty());
  std::vector<uint64_t> bq_q(bq.words_per_vec(), 0ULL);
  CPP_CHECK(bq.hamming_batch(bq_q, std::vector<uint64_t>{}).empty());
  nbase::Bq bq_moved(std::move(bq));
  CPP_CHECK(bq.raw() == nullptr && bq.dim() == 0U && bq.words_per_vec() == 0U);
  CPP_CHECK_THROWS_STATUS(bq.encode(nullptr, 0U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(bq.save(tmp.path() + "/moved.nbbq"), NBASE_ERR_INVALID_ARG);
  bq.reset();

  CPP_CHECK_THROWS_STATUS(
      nbase::Pq::train(vecs.data(), 16U, 0U, 2U, 4U, 4U, 1ULL), NBASE_ERR_INVALID_ARG);
  nbase::Pq pq = nbase::Pq::train(vecs.data(), 16U, dim, 2U, 4U, 4U, 1ULL);
  CPP_CHECK(pq.encode(nullptr, 0U).empty());
  CPP_CHECK(pq.decode(nullptr, 0U).empty());
  std::vector<float> lut = pq.build_lut(q);
  CPP_CHECK(pq.adc_distance_batch(lut, std::vector<uint8_t>{}).empty());
  nbase::Pq pq_moved(std::move(pq));
  CPP_CHECK(pq.raw() == nullptr && pq.dim() == 0U && pq.num_subvectors() == 0U);
  CPP_CHECK_THROWS_STATUS(pq.encode(nullptr, 0U), NBASE_ERR_INVALID_ARG);
  CPP_CHECK_THROWS_STATUS(pq.build_lut(q), NBASE_ERR_DIM_MISMATCH);
  CPP_CHECK_THROWS_STATUS(pq.save(tmp.path() + "/moved.nbq"), NBASE_ERR_INVALID_ARG);
  pq.reset();

  /* HttpServer: moved-from and invalid Database */
  nbase_http_config_t hcfg = nbase_http_config_default();
  CPP_CHECK_THROWS_STATUS(nbase::HttpServer::start(db, hcfg), NBASE_ERR_INVALID_ARG);
  nbase::HttpServer empty_srv;
  CPP_CHECK(empty_srv.raw() == nullptr && empty_srv.port() == 0U);
  empty_srv.stop();
  return true;
}

bool test_agent_memory_cpp_helpers() {
  nbase_config_t cfg = nbase_config_default(4U);
  cfg.metric = NBASE_METRIC_COSINE;
  nbase::Database db = nbase::Database::create(cfg);
  db.remember(9001ULL, {1.0f, 0.0f, 0.0f, 0.0f}, "Prefers pure C11", "pref", "copilot", 5, 3600);
  CPP_CHECK(db.get_text(9001ULL) == "Prefers pure C11");
  CPP_CHECK(db.get_meta(9001ULL, "kind").str == "agent_memory");
  CPP_CHECK(db.get_meta(9001ULL, "category").str == "pref");
  CPP_CHECK(db.get_meta(9001ULL, "agent_id").str == "copilot");
  CPP_CHECK(db.get_meta(9001ULL, "importance").i64 == 5);
  CPP_CHECK(db.get_meta(9001ULL, "ttl_sec").i64 == 3600);
  db.patch_memory(9001ULL, "Prefers pure C11 zero-dep");
  CPP_CHECK(db.get_text(9001ULL) == "Prefers pure C11 zero-dep");
  std::vector<uint64_t> dups =
      db.find_duplicate_memories({0.99f, 0.01f, 0.0f, 0.0f}, 0.08f, 3U);
  CPP_CHECK(dups.size() == 1U && dups[0] == 9001ULL);
  db.forget(9001ULL);
  CPP_CHECK(db.count() == 0U);
  return true;
}

void run_test(const char *name, bool (*fn)()) {
  ++g_cpp_tests_run;
  bool ok = false;
  try {
    ok = fn();
  } catch (const std::exception &e) {
    std::fprintf(stderr, "FAIL %s: uncaught exception: %s\n", name, e.what());
    ok = false;
  }
  if (ok) {
    std::printf("  [PASS] %s\n", name);
  } else {
    ++g_cpp_tests_failed;
    std::printf("  [FAIL] %s\n", name);
  }
}

}  // namespace

int main() {
  std::printf("libnbase %s C++17 RAII tests\n", nbase_version());
  run_test("test_error_and_distance_batch", test_error_and_distance_batch);
  run_test("test_database_raii_crud_search_meta_text_and_wal",
           test_database_raii_crud_search_meta_text_and_wal);
  run_test("test_partitioned_database", test_partitioned_database);
  run_test("test_partitioned_uint64_boundaries", test_partitioned_uint64_boundaries);
  run_test("test_clustered_database", test_clustered_database);
  run_test("test_ivfpq_and_lsh", test_ivfpq_and_lsh);
  run_test("test_quantizers_bm25_and_http_server", test_quantizers_bm25_and_http_server);
  run_test("test_edge_cases_empty_dim_zero_and_moved_from",
           test_edge_cases_empty_dim_zero_and_moved_from);
  run_test("test_agent_memory_cpp_helpers", test_agent_memory_cpp_helpers);
  std::printf("C++17 tests: %d run, %d failed\n", g_cpp_tests_run, g_cpp_tests_failed);
  return g_cpp_tests_failed == 0 ? 0 : 1;
}
