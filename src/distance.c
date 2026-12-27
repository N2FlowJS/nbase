#include "nbase_internal.h"

#include <math.h>
#include <stdatomic.h>

#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define NBASE_HAS_X86_AVX2 1
#else
#define NBASE_HAS_X86_AVX2 0
#endif

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#define NBASE_HAS_ARM_NEON 1
#else
#define NBASE_HAS_ARM_NEON 0
#endif

static float squared_euclidean_scalar(const float *a, const float *b, uint32_t dim) {
  float sum = 0.0f;
  for (uint32_t i = 0; i < dim; i++) {
    float d = a[i] - b[i];
    sum += d * d;
  }
  return sum;
}

static float dot_scalar(const float *a, const float *b, uint32_t dim) {
  float sum = 0.0f;
  for (uint32_t i = 0; i < dim; i++) {
    sum += a[i] * b[i];
  }
  return sum;
}

static float cosine_scalar(const float *a, const float *b, uint32_t dim) {
  float dot = 0.0f;
  float norm_a = 0.0f;
  float norm_b = 0.0f;
  for (uint32_t i = 0; i < dim; i++) {
    float ai = a[i];
    float bi = b[i];
    dot += ai * bi;
    norm_a += ai * ai;
    norm_b += bi * bi;
  }
  float denom = sqrtf(norm_a) * sqrtf(norm_b);
  if (denom == 0.0f) {
    return 1.0f;
  }
  float sim = dot / denom;
  if (sim > 1.0f) {
    sim = 1.0f;
  } else if (sim < -1.0f) {
    sim = -1.0f;
  }
  return 1.0f - sim;
}

static float manhattan_scalar(const float *a, const float *b, uint32_t dim) {
  float sum = 0.0f;
  for (uint32_t i = 0; i < dim; i++) {
    sum += fabsf(a[i] - b[i]);
  }
  return sum;
}

static float chebyshev_scalar(const float *a, const float *b, uint32_t dim) {
  float max_diff = 0.0f;
  for (uint32_t i = 0; i < dim; i++) {
    float d = fabsf(a[i] - b[i]);
    if (d > max_diff) {
      max_diff = d;
    }
  }
  return max_diff;
}

static float hamming_scalar(const float *a, const float *b, uint32_t dim) {
  uint32_t count = 0;
  for (uint32_t i = 0; i < dim; i++) {
    if (a[i] != b[i]) {
      count++;
    }
  }
  return (float)count;
}

static float euclidean_scalar(const float *a, const float *b, uint32_t dim) {
  return sqrtf(squared_euclidean_scalar(a, b, dim));
}

static float inner_product_scalar(const float *a, const float *b, uint32_t dim) {
  return -dot_scalar(a, b, dim);
}

static nbase_dist_fn get_scalar_distance_fn(nbase_metric_t metric) {
  switch (metric) {
    case NBASE_METRIC_EUCLIDEAN:
      return euclidean_scalar;
    case NBASE_METRIC_SQUARED_EUCLIDEAN:
      return squared_euclidean_scalar;
    case NBASE_METRIC_COSINE:
      return cosine_scalar;
    case NBASE_METRIC_INNER_PRODUCT:
      return inner_product_scalar;
    case NBASE_METRIC_MANHATTAN:
      return manhattan_scalar;
    case NBASE_METRIC_CHEBYSHEV:
      return chebyshev_scalar;
    case NBASE_METRIC_HAMMING:
      return hamming_scalar;
    default:
      return euclidean_scalar;
  }
}

float nbase_distance_scalar(nbase_metric_t metric, const float *a, const float *b, uint32_t dim) {
  if (a == NULL || b == NULL) {
    return 0.0f;
  }
  return get_scalar_distance_fn(metric)(a, b, dim);
}

#if NBASE_HAS_X86_AVX2

static inline __attribute__((target("avx2,fma"))) float hsum256_ps(__m256 v) {
  __m128 lo = _mm256_castps256_ps128(v);
  __m128 hi = _mm256_extractf128_ps(v, 1);
  __m128 s = _mm_add_ps(lo, hi);
  __m128 shuf = _mm_movehdup_ps(s);
  s = _mm_add_ps(s, shuf);
  shuf = _mm_movehl_ps(shuf, s);
  s = _mm_add_ss(s, shuf);
  return _mm_cvtss_f32(s);
}

static inline __attribute__((target("avx2,fma"))) float hmax256_ps(__m256 v) {
  __m128 lo = _mm256_castps256_ps128(v);
  __m128 hi = _mm256_extractf128_ps(v, 1);
  __m128 m = _mm_max_ps(lo, hi);
  __m128 shuf = _mm_movehdup_ps(m);
  m = _mm_max_ps(m, shuf);
  shuf = _mm_movehl_ps(shuf, m);
  m = _mm_max_ss(m, shuf);
  return _mm_cvtss_f32(m);
}

static inline __attribute__((target("avx2"))) uint32_t hsum256_epi32(__m256i v) {
  __m128i lo = _mm256_castsi256_si128(v);
  __m128i hi = _mm256_extracti128_si256(v, 1);
  __m128i s = _mm_add_epi32(lo, hi);
  __m128i shuf = _mm_shuffle_epi32(s, _MM_SHUFFLE(1, 0, 3, 2));
  s = _mm_add_epi32(s, shuf);
  shuf = _mm_shuffle_epi32(s, _MM_SHUFFLE(2, 3, 0, 1));
  s = _mm_add_epi32(s, shuf);
  return (uint32_t)_mm_cvtsi128_si32(s);
}

static __attribute__((target("avx2,fma"))) float squared_euclidean_avx2(const float *a, const float *b, uint32_t dim) {
  __m256 acc = _mm256_setzero_ps();
  uint32_t i = 0;
  for (; i + 8U <= dim; i += 8U) {
    __m256 va = _mm256_loadu_ps(a + i);
    __m256 vb = _mm256_loadu_ps(b + i);
    __m256 d = _mm256_sub_ps(va, vb);
    acc = _mm256_fmadd_ps(d, d, acc);
  }
  float sum = hsum256_ps(acc);
  for (; i < dim; i++) {
    float d = a[i] - b[i];
    sum += d * d;
  }
  return sum;
}

static __attribute__((target("avx2,fma"))) float dot_avx2(const float *a, const float *b, uint32_t dim) {
  __m256 acc = _mm256_setzero_ps();
  uint32_t i = 0;
  for (; i + 8U <= dim; i += 8U) {
    __m256 va = _mm256_loadu_ps(a + i);
    __m256 vb = _mm256_loadu_ps(b + i);
    acc = _mm256_fmadd_ps(va, vb, acc);
  }
  float sum = hsum256_ps(acc);
  for (; i < dim; i++) {
    sum += a[i] * b[i];
  }
  return sum;
}

static __attribute__((target("avx2,fma"))) float cosine_avx2(const float *a, const float *b, uint32_t dim) {
  __m256 acc_dot = _mm256_setzero_ps();
  __m256 acc_na = _mm256_setzero_ps();
  __m256 acc_nb = _mm256_setzero_ps();
  uint32_t i = 0;
  for (; i + 8U <= dim; i += 8U) {
    __m256 va = _mm256_loadu_ps(a + i);
    __m256 vb = _mm256_loadu_ps(b + i);
    acc_dot = _mm256_fmadd_ps(va, vb, acc_dot);
    acc_na = _mm256_fmadd_ps(va, va, acc_na);
    acc_nb = _mm256_fmadd_ps(vb, vb, acc_nb);
  }
  float dot = hsum256_ps(acc_dot);
  float norm_a = hsum256_ps(acc_na);
  float norm_b = hsum256_ps(acc_nb);
  for (; i < dim; i++) {
    float ai = a[i];
    float bi = b[i];
    dot += ai * bi;
    norm_a += ai * ai;
    norm_b += bi * bi;
  }
  float denom = sqrtf(norm_a) * sqrtf(norm_b);
  if (denom == 0.0f) {
    return 1.0f;
  }
  float sim = dot / denom;
  if (sim > 1.0f) {
    sim = 1.0f;
  } else if (sim < -1.0f) {
    sim = -1.0f;
  }
  return 1.0f - sim;
}

static __attribute__((target("avx2,fma"))) float manhattan_avx2(const float *a, const float *b, uint32_t dim) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  __m256 acc = _mm256_setzero_ps();
  uint32_t i = 0;
  for (; i + 8U <= dim; i += 8U) {
    __m256 va = _mm256_loadu_ps(a + i);
    __m256 vb = _mm256_loadu_ps(b + i);
    __m256 d = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(va, vb));
    acc = _mm256_add_ps(acc, d);
  }
  float sum = hsum256_ps(acc);
  for (; i < dim; i++) {
    sum += fabsf(a[i] - b[i]);
  }
  return sum;
}

static __attribute__((target("avx2,fma"))) float chebyshev_avx2(const float *a, const float *b, uint32_t dim) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  __m256 vmax = _mm256_setzero_ps();
  uint32_t i = 0;
  for (; i + 8U <= dim; i += 8U) {
    __m256 va = _mm256_loadu_ps(a + i);
    __m256 vb = _mm256_loadu_ps(b + i);
    __m256 d = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(va, vb));
    vmax = _mm256_max_ps(vmax, d);
  }
  float max_diff = hmax256_ps(vmax);
  for (; i < dim; i++) {
    float d = fabsf(a[i] - b[i]);
    if (d > max_diff) {
      max_diff = d;
    }
  }
  return max_diff;
}

static __attribute__((target("avx2,fma"))) float hamming_avx2(const float *a, const float *b, uint32_t dim) {
  __m256i acc0 = _mm256_setzero_si256();
  __m256i acc1 = _mm256_setzero_si256();
  uint32_t i = 0U;
  for (; i + 16U <= dim; i += 16U) {
    __m256 c0 = _mm256_cmp_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), _CMP_NEQ_UQ);
    __m256 c1 = _mm256_cmp_ps(_mm256_loadu_ps(a + i + 8U), _mm256_loadu_ps(b + i + 8U), _CMP_NEQ_UQ);
    acc0 = _mm256_sub_epi32(acc0, _mm256_castps_si256(c0));
    acc1 = _mm256_sub_epi32(acc1, _mm256_castps_si256(c1));
  }
  __m256i acc = _mm256_add_epi32(acc0, acc1);
  for (; i + 8U <= dim; i += 8U) {
    __m256 c = _mm256_cmp_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), _CMP_NEQ_UQ);
    acc = _mm256_sub_epi32(acc, _mm256_castps_si256(c));
  }
  uint32_t count = hsum256_epi32(acc);
  for (; i < dim; i++) {
    if (a[i] != b[i]) {
      count++;
    }
  }
  return (float)count;
}

static __attribute__((target("avx2,fma"))) float euclidean_avx2(const float *a, const float *b, uint32_t dim) {
  return sqrtf(squared_euclidean_avx2(a, b, dim));
}

static __attribute__((target("avx2,fma"))) float inner_product_avx2(const float *a, const float *b, uint32_t dim) {
  return -dot_avx2(a, b, dim);
}

static __attribute__((target("avx2,fma"))) void squared_euclidean_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  if (dim == 8U) {
    const __m256 vq = _mm256_loadu_ps(query);
    for (uint32_t n = 0U; n < count; n++) {
      const float *v = vectors + (size_t)n * 8U;
      __m256 d = _mm256_sub_ps(vq, _mm256_loadu_ps(v));
      out_distances[n] = hsum256_ps(_mm256_mul_ps(d, d));
    }
    return;
  }
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    const float *v2 = vectors + (size_t)(n + 2U) * (size_t)dim;
    const float *v3 = vectors + (size_t)(n + 3U) * (size_t)dim;
    __m256 a0 = _mm256_setzero_ps();
    __m256 a1 = _mm256_setzero_ps();
    __m256 a2 = _mm256_setzero_ps();
    __m256 a3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 d0 = _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i));
      __m256 d1 = _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i));
      __m256 d2 = _mm256_sub_ps(vq, _mm256_loadu_ps(v2 + i));
      __m256 d3 = _mm256_sub_ps(vq, _mm256_loadu_ps(v3 + i));
      a0 = _mm256_fmadd_ps(d0, d0, a0);
      a1 = _mm256_fmadd_ps(d1, d1, a1);
      a2 = _mm256_fmadd_ps(d2, d2, a2);
      a3 = _mm256_fmadd_ps(d3, d3, a3);
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    float s2 = hsum256_ps(a2);
    float s3 = hsum256_ps(a3);
    for (; i < dim; i++) {
      float q = query[i];
      float d0 = q - v0[i];
      float d1 = q - v1[i];
      float d2 = q - v2[i];
      float d3 = q - v3[i];
      s0 += d0 * d0;
      s1 += d1 * d1;
      s2 += d2 * d2;
      s3 += d3 * d3;
    }
    out_distances[n] = s0;
    out_distances[n + 1U] = s1;
    out_distances[n + 2U] = s2;
    out_distances[n + 3U] = s3;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 d0 = _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i));
      __m256 d1 = _mm256_sub_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U));
      acc0 = _mm256_fmadd_ps(d0, d0, acc0);
      acc1 = _mm256_fmadd_ps(d1, d1, acc1);
    }
    __m256 acc = _mm256_add_ps(acc0, acc1);
    for (; i + 8U <= dim; i += 8U) {
      __m256 d = _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i));
      acc = _mm256_fmadd_ps(d, d, acc);
    }
    float sum = hsum256_ps(acc);
    for (; i < dim; i++) {
      float d = query[i] - v[i];
      sum += d * d;
    }
    out_distances[n] = sum;
  }
}

static __attribute__((target("avx2,fma"))) void euclidean_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  squared_euclidean_batch_avx2(query, vectors, count, dim, out_distances);
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = sqrtf(out_distances[n]);
  }
}

static __attribute__((target("avx2,fma"))) void inner_product_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  if (dim == 8U) {
    const __m256 vq = _mm256_loadu_ps(query);
    for (uint32_t n = 0U; n < count; n++) {
      const float *v = vectors + (size_t)n * 8U;
      out_distances[n] = -hsum256_ps(_mm256_mul_ps(vq, _mm256_loadu_ps(v)));
    }
    return;
  }
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    const float *v2 = vectors + (size_t)(n + 2U) * (size_t)dim;
    const float *v3 = vectors + (size_t)(n + 3U) * (size_t)dim;
    __m256 a0 = _mm256_setzero_ps();
    __m256 a1 = _mm256_setzero_ps();
    __m256 a2 = _mm256_setzero_ps();
    __m256 a3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      a0 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v0 + i), a0);
      a1 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v1 + i), a1);
      a2 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v2 + i), a2);
      a3 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v3 + i), a3);
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    float s2 = hsum256_ps(a2);
    float s3 = hsum256_ps(a3);
    for (; i < dim; i++) {
      float q = query[i];
      s0 += q * v0[i];
      s1 += q * v1[i];
      s2 += q * v2[i];
      s3 += q * v3[i];
    }
    out_distances[n] = -s0;
    out_distances[n + 1U] = -s1;
    out_distances[n + 2U] = -s2;
    out_distances[n + 3U] = -s3;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i), acc0);
      acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U), acc1);
    }
    __m256 acc = _mm256_add_ps(acc0, acc1);
    for (; i + 8U <= dim; i += 8U) {
      acc = _mm256_fmadd_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i), acc);
    }
    float sum = hsum256_ps(acc);
    for (; i < dim; i++) {
      sum += query[i] * v[i];
    }
    out_distances[n] = -sum;
  }
}

static inline float cosine_finish_val(float dot, float norm_a_sqrt, float norm_b) {
  float denom = norm_a_sqrt * sqrtf(norm_b);
  if (denom == 0.0f) {
    return 1.0f;
  }
  float sim = dot / denom;
  if (sim > 1.0f) {
    sim = 1.0f;
  } else if (sim < -1.0f) {
    sim = -1.0f;
  }
  return 1.0f - sim;
}

static __attribute__((target("avx2,fma"))) void cosine_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  float norm_a = dot_avx2(query, query, dim);
  float norm_a_sqrt = sqrtf(norm_a);
  if (norm_a_sqrt == 0.0f) {
    for (uint32_t n = 0U; n < count; n++) {
      out_distances[n] = 1.0f;
    }
    return;
  }
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    const float *v2 = vectors + (size_t)(n + 2U) * (size_t)dim;
    const float *v3 = vectors + (size_t)(n + 3U) * (size_t)dim;
    __m256 ad0 = _mm256_setzero_ps();
    __m256 ad1 = _mm256_setzero_ps();
    __m256 ad2 = _mm256_setzero_ps();
    __m256 ad3 = _mm256_setzero_ps();
    __m256 an0 = _mm256_setzero_ps();
    __m256 an1 = _mm256_setzero_ps();
    __m256 an2 = _mm256_setzero_ps();
    __m256 an3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 vv0 = _mm256_loadu_ps(v0 + i);
      __m256 vv1 = _mm256_loadu_ps(v1 + i);
      __m256 vv2 = _mm256_loadu_ps(v2 + i);
      __m256 vv3 = _mm256_loadu_ps(v3 + i);
      ad0 = _mm256_fmadd_ps(vq, vv0, ad0);
      ad1 = _mm256_fmadd_ps(vq, vv1, ad1);
      ad2 = _mm256_fmadd_ps(vq, vv2, ad2);
      ad3 = _mm256_fmadd_ps(vq, vv3, ad3);
      an0 = _mm256_fmadd_ps(vv0, vv0, an0);
      an1 = _mm256_fmadd_ps(vv1, vv1, an1);
      an2 = _mm256_fmadd_ps(vv2, vv2, an2);
      an3 = _mm256_fmadd_ps(vv3, vv3, an3);
    }
    float d0 = hsum256_ps(ad0);
    float d1 = hsum256_ps(ad1);
    float d2 = hsum256_ps(ad2);
    float d3 = hsum256_ps(ad3);
    float nb0 = hsum256_ps(an0);
    float nb1 = hsum256_ps(an1);
    float nb2 = hsum256_ps(an2);
    float nb3 = hsum256_ps(an3);
    for (; i < dim; i++) {
      float q = query[i];
      float x0 = v0[i];
      float x1 = v1[i];
      float x2 = v2[i];
      float x3 = v3[i];
      d0 += q * x0;
      d1 += q * x1;
      d2 += q * x2;
      d3 += q * x3;
      nb0 += x0 * x0;
      nb1 += x1 * x1;
      nb2 += x2 * x2;
      nb3 += x3 * x3;
    }
    out_distances[n] = cosine_finish_val(d0, norm_a_sqrt, nb0);
    out_distances[n + 1U] = cosine_finish_val(d1, norm_a_sqrt, nb1);
    out_distances[n + 2U] = cosine_finish_val(d2, norm_a_sqrt, nb2);
    out_distances[n + 3U] = cosine_finish_val(d3, norm_a_sqrt, nb3);
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    __m256 acc_dot0 = _mm256_setzero_ps();
    __m256 acc_dot1 = _mm256_setzero_ps();
    __m256 acc_nb0 = _mm256_setzero_ps();
    __m256 acc_nb1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 vq0 = _mm256_loadu_ps(query + i);
      __m256 vv0 = _mm256_loadu_ps(v + i);
      __m256 vq1 = _mm256_loadu_ps(query + i + 8U);
      __m256 vv1 = _mm256_loadu_ps(v + i + 8U);
      acc_dot0 = _mm256_fmadd_ps(vq0, vv0, acc_dot0);
      acc_dot1 = _mm256_fmadd_ps(vq1, vv1, acc_dot1);
      acc_nb0 = _mm256_fmadd_ps(vv0, vv0, acc_nb0);
      acc_nb1 = _mm256_fmadd_ps(vv1, vv1, acc_nb1);
    }
    __m256 acc_dot = _mm256_add_ps(acc_dot0, acc_dot1);
    __m256 acc_nb = _mm256_add_ps(acc_nb0, acc_nb1);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 vv = _mm256_loadu_ps(v + i);
      acc_dot = _mm256_fmadd_ps(vq, vv, acc_dot);
      acc_nb = _mm256_fmadd_ps(vv, vv, acc_nb);
    }
    float dot = hsum256_ps(acc_dot);
    float norm_b = hsum256_ps(acc_nb);
    for (; i < dim; i++) {
      float bi = v[i];
      dot += query[i] * bi;
      norm_b += bi * bi;
    }
    out_distances[n] = cosine_finish_val(dot, norm_a_sqrt, norm_b);
  }
}

static __attribute__((target("avx2,fma"))) void manhattan_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    __m256 a0a = _mm256_setzero_ps();
    __m256 a0b = _mm256_setzero_ps();
    __m256 a1a = _mm256_setzero_ps();
    __m256 a1b = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 q0 = _mm256_loadu_ps(query + i);
      __m256 q1 = _mm256_loadu_ps(query + i + 8U);
      __m256 d0a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v0 + i)));
      __m256 d0b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v0 + i + 8U)));
      __m256 d1a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v1 + i)));
      __m256 d1b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v1 + i + 8U)));
      a0a = _mm256_add_ps(a0a, d0a);
      a0b = _mm256_add_ps(a0b, d0b);
      a1a = _mm256_add_ps(a1a, d1a);
      a1b = _mm256_add_ps(a1b, d1b);
    }
    __m256 a0 = _mm256_add_ps(a0a, a0b);
    __m256 a1 = _mm256_add_ps(a1a, a1b);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      a0 = _mm256_add_ps(a0, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i))));
      a1 = _mm256_add_ps(a1, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i))));
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    for (; i < dim; i++) {
      float q = query[i];
      s0 += fabsf(q - v0[i]);
      s1 += fabsf(q - v1[i]);
    }
    out_distances[n] = s0;
    out_distances[n + 1U] = s1;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    __m256 aa = _mm256_setzero_ps();
    __m256 ab = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 d0 = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i)));
      __m256 d1 = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U)));
      aa = _mm256_add_ps(aa, d0);
      ab = _mm256_add_ps(ab, d1);
    }
    __m256 acc = _mm256_add_ps(aa, ab);
    for (; i + 8U <= dim; i += 8U) {
      acc = _mm256_add_ps(acc, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i))));
    }
    float s = hsum256_ps(acc);
    for (; i < dim; i++) {
      s += fabsf(query[i] - v[i]);
    }
    out_distances[n] = s;
  }
}

static __attribute__((target("avx2,fma"))) void chebyshev_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    __m256 m0a = _mm256_setzero_ps();
    __m256 m0b = _mm256_setzero_ps();
    __m256 m1a = _mm256_setzero_ps();
    __m256 m1b = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 q0 = _mm256_loadu_ps(query + i);
      __m256 q1 = _mm256_loadu_ps(query + i + 8U);
      __m256 d0a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v0 + i)));
      __m256 d0b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v0 + i + 8U)));
      __m256 d1a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v1 + i)));
      __m256 d1b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v1 + i + 8U)));
      m0a = _mm256_max_ps(m0a, d0a);
      m0b = _mm256_max_ps(m0b, d0b);
      m1a = _mm256_max_ps(m1a, d1a);
      m1b = _mm256_max_ps(m1b, d1b);
    }
    __m256 m0 = _mm256_max_ps(m0a, m0b);
    __m256 m1 = _mm256_max_ps(m1a, m1b);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      m0 = _mm256_max_ps(m0, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i))));
      m1 = _mm256_max_ps(m1, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i))));
    }
    float r0 = hmax256_ps(m0);
    float r1 = hmax256_ps(m1);
    for (; i < dim; i++) {
      float q = query[i];
      float d0 = fabsf(q - v0[i]);
      float d1 = fabsf(q - v1[i]);
      if (d0 > r0) {
        r0 = d0;
      }
      if (d1 > r1) {
        r1 = d1;
      }
    }
    out_distances[n] = r0;
    out_distances[n + 1U] = r1;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    __m256 ma = _mm256_setzero_ps();
    __m256 mb = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 d0 = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i)));
      __m256 d1 = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U)));
      ma = _mm256_max_ps(ma, d0);
      mb = _mm256_max_ps(mb, d1);
    }
    __m256 m = _mm256_max_ps(ma, mb);
    for (; i + 8U <= dim; i += 8U) {
      m = _mm256_max_ps(m, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i))));
    }
    float r = hmax256_ps(m);
    for (; i < dim; i++) {
      float d = fabsf(query[i] - v[i]);
      if (d > r) {
        r = d;
      }
    }
    out_distances[n] = r;
  }
}

static __attribute__((target("avx2,fma"))) void hamming_batch_avx2(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    const float *v0 = vectors + (size_t)n * (size_t)dim;
    const float *v1 = vectors + (size_t)(n + 1U) * (size_t)dim;
    __m256i acc00 = _mm256_setzero_si256();
    __m256i acc01 = _mm256_setzero_si256();
    __m256i acc10 = _mm256_setzero_si256();
    __m256i acc11 = _mm256_setzero_si256();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 vq0 = _mm256_loadu_ps(query + i);
      __m256 vq1 = _mm256_loadu_ps(query + i + 8U);
      __m256 c00 = _mm256_cmp_ps(vq0, _mm256_loadu_ps(v0 + i), _CMP_NEQ_UQ);
      __m256 c01 = _mm256_cmp_ps(vq1, _mm256_loadu_ps(v0 + i + 8U), _CMP_NEQ_UQ);
      __m256 c10 = _mm256_cmp_ps(vq0, _mm256_loadu_ps(v1 + i), _CMP_NEQ_UQ);
      __m256 c11 = _mm256_cmp_ps(vq1, _mm256_loadu_ps(v1 + i + 8U), _CMP_NEQ_UQ);
      acc00 = _mm256_sub_epi32(acc00, _mm256_castps_si256(c00));
      acc01 = _mm256_sub_epi32(acc01, _mm256_castps_si256(c01));
      acc10 = _mm256_sub_epi32(acc10, _mm256_castps_si256(c10));
      acc11 = _mm256_sub_epi32(acc11, _mm256_castps_si256(c11));
    }
    __m256i acc0 = _mm256_add_epi32(acc00, acc01);
    __m256i acc1 = _mm256_add_epi32(acc10, acc11);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      acc0 = _mm256_sub_epi32(
          acc0, _mm256_castps_si256(_mm256_cmp_ps(vq, _mm256_loadu_ps(v0 + i), _CMP_NEQ_UQ)));
      acc1 = _mm256_sub_epi32(
          acc1, _mm256_castps_si256(_mm256_cmp_ps(vq, _mm256_loadu_ps(v1 + i), _CMP_NEQ_UQ)));
    }
    uint32_t c0 = hsum256_epi32(acc0);
    uint32_t c1 = hsum256_epi32(acc1);
    for (; i < dim; i++) {
      float q = query[i];
      if (q != v0[i]) {
        c0++;
      }
      if (q != v1[i]) {
        c1++;
      }
    }
    out_distances[n] = (float)c0;
    out_distances[n + 1U] = (float)c1;
  }
  for (; n < count; n++) {
    out_distances[n] = hamming_avx2(query, vectors + (size_t)n * (size_t)dim, dim);
  }
}

static __attribute__((target("avx2,fma"))) void distance_batch_avx2(
    nbase_metric_t metric,
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  switch (metric) {
    case NBASE_METRIC_EUCLIDEAN:
      euclidean_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_SQUARED_EUCLIDEAN:
      squared_euclidean_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_COSINE:
      cosine_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_INNER_PRODUCT:
      inner_product_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_MANHATTAN:
      manhattan_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_CHEBYSHEV:
      chebyshev_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    case NBASE_METRIC_HAMMING:
      hamming_batch_avx2(query, vectors, count, dim, out_distances);
      break;
    default:
      euclidean_batch_avx2(query, vectors, count, dim, out_distances);
      break;
  }
}

static __attribute__((target("avx2,fma"))) void squared_euclidean_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    if (n + 8U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 4U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 5U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 6U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 7U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    const float *v2 = vectors + (size_t)slots[n + 2U] * (size_t)dim;
    const float *v3 = vectors + (size_t)slots[n + 3U] * (size_t)dim;
    __m256 a0 = _mm256_setzero_ps();
    __m256 a1 = _mm256_setzero_ps();
    __m256 a2 = _mm256_setzero_ps();
    __m256 a3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 d0 = _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i));
      __m256 d1 = _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i));
      __m256 d2 = _mm256_sub_ps(vq, _mm256_loadu_ps(v2 + i));
      __m256 d3 = _mm256_sub_ps(vq, _mm256_loadu_ps(v3 + i));
      a0 = _mm256_fmadd_ps(d0, d0, a0);
      a1 = _mm256_fmadd_ps(d1, d1, a1);
      a2 = _mm256_fmadd_ps(d2, d2, a2);
      a3 = _mm256_fmadd_ps(d3, d3, a3);
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    float s2 = hsum256_ps(a2);
    float s3 = hsum256_ps(a3);
    for (; i < dim; i++) {
      float q = query[i];
      float d0 = q - v0[i];
      float d1 = q - v1[i];
      float d2 = q - v2[i];
      float d3 = q - v3[i];
      s0 += d0 * d0;
      s1 += d1 * d1;
      s2 += d2 * d2;
      s3 += d3 * d3;
    }
    out_distances[n] = s0;
    out_distances[n + 1U] = s1;
    out_distances[n + 2U] = s2;
    out_distances[n + 3U] = s3;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)slots[n] * (size_t)dim;
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 d0 = _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i));
      __m256 d1 = _mm256_sub_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U));
      acc0 = _mm256_fmadd_ps(d0, d0, acc0);
      acc1 = _mm256_fmadd_ps(d1, d1, acc1);
    }
    __m256 acc = _mm256_add_ps(acc0, acc1);
    for (; i + 8U <= dim; i += 8U) {
      __m256 d = _mm256_sub_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i));
      acc = _mm256_fmadd_ps(d, d, acc);
    }
    float sum = hsum256_ps(acc);
    for (; i < dim; i++) {
      float d = query[i] - v[i];
      sum += d * d;
    }
    out_distances[n] = sum;
  }
}

static __attribute__((target("avx2,fma"))) void euclidean_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  squared_euclidean_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = sqrtf(out_distances[n]);
  }
}

static __attribute__((target("avx2,fma"))) void inner_product_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    if (n + 8U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 4U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 5U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 6U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 7U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    const float *v2 = vectors + (size_t)slots[n + 2U] * (size_t)dim;
    const float *v3 = vectors + (size_t)slots[n + 3U] * (size_t)dim;
    __m256 a0 = _mm256_setzero_ps();
    __m256 a1 = _mm256_setzero_ps();
    __m256 a2 = _mm256_setzero_ps();
    __m256 a3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      a0 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v0 + i), a0);
      a1 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v1 + i), a1);
      a2 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v2 + i), a2);
      a3 = _mm256_fmadd_ps(vq, _mm256_loadu_ps(v3 + i), a3);
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    float s2 = hsum256_ps(a2);
    float s3 = hsum256_ps(a3);
    for (; i < dim; i++) {
      float q = query[i];
      s0 += q * v0[i];
      s1 += q * v1[i];
      s2 += q * v2[i];
      s3 += q * v3[i];
    }
    out_distances[n] = -s0;
    out_distances[n + 1U] = -s1;
    out_distances[n + 2U] = -s2;
    out_distances[n + 3U] = -s3;
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)slots[n] * (size_t)dim;
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i), acc0);
      acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(query + i + 8U), _mm256_loadu_ps(v + i + 8U), acc1);
    }
    __m256 acc = _mm256_add_ps(acc0, acc1);
    for (; i + 8U <= dim; i += 8U) {
      acc = _mm256_fmadd_ps(_mm256_loadu_ps(query + i), _mm256_loadu_ps(v + i), acc);
    }
    float sum = hsum256_ps(acc);
    for (; i < dim; i++) {
      sum += query[i] * v[i];
    }
    out_distances[n] = -sum;
  }
}

static __attribute__((target("avx2,fma"))) void cosine_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  float norm_a = dot_avx2(query, query, dim);
  float norm_a_sqrt = sqrtf(norm_a);
  if (norm_a_sqrt == 0.0f) {
    for (uint32_t n = 0U; n < count; n++) {
      out_distances[n] = 1.0f;
    }
    return;
  }
  uint32_t n = 0U;
  for (; n + 4U <= count; n += 4U) {
    if (n + 8U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 4U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 5U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 6U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 7U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    const float *v2 = vectors + (size_t)slots[n + 2U] * (size_t)dim;
    const float *v3 = vectors + (size_t)slots[n + 3U] * (size_t)dim;
    __m256 ad0 = _mm256_setzero_ps();
    __m256 ad1 = _mm256_setzero_ps();
    __m256 ad2 = _mm256_setzero_ps();
    __m256 ad3 = _mm256_setzero_ps();
    __m256 an0 = _mm256_setzero_ps();
    __m256 an1 = _mm256_setzero_ps();
    __m256 an2 = _mm256_setzero_ps();
    __m256 an3 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 vv0 = _mm256_loadu_ps(v0 + i);
      __m256 vv1 = _mm256_loadu_ps(v1 + i);
      __m256 vv2 = _mm256_loadu_ps(v2 + i);
      __m256 vv3 = _mm256_loadu_ps(v3 + i);
      ad0 = _mm256_fmadd_ps(vq, vv0, ad0);
      ad1 = _mm256_fmadd_ps(vq, vv1, ad1);
      ad2 = _mm256_fmadd_ps(vq, vv2, ad2);
      ad3 = _mm256_fmadd_ps(vq, vv3, ad3);
      an0 = _mm256_fmadd_ps(vv0, vv0, an0);
      an1 = _mm256_fmadd_ps(vv1, vv1, an1);
      an2 = _mm256_fmadd_ps(vv2, vv2, an2);
      an3 = _mm256_fmadd_ps(vv3, vv3, an3);
    }
    float d0 = hsum256_ps(ad0);
    float d1 = hsum256_ps(ad1);
    float d2 = hsum256_ps(ad2);
    float d3 = hsum256_ps(ad3);
    float nb0 = hsum256_ps(an0);
    float nb1 = hsum256_ps(an1);
    float nb2 = hsum256_ps(an2);
    float nb3 = hsum256_ps(an3);
    for (; i < dim; i++) {
      float q = query[i];
      float x0 = v0[i];
      float x1 = v1[i];
      float x2 = v2[i];
      float x3 = v3[i];
      d0 += q * x0;
      d1 += q * x1;
      d2 += q * x2;
      d3 += q * x3;
      nb0 += x0 * x0;
      nb1 += x1 * x1;
      nb2 += x2 * x2;
      nb3 += x3 * x3;
    }
    out_distances[n] = cosine_finish_val(d0, norm_a_sqrt, nb0);
    out_distances[n + 1U] = cosine_finish_val(d1, norm_a_sqrt, nb1);
    out_distances[n + 2U] = cosine_finish_val(d2, norm_a_sqrt, nb2);
    out_distances[n + 3U] = cosine_finish_val(d3, norm_a_sqrt, nb3);
  }
  for (; n < count; n++) {
    const float *v = vectors + (size_t)slots[n] * (size_t)dim;
    __m256 acc_dot0 = _mm256_setzero_ps();
    __m256 acc_dot1 = _mm256_setzero_ps();
    __m256 acc_nb0 = _mm256_setzero_ps();
    __m256 acc_nb1 = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 vq0 = _mm256_loadu_ps(query + i);
      __m256 vv0 = _mm256_loadu_ps(v + i);
      __m256 vq1 = _mm256_loadu_ps(query + i + 8U);
      __m256 vv1 = _mm256_loadu_ps(v + i + 8U);
      acc_dot0 = _mm256_fmadd_ps(vq0, vv0, acc_dot0);
      acc_dot1 = _mm256_fmadd_ps(vq1, vv1, acc_dot1);
      acc_nb0 = _mm256_fmadd_ps(vv0, vv0, acc_nb0);
      acc_nb1 = _mm256_fmadd_ps(vv1, vv1, acc_nb1);
    }
    __m256 acc_dot = _mm256_add_ps(acc_dot0, acc_dot1);
    __m256 acc_nb = _mm256_add_ps(acc_nb0, acc_nb1);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      __m256 vv = _mm256_loadu_ps(v + i);
      acc_dot = _mm256_fmadd_ps(vq, vv, acc_dot);
      acc_nb = _mm256_fmadd_ps(vv, vv, acc_nb);
    }
    float dot = hsum256_ps(acc_dot);
    float norm_b = hsum256_ps(acc_nb);
    for (; i < dim; i++) {
      float bi = v[i];
      dot += query[i] * bi;
      norm_b += bi * bi;
    }
    out_distances[n] = cosine_finish_val(dot, norm_a_sqrt, norm_b);
  }
}

static __attribute__((target("avx2,fma"))) void manhattan_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    if (n + 4U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 2U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 3U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    __m256 a0a = _mm256_setzero_ps();
    __m256 a0b = _mm256_setzero_ps();
    __m256 a1a = _mm256_setzero_ps();
    __m256 a1b = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 q0 = _mm256_loadu_ps(query + i);
      __m256 q1 = _mm256_loadu_ps(query + i + 8U);
      __m256 d0a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v0 + i)));
      __m256 d0b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v0 + i + 8U)));
      __m256 d1a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v1 + i)));
      __m256 d1b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v1 + i + 8U)));
      a0a = _mm256_add_ps(a0a, d0a);
      a0b = _mm256_add_ps(a0b, d0b);
      a1a = _mm256_add_ps(a1a, d1a);
      a1b = _mm256_add_ps(a1b, d1b);
    }
    __m256 a0 = _mm256_add_ps(a0a, a0b);
    __m256 a1 = _mm256_add_ps(a1a, a1b);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      a0 = _mm256_add_ps(a0, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i))));
      a1 = _mm256_add_ps(a1, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i))));
    }
    float s0 = hsum256_ps(a0);
    float s1 = hsum256_ps(a1);
    for (; i < dim; i++) {
      float q = query[i];
      s0 += fabsf(q - v0[i]);
      s1 += fabsf(q - v1[i]);
    }
    out_distances[n] = s0;
    out_distances[n + 1U] = s1;
  }
  for (; n < count; n++) {
    out_distances[n] = manhattan_avx2(query, vectors + (size_t)slots[n] * (size_t)dim, dim);
  }
}

static __attribute__((target("avx2,fma"))) void chebyshev_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  const __m256 sign_mask = _mm256_set1_ps(-0.0f);
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    if (n + 4U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 2U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 3U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    __m256 m0a = _mm256_setzero_ps();
    __m256 m0b = _mm256_setzero_ps();
    __m256 m1a = _mm256_setzero_ps();
    __m256 m1b = _mm256_setzero_ps();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 q0 = _mm256_loadu_ps(query + i);
      __m256 q1 = _mm256_loadu_ps(query + i + 8U);
      __m256 d0a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v0 + i)));
      __m256 d0b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v0 + i + 8U)));
      __m256 d1a = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q0, _mm256_loadu_ps(v1 + i)));
      __m256 d1b = _mm256_andnot_ps(sign_mask, _mm256_sub_ps(q1, _mm256_loadu_ps(v1 + i + 8U)));
      m0a = _mm256_max_ps(m0a, d0a);
      m0b = _mm256_max_ps(m0b, d0b);
      m1a = _mm256_max_ps(m1a, d1a);
      m1b = _mm256_max_ps(m1b, d1b);
    }
    __m256 m0 = _mm256_max_ps(m0a, m0b);
    __m256 m1 = _mm256_max_ps(m1a, m1b);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      m0 = _mm256_max_ps(m0, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v0 + i))));
      m1 = _mm256_max_ps(m1, _mm256_andnot_ps(sign_mask, _mm256_sub_ps(vq, _mm256_loadu_ps(v1 + i))));
    }
    float r0 = hmax256_ps(m0);
    float r1 = hmax256_ps(m1);
    for (; i < dim; i++) {
      float q = query[i];
      float d0 = fabsf(q - v0[i]);
      float d1 = fabsf(q - v1[i]);
      if (d0 > r0) {
        r0 = d0;
      }
      if (d1 > r1) {
        r1 = d1;
      }
    }
    out_distances[n] = r0;
    out_distances[n + 1U] = r1;
  }
  for (; n < count; n++) {
    out_distances[n] = chebyshev_avx2(query, vectors + (size_t)slots[n] * (size_t)dim, dim);
  }
}

static __attribute__((target("avx2,fma"))) void hamming_indexed_batch_avx2(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  uint32_t n = 0U;
  for (; n + 2U <= count; n += 2U) {
    if (n + 4U <= count) {
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 2U] * (size_t)dim), _MM_HINT_T0);
      _mm_prefetch((const char *)(vectors + (size_t)slots[n + 3U] * (size_t)dim), _MM_HINT_T0);
    }
    const float *v0 = vectors + (size_t)slots[n] * (size_t)dim;
    const float *v1 = vectors + (size_t)slots[n + 1U] * (size_t)dim;
    __m256i acc00 = _mm256_setzero_si256();
    __m256i acc01 = _mm256_setzero_si256();
    __m256i acc10 = _mm256_setzero_si256();
    __m256i acc11 = _mm256_setzero_si256();
    uint32_t i = 0U;
    for (; i + 16U <= dim; i += 16U) {
      __m256 vq0 = _mm256_loadu_ps(query + i);
      __m256 vq1 = _mm256_loadu_ps(query + i + 8U);
      __m256 c00 = _mm256_cmp_ps(vq0, _mm256_loadu_ps(v0 + i), _CMP_NEQ_UQ);
      __m256 c01 = _mm256_cmp_ps(vq1, _mm256_loadu_ps(v0 + i + 8U), _CMP_NEQ_UQ);
      __m256 c10 = _mm256_cmp_ps(vq0, _mm256_loadu_ps(v1 + i), _CMP_NEQ_UQ);
      __m256 c11 = _mm256_cmp_ps(vq1, _mm256_loadu_ps(v1 + i + 8U), _CMP_NEQ_UQ);
      acc00 = _mm256_sub_epi32(acc00, _mm256_castps_si256(c00));
      acc01 = _mm256_sub_epi32(acc01, _mm256_castps_si256(c01));
      acc10 = _mm256_sub_epi32(acc10, _mm256_castps_si256(c10));
      acc11 = _mm256_sub_epi32(acc11, _mm256_castps_si256(c11));
    }
    __m256i acc0 = _mm256_add_epi32(acc00, acc01);
    __m256i acc1 = _mm256_add_epi32(acc10, acc11);
    for (; i + 8U <= dim; i += 8U) {
      __m256 vq = _mm256_loadu_ps(query + i);
      acc0 = _mm256_sub_epi32(
          acc0, _mm256_castps_si256(_mm256_cmp_ps(vq, _mm256_loadu_ps(v0 + i), _CMP_NEQ_UQ)));
      acc1 = _mm256_sub_epi32(
          acc1, _mm256_castps_si256(_mm256_cmp_ps(vq, _mm256_loadu_ps(v1 + i), _CMP_NEQ_UQ)));
    }
    uint32_t c0 = hsum256_epi32(acc0);
    uint32_t c1 = hsum256_epi32(acc1);
    for (; i < dim; i++) {
      float q = query[i];
      if (q != v0[i]) {
        c0++;
      }
      if (q != v1[i]) {
        c1++;
      }
    }
    out_distances[n] = (float)c0;
    out_distances[n + 1U] = (float)c1;
  }
  for (; n < count; n++) {
    out_distances[n] = hamming_avx2(query, vectors + (size_t)slots[n] * (size_t)dim, dim);
  }
}

static __attribute__((target("avx2,fma"))) void distance_indexed_batch_avx2(
    nbase_metric_t metric,
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  switch (metric) {
    case NBASE_METRIC_EUCLIDEAN:
      euclidean_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_SQUARED_EUCLIDEAN:
      squared_euclidean_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_COSINE:
      cosine_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_INNER_PRODUCT:
      inner_product_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_MANHATTAN:
      manhattan_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_CHEBYSHEV:
      chebyshev_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    case NBASE_METRIC_HAMMING:
      hamming_indexed_batch_avx2(query, vectors, slots, count, dim, out_distances);
      return;
    default:
      break;
  }
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = nbase_distance_scalar(metric, query, vectors + (size_t)slots[n] * (size_t)dim, dim);
  }
}

static int detect_avx2_fma(void) {
  static atomic_int cached = -1;
  int val = atomic_load_explicit(&cached, memory_order_acquire);
  if (val >= 0) {
    return val;
  }
  int supported = (__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) ? 1 : 0;
  atomic_store_explicit(&cached, supported, memory_order_release);
  return supported;
}

#endif /* NBASE_HAS_X86_AVX2 */

#if NBASE_HAS_ARM_NEON

static float squared_euclidean_neon(const float *a, const float *b, uint32_t dim) {
  float32x4_t acc = vdupq_n_f32(0.0f);
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    float32x4_t d = vsubq_f32(va, vb);
    acc = vmlaq_f32(acc, d, d);
  }
  float sum = vaddvq_f32(acc);
  for (; i < dim; i++) {
    float d = a[i] - b[i];
    sum += d * d;
  }
  return sum;
}

static float dot_neon(const float *a, const float *b, uint32_t dim) {
  float32x4_t acc = vdupq_n_f32(0.0f);
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    acc = vmlaq_f32(acc, va, vb);
  }
  float sum = vaddvq_f32(acc);
  for (; i < dim; i++) {
    sum += a[i] * b[i];
  }
  return sum;
}

static float cosine_neon(const float *a, const float *b, uint32_t dim) {
  float32x4_t acc_dot = vdupq_n_f32(0.0f);
  float32x4_t acc_na = vdupq_n_f32(0.0f);
  float32x4_t acc_nb = vdupq_n_f32(0.0f);
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    acc_dot = vmlaq_f32(acc_dot, va, vb);
    acc_na = vmlaq_f32(acc_na, va, va);
    acc_nb = vmlaq_f32(acc_nb, vb, vb);
  }
  float dot = vaddvq_f32(acc_dot);
  float norm_a = vaddvq_f32(acc_na);
  float norm_b = vaddvq_f32(acc_nb);
  for (; i < dim; i++) {
    float ai = a[i];
    float bi = b[i];
    dot += ai * bi;
    norm_a += ai * ai;
    norm_b += bi * bi;
  }
  float denom = sqrtf(norm_a) * sqrtf(norm_b);
  if (denom == 0.0f) {
    return 1.0f;
  }
  float sim = dot / denom;
  if (sim > 1.0f) {
    sim = 1.0f;
  } else if (sim < -1.0f) {
    sim = -1.0f;
  }
  return 1.0f - sim;
}

static float manhattan_neon(const float *a, const float *b, uint32_t dim) {
  float32x4_t acc = vdupq_n_f32(0.0f);
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    acc = vaddq_f32(acc, vabdq_f32(va, vb));
  }
  float sum = vaddvq_f32(acc);
  for (; i < dim; i++) {
    sum += fabsf(a[i] - b[i]);
  }
  return sum;
}

static float chebyshev_neon(const float *a, const float *b, uint32_t dim) {
  float32x4_t vmax = vdupq_n_f32(0.0f);
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    vmax = vmaxq_f32(vmax, vabdq_f32(va, vb));
  }
  float max_diff = vmaxvq_f32(vmax);
  for (; i < dim; i++) {
    float d = fabsf(a[i] - b[i]);
    if (d > max_diff) {
      max_diff = d;
    }
  }
  return max_diff;
}

static float hamming_neon(const float *a, const float *b, uint32_t dim) {
  uint32_t count = 0;
  uint32_t i = 0;
  for (; i + 4U <= dim; i += 4U) {
    float32x4_t va = vld1q_f32(a + i);
    float32x4_t vb = vld1q_f32(b + i);
    uint32x4_t eq = vceqq_f32(va, vb);
    uint32_t lanes[4];
    vst1q_u32(lanes, eq);
    count += (lanes[0] == 0U) + (lanes[1] == 0U) + (lanes[2] == 0U) + (lanes[3] == 0U);
  }
  for (; i < dim; i++) {
    if (a[i] != b[i]) {
      count++;
    }
  }
  return (float)count;
}

static float euclidean_neon(const float *a, const float *b, uint32_t dim) {
  return sqrtf(squared_euclidean_neon(a, b, dim));
}

static float inner_product_neon(const float *a, const float *b, uint32_t dim) {
  return -dot_neon(a, b, dim);
}

static void cosine_batch_neon(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  float norm_a_sqrt = sqrtf(dot_neon(query, query, dim));
  if (norm_a_sqrt == 0.0f) {
    for (uint32_t n = 0U; n < count; n++) {
      out_distances[n] = 1.0f;
    }
    return;
  }
  for (uint32_t n = 0U; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    float32x4_t acc_dot = vdupq_n_f32(0.0f);
    float32x4_t acc_nb = vdupq_n_f32(0.0f);
    uint32_t i = 0U;
    for (; i + 4U <= dim; i += 4U) {
      float32x4_t vq = vld1q_f32(query + i);
      float32x4_t vv = vld1q_f32(v + i);
      acc_dot = vmlaq_f32(acc_dot, vq, vv);
      acc_nb = vmlaq_f32(acc_nb, vv, vv);
    }
    float dot = vaddvq_f32(acc_dot);
    float norm_b = vaddvq_f32(acc_nb);
    for (; i < dim; i++) {
      float bi = v[i];
      dot += query[i] * bi;
      norm_b += bi * bi;
    }
    float denom = norm_a_sqrt * sqrtf(norm_b);
    if (denom == 0.0f) {
      out_distances[n] = 1.0f;
    } else {
      float sim = dot / denom;
      if (sim > 1.0f) {
        sim = 1.0f;
      } else if (sim < -1.0f) {
        sim = -1.0f;
      }
      out_distances[n] = 1.0f - sim;
    }
  }
}

static void distance_batch_neon(
    nbase_metric_t metric,
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  if (metric == NBASE_METRIC_COSINE) {
    cosine_batch_neon(query, vectors, count, dim, out_distances);
    return;
  }
  nbase_dist_fn fn = euclidean_neon;
  switch (metric) {
    case NBASE_METRIC_EUCLIDEAN:
      fn = euclidean_neon;
      break;
    case NBASE_METRIC_SQUARED_EUCLIDEAN:
      fn = squared_euclidean_neon;
      break;
    case NBASE_METRIC_INNER_PRODUCT:
      fn = inner_product_neon;
      break;
    case NBASE_METRIC_MANHATTAN:
      fn = manhattan_neon;
      break;
    case NBASE_METRIC_CHEBYSHEV:
      fn = chebyshev_neon;
      break;
    case NBASE_METRIC_HAMMING:
      fn = hamming_neon;
      break;
    default:
      fn = euclidean_neon;
      break;
  }
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = fn(query, vectors + (size_t)n * (size_t)dim, dim);
  }
}

#endif /* NBASE_HAS_ARM_NEON */

const char *nbase_simd_backend(void) {
#if NBASE_HAS_X86_AVX2
  if (detect_avx2_fma() != 0) {
    return "avx2+fma";
  }
#elif NBASE_HAS_ARM_NEON
  return "neon";
#endif
  return "scalar";
}

bool nbase_cpu_has_avx2_fma(void) {
#if NBASE_HAS_X86_AVX2
  return detect_avx2_fma() != 0;
#else
  return false;
#endif
}

nbase_dist_fn nbase_get_distance_fn(nbase_metric_t metric) {
#if NBASE_HAS_X86_AVX2
  if (detect_avx2_fma() != 0) {
    switch (metric) {
      case NBASE_METRIC_EUCLIDEAN:
        return euclidean_avx2;
      case NBASE_METRIC_SQUARED_EUCLIDEAN:
        return squared_euclidean_avx2;
      case NBASE_METRIC_COSINE:
        return cosine_avx2;
      case NBASE_METRIC_INNER_PRODUCT:
        return inner_product_avx2;
      case NBASE_METRIC_MANHATTAN:
        return manhattan_avx2;
      case NBASE_METRIC_CHEBYSHEV:
        return chebyshev_avx2;
      case NBASE_METRIC_HAMMING:
        return hamming_avx2;
      default:
        return euclidean_avx2;
    }
  }
#elif NBASE_HAS_ARM_NEON
  switch (metric) {
    case NBASE_METRIC_EUCLIDEAN:
      return euclidean_neon;
    case NBASE_METRIC_SQUARED_EUCLIDEAN:
      return squared_euclidean_neon;
    case NBASE_METRIC_COSINE:
      return cosine_neon;
    case NBASE_METRIC_INNER_PRODUCT:
      return inner_product_neon;
    case NBASE_METRIC_MANHATTAN:
      return manhattan_neon;
    case NBASE_METRIC_CHEBYSHEV:
      return chebyshev_neon;
    case NBASE_METRIC_HAMMING:
      return hamming_neon;
    default:
      return euclidean_neon;
  }
#endif
  return get_scalar_distance_fn(metric);
}

float nbase_distance(nbase_metric_t metric, const float *a, const float *b, uint32_t dim) {
  if (a == NULL || b == NULL) {
    return 0.0f;
  }
  return nbase_get_distance_fn(metric)(a, b, dim);
}

#if !NBASE_HAS_ARM_NEON
static void cosine_batch_scalar(
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  float norm_a = 0.0f;
  for (uint32_t i = 0U; i < dim; i++) {
    norm_a += query[i] * query[i];
  }
  float norm_a_sqrt = sqrtf(norm_a);
  if (norm_a_sqrt == 0.0f) {
    for (uint32_t n = 0U; n < count; n++) {
      out_distances[n] = 1.0f;
    }
    return;
  }
  for (uint32_t n = 0U; n < count; n++) {
    const float *v = vectors + (size_t)n * (size_t)dim;
    float dot = 0.0f;
    float norm_b = 0.0f;
    for (uint32_t i = 0U; i < dim; i++) {
      float bi = v[i];
      dot += query[i] * bi;
      norm_b += bi * bi;
    }
    float denom = norm_a_sqrt * sqrtf(norm_b);
    if (denom == 0.0f) {
      out_distances[n] = 1.0f;
    } else {
      float sim = dot / denom;
      if (sim > 1.0f) {
        sim = 1.0f;
      } else if (sim < -1.0f) {
        sim = -1.0f;
      }
      out_distances[n] = 1.0f - sim;
    }
  }
}

static void cosine_indexed_batch_scalar(
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  float norm_a = 0.0f;
  for (uint32_t i = 0U; i < dim; i++) {
    norm_a += query[i] * query[i];
  }
  float norm_a_sqrt = sqrtf(norm_a);
  if (norm_a_sqrt == 0.0f) {
    for (uint32_t n = 0U; n < count; n++) {
      out_distances[n] = 1.0f;
    }
    return;
  }
  for (uint32_t n = 0U; n < count; n++) {
    const float *v = vectors + (size_t)slots[n] * (size_t)dim;
    float dot = 0.0f;
    float norm_b = 0.0f;
    for (uint32_t i = 0U; i < dim; i++) {
      float bi = v[i];
      dot += query[i] * bi;
      norm_b += bi * bi;
    }
    float denom = norm_a_sqrt * sqrtf(norm_b);
    if (denom == 0.0f) {
      out_distances[n] = 1.0f;
    } else {
      float sim = dot / denom;
      if (sim > 1.0f) {
        sim = 1.0f;
      } else if (sim < -1.0f) {
        sim = -1.0f;
      }
      out_distances[n] = 1.0f - sim;
    }
  }
}
#endif

nbase_status_t nbase_distance_batch(
    nbase_metric_t metric,
    const float *query,
    const float *vectors,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  if (!nbase_metric_is_valid(metric) || dim == 0U || dim > NBASE_MAX_DIM) {
    return NBASE_ERR_INVALID_ARG;
  }
  if (count == 0U) {
    return NBASE_OK;
  }
  if (!query || !vectors || !out_distances) {
    return NBASE_ERR_INVALID_ARG;
  }
  if ((size_t)count > SIZE_MAX / (size_t)dim) {
    return NBASE_ERR_NOMEM;
  }

#if NBASE_HAS_X86_AVX2
  if (detect_avx2_fma() != 0) {
    distance_batch_avx2(metric, query, vectors, count, dim, out_distances);
    return NBASE_OK;
  }
#elif NBASE_HAS_ARM_NEON
  distance_batch_neon(metric, query, vectors, count, dim, out_distances);
  return NBASE_OK;
#endif

#if !NBASE_HAS_ARM_NEON
  if (metric == NBASE_METRIC_COSINE) {
    cosine_batch_scalar(query, vectors, count, dim, out_distances);
    return NBASE_OK;
  }
  nbase_dist_fn fn = get_scalar_distance_fn(metric);
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = fn(query, vectors + (size_t)n * (size_t)dim, dim);
  }
  return NBASE_OK;
#endif
}

void nbase_distance_indexed_batch(
    nbase_metric_t metric,
    const float *query,
    const float *vectors,
    const uint32_t *slots,
    uint32_t count,
    uint32_t dim,
    float *out_distances) {
  if (count == 0U || dim == 0U || !query || !vectors || !slots || !out_distances ||
      !nbase_metric_is_valid(metric)) {
    return;
  }

#if NBASE_HAS_X86_AVX2
  if (detect_avx2_fma() != 0) {
    distance_indexed_batch_avx2(metric, query, vectors, slots, count, dim, out_distances);
    return;
  }
#endif
#if !NBASE_HAS_ARM_NEON
  if (metric == NBASE_METRIC_COSINE) {
    cosine_indexed_batch_scalar(query, vectors, slots, count, dim, out_distances);
    return;
  }
#endif
  nbase_dist_fn fn = nbase_get_distance_fn(metric);
  for (uint32_t n = 0U; n < count; n++) {
    out_distances[n] = fn(query, vectors + (size_t)slots[n] * (size_t)dim, dim);
  }
}
