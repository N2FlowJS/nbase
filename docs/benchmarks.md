# Benchmarks

Build and run the standalone C11 Release benchmark binary locally:

```bash
cmake -S . -B /tmp/nbase-release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/nbase-release --target bench_nbase -j
/tmp/nbase-release/bench_nbase
```

The tables below are the measured reference baseline from `libnbase v1.0.0` on `x86_64` with the `avx2+fma` SIMD backend. The current version is `v1.35.53`; absolute numbers depend on the host CPU and are intended as a relative baseline rather than a live measurement.

In addition to the `v1.0.0` reference rows below, the current [`bench/bench_nbase.c`](../bench/bench_nbase.c) suite also exercises 1-to-N batch distance kernels (`nbase_distance_batch` across Squared L2, Cosine, Inner Product, Manhattan, Chebyshev, and Hamming), parallel HNSW batch insert/rebuild (`nbase_add_batch`, `nbase_rebuild_hnsw_mt`), multi-threaded `NBASE_SEARCH_EXACT` batch search, `nbase_search_radius`, `nbase_search_radius_batch`, `nbase_find_similar_batch`, `nbase_find_similar_radius_batch`, `nbase_contains_batch`, LRU-bounded partitioned DB batch paths (`nbase_pdb_add_batch`, `nbase_pdb_contains_batch`, `nbase_pdb_search_batch`, `nbase_pdb_search_radius_batch`, `nbase_pdb_find_similar_batch`, and `nbase_pdb_find_similar_radius_batch` with eviction telemetry), SQ8/BQ/PQ batch kernels, IVF-PQ/LSH/Clustered parallel `search_batch`, `search_radius_batch`, `find_similar_radius_batch`, and `contains_batch`, BM25 `search_batch` and `nbase_bm25_contains_batch`, `nbase_set_meta_batch`, `nbase_set_text_batch`/`nbase_get_text_batch`, `nbase_search_text_batch`, `nbase_search_hybrid_batch`, `nbase_clustered_get_batch`, and `nbase_extract_relationships`.

## Measured Reference Results (`libnbase 1.0.0`, `x86_64`, SIMD backend: `avx2+fma`)

### Distance Kernels

| Metric | Dimension | Scalar | SIMD (`avx2+fma`) | Speedup |
|---|---:|---:|---:|---:|
| Euclidean | 128 | 84.11 ns/op | 21.97 ns/op | **3.83x** |
| Cosine | 128 | 110.65 ns/op | 32.29 ns/op | **3.43x** |
| Euclidean | 1536 | 1213.50 ns/op | 277.96 ns/op | **4.37x** |
| Cosine | 1536 | 1240.44 ns/op | 292.46 ns/op | **4.24x** |

### HNSW Build, Search & Multi-Threaded Batch Search (`M=16, efConstruction=200, efSearch=100`)

| Benchmark | Dataset | Latency / Total | Throughput | Quality / Notes |
|---|---|---|---|---|
| HNSW single-thread search | N=2000, dim=128 | build 316.15 ms, query 100.55 us | **9,945 QPS** | recall@10 = **0.995** |
| HNSW single-thread search | N=8000, dim=64 | build 1935.72 ms, query 220.08 us | **4,544 QPS** | recall@10 = **0.975** |
| Batch search (1 thread) | N=8000, dim=64, 200q | 31.59 ms | 6,331 QPS | Work-stealing `pthreads` |
| Batch search (4 threads) | N=8000, dim=64, 200q | 13.08 ms | 15,292 QPS | 2.4x multi-core |
| Batch search (8 threads) | N=8000, dim=64, 200q | 10.30 ms | **19,422 QPS** | 3.1x multi-core |

### Quantization, LSH, BM25, Clustered DB & Query Cache (`dim=64`)

| Subsystem | Configuration | Build / Encode | Search / Scan |
|---|---|---|---|
| **Product Quantization (PQ)** | N=8000, M=8, ks=256 (32x) | train 1170.26 ms, encode 77.48 ms | 64.32 us/query (ADC) |
| **IVF-PQ** | N=8000, nlist=32, M=8 | train 421.64 ms, add 45.36 ms | **28.91 us/query** (`nprobe=4`) |
| **Scalar Quantization (SQ8)** | N=8000 (4x) | train 1.43 ms, encode 2.94 ms | 134.50 us/query |
| **Binary Quantization (BQ)** | N=8000 (32x) | train 0.54 ms, encode 2.57 ms | **41.54 us/query** (Hamming) |
| **Multi-Probe LSH** | N=8000, 8x10b | build 33.72 ms | 231.06 us/query (`multiprobe=2`) |
| **BM25 Full-Text** | 2,000 docs | index 2.28 ms | 235.61 us/query |
| **DB Hybrid RRF** | N=2000 | build 210.78 ms | 231.08 us/query |
| **Dynamic Clustered DB** | N=4000, k=32 | add 5.01 ms, recluster 49.84 ms | **35.77 us/query** (`nprobe=4`) |
| **Query LRU Cache** | N=2000, cap=256 | miss 72.51 us/query | **1.19 us/query** on hit (~61x) |
| **Weighted Reranking** | 20 candidates -> top 10 | — | **2.40 us/call** |

## Hugging Face Wikipedia Multi-Precision Recall (`tools/nbase_hf_bench.c`)

Measured with the pure C11 benchmark tool `tools/nbase_hf_bench.c` streaming live rows from Hugging Face Datasets Server (`datasets-server.huggingface.co/rows`) with zero Python:

```bash
cc -O2 -std=c11 -Iinclude tools/nbase_hf_bench.c /tmp/nbase-release/libnbase.a -lm -lpthread -o /tmp/nbase-hf-bench

# Precomputed 384d English Wikipedia embeddings (all-MiniLM-L6-v2)
/tmp/nbase-hf-bench --dataset maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2 --count 200 --queries 20 --k 10

# Live embeddings via Ollama / Docker Model Runner (OpenAI-compatible /v1/embeddings)
/tmp/nbase-hf-bench --dataset lantian520/vietnamese-wikipedia-clean --count 20 --queries 10 --k 5 \
  --embed-url http://127.0.0.1:11434/v1 --model qwen3-embedding:0.6b
```

| Dataset | Model / Dim | Precision | Recall@1 | Recall@5 | Recall@K | Avg Query | Mem Ratio |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=200, K=10) | `all-MiniLM-L6-v2` (384d) | **FP32 HNSW** | `1.000` | `1.000` | `1.000` | `0.020 ms` | `1.0x` |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=200, K=10) | `all-MiniLM-L6-v2` (384d) | **SQ8 (8-bit)** | `1.000` | `1.000` | `0.995` | `0.025 ms` | `4.0x` |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=200, K=10) | `all-MiniLM-L6-v2` (384d) | **BQ (1-bit)** | `1.000` | `0.790` | `0.745` | `0.016 ms` | `32.0x` |
| `lantian520/vietnamese-wikipedia-clean` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **FP32 HNSW** | `1.000` | `1.000` | `1.000` | `0.008 ms` | `1.0x` |
| `lantian520/vietnamese-wikipedia-clean` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **SQ8 (8-bit)** | `1.000` | `1.000` | `1.000` | `0.005 ms` | `4.0x` |
| `lantian520/vietnamese-wikipedia-clean` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **BQ (1-bit)** | `1.000` | `0.800` | `0.800` | `0.002 ms` | `32.0x` |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **FP32 HNSW** | `1.000` | `1.000` | `1.000` | `0.006 ms` | `1.0x` |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **SQ8 (8-bit)** | `1.000` | `1.000` | `1.000` | `0.004 ms` | `4.0x` |
| `maloyan/wikipedia-22-12-en-embeddings-all-MiniLM-L6-v2` (N=20, K=5) | `qwen3-embedding:0.6b` (1024d) | **BQ (1-bit)** | `1.000` | `0.800` | `0.800` | `0.002 ms` | `32.0x` |
