#include "test_common.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIKI_DIM 64U

typedef struct {
  uint64_t id;
  const char *title;
  const char *category;
  const char *lang;
  const char *text;
} wiki_doc_t;

static const wiki_doc_t g_wiki_docs[] = {
    {101ULL, "HNSW", "ai", "en",
     "Hierarchical Navigable Small World graph algorithm for approximate nearest neighbor vector search with logarithmic latency and high recall."},
    {102ULL, "Product Quantization", "ai", "en",
     "Product quantization compresses high dimensional vectors into compact subspace codes for fast IVF-PQ similarity search in memory."},
    {103ULL, "BM25", "ai", "en",
     "Okapi BM25 is a probabilistic ranking function used in full-text information retrieval based on term frequency and inverse document frequency."},
    {104ULL, "Reciprocal Rank Fusion", "ai", "en",
     "Reciprocal rank fusion merges ranked lists from dense vector retrieval and sparse BM25 keyword search into one hybrid score."},
    {105ULL, "PostgreSQL", "computing", "en",
     "PostgreSQL is an open source object-relational database supporting ACID transactions, SQL queries, MVCC concurrency, and extensible indexes."},
    {106ULL, "C11", "computing", "en",
     "C11 is an ISO standard for the C programming language introducing atomics, multithreading support, static assertions, and aligned allocation."},
    {107ULL, "CMake", "computing", "en",
     "CMake is a cross-platform build system generator for compiling C and C++ software across Linux, Windows MSVC, and macOS toolchains."},
    {108ULL, "GTK", "computing", "en",
     "GTK is a free open source cross-platform widget toolkit for creating native graphical desktop user interfaces on Linux."},
    {109ULL, "SHA-256", "cryptography", "en",
     "SHA-256 is a cryptographic hash function from the SHA-2 family producing a 256-bit digest used for integrity verification and signatures."},
    {110ULL, "TLS", "cryptography", "en",
     "Transport Layer Security encrypts network communication using asymmetric key exchange, digital certificates, and symmetric AEAD ciphers."},
    {111ULL, "Quantum Mechanics", "science", "en",
     "Quantum mechanics describes physical phenomena at atomic scales using wavefunctions, superposition, entanglement, and the Schrodinger equation."},
    {112ULL, "General Relativity", "science", "en",
     "Einstein general relativity explains gravitation as curvature of spacetime caused by mass and energy, predicting black holes and gravitational waves."},
    {113ULL, "CRISPR", "science", "en",
     "CRISPR Cas9 is a genome editing system allowing precise targeted modification of DNA sequences inside living cells."},
    {114ULL, "James Webb Space Telescope", "astronomy", "en",
     "The James Webb Space Telescope observes distant galaxies, exoplanet atmospheres, and star formation using infrared mirrors in space."},
    {115ULL, "Black Hole", "astronomy", "en",
     "A black hole is a region of spacetime where gravity prevents light from escaping beyond the event horizon."},
    {116ULL, "Solar System", "astronomy", "en",
     "The Solar System consists of the Sun and eight orbiting planets including Earth, Mars, Jupiter, Saturn, Uranus, and Neptune."},
    {117ULL, "Ha Noi", "vietnam", "vi",
     "Hà Nội là thủ đô của Việt Nam nằm bên bờ sông Hồng, nổi tiếng với Hồ Hoàn Kiếm, Văn Miếu và phố cổ nghìn năm văn hiến."},
    {118ULL, "Vinh Ha Long", "vietnam", "vi",
     "Vịnh Hạ Long ở tỉnh Quảng Ninh là di sản thiên nhiên thế giới với hàng nghìn đảo đá vôi kỳ vĩ trên vịnh Bắc Bộ."},
    {119ULL, "TP Ho Chi Minh", "vietnam", "vi",
     "Thành phố Hồ Chí Minh là trung tâm kinh tế lớn nhất Việt Nam nằm bên sông Sài Gòn với dân số năng động."},
    {120ULL, "Hue", "vietnam", "vi",
     "Cố đô Huế bên dòng sông Hương nổi tiếng với Đại Nội, các lăng tẩm triều Nguyễn và nhã nhạc cung đình."},
    {121ULL, "Hoi An", "vietnam", "vi",
     "Phố cổ Hội An tại Quảng Nam lưu giữ kiến trúc thương cảng cổ thế kỷ 17 với đèn lồng rực rỡ bên sông Thu Bồn."},
    {122ULL, "Pho", "vietnam", "vi",
     "Phở là món ăn truyền thống nổi tiếng của ẩm thực Việt Nam gồm bánh phở, nước dùng ninh xương, thịt bò hoặc gà và rau thơm."},
    {123ULL, "Printing Press", "history", "en",
     "Johannes Gutenberg invented the movable type printing press in Europe enabling rapid spread of books and scientific knowledge."},
    {124ULL, "Silk Road", "history", "en",
     "The Silk Road was an ancient network of Eurasian trade routes connecting East Asia, India, Persia, and the Mediterranean."},
    {125ULL, "Apollo 11", "history", "en",
     "Apollo 11 was the historic NASA spaceflight that landed the first humans Neil Armstrong and Buzz Aldrin on the Moon in 1969."},
    {126ULL, "Supply and Demand", "economics", "en",
     "Supply and demand models how competitive market prices balance producer quantity supplied with consumer quantity demanded."},
    {127ULL, "Inflation", "economics", "en",
     "Inflation measures the sustained rise in general price levels over time reducing the purchasing power of currency."},
    {128ULL, "SIMD AVX2", "computing", "en",
     "AVX2 extends x86 SIMD instruction sets with 256-bit integer and fused multiply-add vector operations for high throughput numerical code."},
    {129ULL, "SQLite", "computing", "en",
     "SQLite is an embedded serverless SQL database engine storing an entire relational database inside a single cross-platform file."},
    {130ULL, "HTTP/1.1", "computing", "en",
     "HTTP/1.1 is an application layer protocol supporting persistent connections, chunked transfer encoding, and RESTful JSON web APIs."},
    {131ULL, "Transformer Model", "ai", "en",
     "Transformer neural networks rely on self-attention mechanisms to generate contextual embeddings for language understanding and search."},
    {132ULL, "Write-Ahead Logging", "computing", "en",
     "Write-ahead logging ensures durability and crash recovery in databases by appending mutations sequentially to a log before checkpointing."},
};

static const uint32_t WIKI_COUNT = (uint32_t)(sizeof(g_wiki_docs) / sizeof(g_wiki_docs[0]));

/* Deterministic FNV-1a hashed bag-of-tokens dense embedding (L2 normalized). */
static uint64_t fnv1a_token(const char *s, size_t len) {
  uint64_t h = 14695981039346656037ULL;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c >= 'A' && c <= 'Z') {
      c = (unsigned char)(c - 'A' + 'a');
    }
    h ^= (uint64_t)c;
    h *= 1099511628211ULL;
  }
  return h;
}

static void wiki_embed_text(const char *title, const char *text, float out[WIKI_DIM]) {
  memset(out, 0, sizeof(float) * WIKI_DIM);
  const char *parts[2] = {title ? title : "", text ? text : ""};
  const float weights[2] = {2.0f, 1.0f};
  for (int p = 0; p < 2; p++) {
    const char *s = parts[p];
    size_t i = 0;
    while (s[i] != '\0') {
      while (s[i] != '\0' && (s[i] == ' ' || s[i] == ',' || s[i] == '.' || s[i] == '-' || s[i] == '/' || s[i] == '(' || s[i] == ')')) {
        i++;
      }
      size_t start = i;
      while (s[i] != '\0' && s[i] != ' ' && s[i] != ',' && s[i] != '.' && s[i] != '-' && s[i] != '/' && s[i] != '(' && s[i] != ')') {
        i++;
      }
      size_t len = i - start;
      if (len >= 2U) {
        uint64_t h = fnv1a_token(s + start, len);
        uint32_t bucket = (uint32_t)(h % WIKI_DIM);
        float sign = ((h >> 8) & 1ULL) ? 1.0f : -1.0f;
        out[bucket] += sign * weights[p];
      }
    }
  }
  double norm_sq = 0.0;
  for (uint32_t d = 0U; d < WIKI_DIM; d++) {
    norm_sq += (double)out[d] * (double)out[d];
  }
  double norm = sqrt(norm_sq);
  if (norm > 1e-12) {
    for (uint32_t d = 0U; d < WIKI_DIM; d++) {
      out[d] = (float)((double)out[d] / norm);
    }
  }
}

static nbase_db_t *wiki_build_db(float *out_vecs) {
  nbase_config_t cfg = nbase_config_default(WIKI_DIM);
  cfg.metric = NBASE_METRIC_COSINE;
  cfg.enable_hnsw = true;
  nbase_db_t *db = NULL;
  if (nbase_create(&cfg, &db) != NBASE_OK) {
    return NULL;
  }
  for (uint32_t i = 0U; i < WIKI_COUNT; i++) {
    float *v = out_vecs + (size_t)i * WIKI_DIM;
    wiki_embed_text(g_wiki_docs[i].title, g_wiki_docs[i].text, v);
    nbase_meta_field_t fields[3];
    fields[0].key = "title";
    fields[0].value.type = NBASE_META_STRING;
    fields[0].value.as.str = g_wiki_docs[i].title;
    fields[1].key = "category";
    fields[1].value.type = NBASE_META_STRING;
    fields[1].value.as.str = g_wiki_docs[i].category;
    fields[2].key = "lang";
    fields[2].value.type = NBASE_META_STRING;
    fields[2].value.as.str = g_wiki_docs[i].lang;
    if (nbase_add(db, g_wiki_docs[i].id, v, WIKI_DIM) != NBASE_OK ||
        nbase_set_text(db, g_wiki_docs[i].id, g_wiki_docs[i].text) != NBASE_OK ||
        nbase_set_meta(db, g_wiki_docs[i].id, fields, 3U) != NBASE_OK) {
      nbase_close(db);
      return NULL;
    }
  }
  return db;
}

static bool has_scored_id(const nbase_scored_id_t *res, uint32_t count, uint64_t id) {
  for (uint32_t i = 0U; i < count; i++) {
    if (res[i].id == id) return true;
  }
  return false;
}

static void test_wiki_bm25_english_and_vietnamese(void) {
  float vecs[32U * WIKI_DIM];
  nbase_db_t *db = wiki_build_db(vecs);
  ASSERT_TRUE(db != NULL);

  const struct {
    const char *query;
    uint64_t expected_id;
  } cases[] = {
      {"HNSW approximate nearest neighbor", 101ULL},
      {"PostgreSQL ACID relational", 105ULL},
      {"SHA-256 cryptographic hash digest", 109ULL},
      {"quantum mechanics Schrodinger", 111ULL},
      {"Hà Nội sông Hồng Hồ Hoàn Kiếm", 117ULL},
      {"Vịnh Hạ Long Quảng Ninh đá vôi", 118ULL},
      {"Phở bánh phở nước dùng Việt Nam", 122ULL},
      {"Write-ahead logging crash recovery", 132ULL},
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    nbase_scored_id_t res[5];
    uint32_t count = 0U;
    ASSERT_STATUS(nbase_search_text(db, cases[i].query, 5U, NULL, res, &count), NBASE_OK);
    ASSERT_TRUE(count >= 1U);
    ASSERT_EQ_U64(res[0].id, cases[i].expected_id);
  }

  nbase_close(db);
}

static void test_wiki_dense_vector_and_hybrid_rrf(void) {
  float vecs[32U * WIKI_DIM];
  nbase_db_t *db = wiki_build_db(vecs);
  ASSERT_TRUE(db != NULL);

  const struct {
    const char *title;
    const char *query;
    uint64_t expected_id;
  } cases[] = {
      {"HNSW", "approximate nearest neighbor vector graph search", 101ULL},
      {"James Webb", "infrared space telescope galaxies exoplanet", 114ULL},
      {"CRISPR", "genome editing DNA cells", 113ULL},
      {"Hue", "Cố đô Huế sông Hương Đại Nội triều Nguyễn", 120ULL},
      {"Transformer", "self-attention embeddings neural network", 131ULL},
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    float qvec[WIKI_DIM];
    wiki_embed_text(cases[i].title, cases[i].query, qvec);

    nbase_result_t vres[5];
    uint32_t vcnt = 0U;
    ASSERT_STATUS(nbase_search(db, qvec, WIKI_DIM, 5U, NULL, vres, &vcnt), NBASE_OK);
    ASSERT_TRUE(vcnt >= 1U);
    ASSERT_EQ_U64(vres[0].id, cases[i].expected_id);

    nbase_scored_id_t hres[5];
    uint32_t hcnt = 0U;
    ASSERT_STATUS(nbase_search_hybrid(db, qvec, WIKI_DIM, cases[i].query, 5U, 0.5f, 60.0f, NULL, hres, &hcnt), NBASE_OK);
    ASSERT_TRUE(hcnt >= 1U);
    ASSERT_EQ_U64(hres[0].id, cases[i].expected_id);
  }

  nbase_close(db);
}

static void test_wiki_filter_delete_and_persistence(void) {
  float vecs[32U * WIKI_DIM];
  nbase_db_t *db = wiki_build_db(vecs);
  ASSERT_TRUE(db != NULL);

  /* Filtered search: lang == "vi" */
  nbase_meta_cond_t cond;
  memset(&cond, 0, sizeof(cond));
  cond.key = "lang";
  cond.op = NBASE_OP_EQ;
  cond.value.type = NBASE_META_STRING;
  cond.value.as.str = "vi";
  nbase_meta_filter_t filter;
  filter.conds = &cond;
  filter.count = 1U;

  nbase_scored_id_t res[10];
  uint32_t count = 0U;
  ASSERT_STATUS(nbase_search_text(db, "Việt Nam sông", 10U, &filter, res, &count), NBASE_OK);
  ASSERT_TRUE(count >= 2U);
  ASSERT_TRUE(has_scored_id(res, count, 117ULL));
  ASSERT_TRUE(has_scored_id(res, count, 119ULL));
  for (uint32_t i = 0U; i < count; i++) {
    ASSERT_TRUE(res[i].id >= 117ULL && res[i].id <= 122ULL);
  }

  /* Save & reload persistence check */
  char dir[128];
  ASSERT_TRUE(test_make_tmpdir(dir, sizeof(dir)));
  ASSERT_STATUS(nbase_save(db, dir), NBASE_OK);
  nbase_close(db);

  nbase_db_t *reopened = NULL;
  ASSERT_STATUS(nbase_open(dir, &reopened), NBASE_OK);
  ASSERT_STATUS(nbase_search_text(reopened, "HNSW approximate nearest neighbor", 3U, NULL, res, &count), NBASE_OK);
  ASSERT_TRUE(count >= 1U && res[0].id == 101ULL);

  /* Delete removes article from search results */
  ASSERT_STATUS(nbase_delete(reopened, 101ULL), NBASE_OK);
  ASSERT_STATUS(nbase_search_text(reopened, "HNSW approximate nearest neighbor", 5U, NULL, res, &count), NBASE_OK);
  ASSERT_TRUE(!has_scored_id(res, count, 101ULL));

  nbase_close(reopened);
  test_rm_rf(dir);
}

static int cmp_dist_pair(const void *a, const void *b) {
  const nbase_result_t *ra = (const nbase_result_t *)a;
  const nbase_result_t *rb = (const nbase_result_t *)b;
  if (ra->distance < rb->distance) return -1;
  if (ra->distance > rb->distance) return 1;
  return (ra->id < rb->id) ? -1 : (ra->id > rb->id ? 1 : 0);
}

static void test_wiki_multi_precision_recall(void) {
  const uint32_t k = 5U;
  float vecs[32U * WIKI_DIM];
  nbase_db_t *db = wiki_build_db(vecs);
  ASSERT_TRUE(db != NULL);

  uint64_t ids[32];
  for (uint32_t i = 0U; i < WIKI_COUNT; i++) {
    ids[i] = g_wiki_docs[i].id;
  }

  /* Train SQ8 (8-bit scalar quantization) */
  nbase_sq8_t *sq8 = NULL;
  ASSERT_STATUS(nbase_sq8_train(vecs, WIKI_COUNT, WIKI_DIM, &sq8), NBASE_OK);
  uint8_t *sq8_codes = malloc((size_t)WIKI_COUNT * WIKI_DIM);
  ASSERT_TRUE(sq8_codes != NULL);
  ASSERT_STATUS(nbase_sq8_encode(sq8, vecs, WIKI_COUNT, sq8_codes), NBASE_OK);

  /* Train BQ (1-bit binary quantization) */
  nbase_bq_t *bq = NULL;
  ASSERT_STATUS(nbase_bq_train(vecs, WIKI_COUNT, WIKI_DIM, &bq), NBASE_OK);
  uint32_t bq_words = nbase_bq_words_per_vec(bq);
  uint64_t *bq_codes = malloc((size_t)WIKI_COUNT * (size_t)bq_words * sizeof(uint64_t));
  ASSERT_TRUE(bq_codes != NULL);
  ASSERT_STATUS(nbase_bq_encode(bq, vecs, WIKI_COUNT, bq_codes), NBASE_OK);

  /* Compare FP32 HNSW, SQ8, and BQ Recall@5 against exact brute-force L2/cosine ground truth */
  double sum_fp32 = 0.0;
  double sum_sq8 = 0.0;
  double sum_bq = 0.0;
  const uint32_t num_queries = 10U;

  for (uint32_t qi = 0U; qi < num_queries; qi++) {
    const float *q = vecs + (size_t)(qi * 3U) * WIKI_DIM;

    /* Ground truth exact cosine (equivalent to L2 on unit vectors) */
    nbase_result_t gt[5];
    uint32_t gt_cnt = 0U;
    test_brute_force(ids, vecs, NULL, WIKI_COUNT, WIKI_DIM, q, k, NBASE_METRIC_COSINE, NULL, NULL, gt, &gt_cnt);

    /* FP32 HNSW */
    nbase_result_t fp32_res[5];
    uint32_t fp32_cnt = 0U;
    ASSERT_STATUS(nbase_search(db, q, WIKI_DIM, k, NULL, fp32_res, &fp32_cnt), NBASE_OK);
    sum_fp32 += test_recall_at(fp32_res, fp32_cnt, gt, gt_cnt, k);

    /* SQ8 asymmetric L2 */
    nbase_result_t sq8_all[32];
    for (uint32_t j = 0U; j < WIKI_COUNT; j++) {
      sq8_all[j].id = ids[j];
      sq8_all[j].distance = nbase_sq8_l2_sq_asymmetric(sq8, q, sq8_codes + (size_t)j * WIKI_DIM);
    }
    qsort(sq8_all, WIKI_COUNT, sizeof(nbase_result_t), cmp_dist_pair);
    sum_sq8 += test_recall_at(sq8_all, k, gt, gt_cnt, k);

    /* BQ Hamming */
    uint64_t q_words[8] = {0};
    ASSERT_STATUS(nbase_bq_encode(bq, q, 1U, q_words), NBASE_OK);
    nbase_result_t bq_all[32];
    for (uint32_t j = 0U; j < WIKI_COUNT; j++) {
      bq_all[j].id = ids[j];
      bq_all[j].distance = (float)nbase_bq_hamming(q_words, bq_codes + (size_t)j * bq_words, bq_words);
    }
    qsort(bq_all, WIKI_COUNT, sizeof(nbase_result_t), cmp_dist_pair);
    sum_bq += test_recall_at(bq_all, k, gt, gt_cnt, k);
  }

  double recall_fp32 = sum_fp32 / (double)num_queries;
  double recall_sq8 = sum_sq8 / (double)num_queries;
  double recall_bq = sum_bq / (double)num_queries;

  printf("    [wiki multi-precision Recall@5] FP32=%.3f  SQ8=%.3f  BQ=%.3f\n",
         recall_fp32, recall_sq8, recall_bq);

  ASSERT_TRUE(recall_fp32 >= 0.90);
  ASSERT_TRUE(recall_sq8 >= 0.85);
  ASSERT_TRUE(recall_bq >= 0.40);
  ASSERT_TRUE(recall_fp32 >= recall_bq);

  free(bq_codes);
  nbase_bq_destroy(bq);
  free(sq8_codes);
  nbase_sq8_destroy(sq8);
  nbase_close(db);
}

static void test_multilingual_bm25_scripts(void) {
  static const struct {
    uint64_t id;
    const char *lang;
    const char *text;
  } docs[] = {
      {201ULL, "vi", "Thụy Điển nối với Đan Mạch bằng cầu Öresund ở phía Nam"},
      {202ULL, "vi", "Đà Nẵng là thành phố cảng biển hiện đại ở miền Trung Việt Nam"},
      {203ULL, "en", "Pure C11 Vector Database with HNSW and BM25 hybrid retrieval"},
      {204ULL, "fr", "Café résumé naïve à Montréal et recherche vectorielle sémantique"},
      {205ULL, "de", "Große Brücke über den Öresund verbindet Dänemark und Schweden"},
      {206ULL, "es", "España y América Latina comparten el idioma español"},
      {207ULL, "ru", "Москва и машинное обучение для быстрого поиска векторов"},
      {208ULL, "el", "Αθήνα και τεχνητή νοημοσύνη στην Ευρώπη"},
      {209ULL, "ja", "東京は日本の首都です。人工知能とベクトル検索の研究"},
      {210ULL, "zh", "人工智能搜索引擎支持向量检索与混合排序"},
      {211ULL, "ko", "서울은 대한민국의 수도이며 인공지능 중심지입니다"},
      {212ULL, "th", "กรุงเทพมหานคร เป็นเมืองหลวงของประเทศไทย"},
      {213ULL, "ar", "الذكاء الاصطناعي والبحث الدلالي في قواعد البيانات"},
      {214ULL, "vi", "Bộ Kế hoạch và Đầu tư quản lý nhà nước về thống kê và phát triển"},
      {215ULL, "vi", "California là một tiểu bang ven biển phía tây của Hoa Kỳ"},
  };
  static const struct {
    const char *query;
    uint64_t expected_id;
  } queries[] = {
      {"liên kết với đan mạch", 201ULL},
      {"đà nẵng", 202ULL},
      {"vector database", 203ULL},
      {"café montréal", 204ULL},
      {"dänemark schweden", 205ULL},
      {"españa español", 206ULL},
      {"москва обучение", 207ULL},
      {"αθήνα τεχνητή", 208ULL},
      {"東京", 209ULL},
      {"人工知能", 209ULL},
      {"搜索引擎", 210ULL},
      {"서울", 211ULL},
      {"ประเทศไทย", 212ULL},
      {"الذكاء", 213ULL},
  };

  nbase_bm25_t *bm = NULL;
  ASSERT_STATUS(nbase_bm25_create(1.5f, 0.75f, &bm), NBASE_OK);
  const size_t ndocs = sizeof(docs) / sizeof(docs[0]);
  for (size_t i = 0U; i < ndocs; i++) {
    ASSERT_STATUS(nbase_bm25_index(bm, docs[i].id, docs[i].text), NBASE_OK);
  }

  const size_t nq = sizeof(queries) / sizeof(queries[0]);
  uint32_t top1_ok = 0U;
  for (size_t i = 0U; i < nq; i++) {
    nbase_scored_id_t hits[3];
    uint32_t got = 0U;
    ASSERT_STATUS(nbase_bm25_search(bm, queries[i].query, 3U, hits, &got), NBASE_OK);
    ASSERT_TRUE(got >= 1U);
    if (hits[0].id == queries[i].expected_id) {
      top1_ok++;
    }
    ASSERT_EQ_U64(hits[0].id, queries[i].expected_id);
  }
  printf("    [multilingual BM25] Top-1 %u/%zu (VI/EN/FR/DE/ES/RU/EL/JA/ZH/KO/TH/AR)\n", top1_ok, nq);
  nbase_bm25_destroy(bm);
}

void test_wiki_search_run(void) {
  RUN_TEST(test_wiki_bm25_english_and_vietnamese);
  RUN_TEST(test_wiki_dense_vector_and_hybrid_rrf);
  RUN_TEST(test_wiki_filter_delete_and_persistence);
  RUN_TEST(test_wiki_multi_precision_recall);
  RUN_TEST(test_multilingual_bm25_scripts);
}
