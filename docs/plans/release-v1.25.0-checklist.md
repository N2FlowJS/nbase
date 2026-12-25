# Checklist phát hành `nbase v1.25.0` & trạng thái ARM64 NEON

Ngày cập nhật: `2026-12-25` (trên nhánh `main` tại commit `b944057`).

## 1. Kết quả kiểm chứng đa ngôn ngữ hiện tại

| Thành phần | Lệnh kiểm tra | Kết quả |
|---|---|---|
| C11 / C++17 / CLI / Daemon / Backup (Release) | `cmake --build /tmp/nbase-auto -j && ctest --test-dir /tmp/nbase-auto --output-on-failure` | Pass **5/5** (`nbase_suite`, `nbase_cpp_suite`, `docker_backup_suite`, `cli_suite`, `nbased_suite`) |
| C++17 ASan / UBSan | `ctest --test-dir /tmp/nbase-asan -R nbase_cpp_suite --output-on-failure` | Pass **1/1** |
| C++17 TSan | `ctest --test-dir /tmp/nbase-tsan -R nbase_cpp_suite --output-on-failure` | Pass **1/1** |
| Python SDK (`sdk/python`) | `PYTHONPATH=sdk/python python3 -m unittest discover -s sdk/python/tests -v` | Pass **3/3** |
| Node.js SDK (`sdk/nodejs`) | `cd sdk/nodejs && npm test` | Pass **3/3** |
| Rust SDK (`sdk/rust`) | `cd sdk/rust && CARGO_TARGET_DIR=/tmp/nbase-rust-target cargo test` | Pass **9/9** + **1/1** doc-test |
| .NET SDK (`sdk/dotnet`) | `dotnet build sdk/dotnet/NBase.Tests && dotnet exec sdk/dotnet/NBase.Tests/bin/Debug/net8.0/NBase.Tests.dll` | Pass **8/8** |

> Ghi chú môi trường: phân vùng `/home/so95/NewVolume` được mount `noexec`, vì vậy cần `CARGO_TARGET_DIR=/tmp/nbase-rust-target` cho Cargo và chạy .NET console test bằng `dotnet exec` (không dùng binary apphost trực tiếp).

## 2. Danh sách tệp cần nâng phiên bản `1.24.0` -> `1.25.0` khi đóng release

1. **Build & runtime version**:
   - `CMakeLists.txt:2` (`project(libnbase VERSION 1.24.0 LANGUAGES C)`)
   - `src/nbase.c:138` (`return "1.24.0";` trong `nbase_version()`)
2. **Tài liệu**:
   - `README.md` (dòng 1, 5, 36)
   - `docs/README.md` (dòng 1)
   - `docs/api-reference.md` (dòng 17)
   - `docs/benchmarks.md` (dòng 11)
   - `docs/contributing.md` (dòng 3)
   - `docs/getting-started.md` (dòng 1)
   - `docs/installation.md` (dòng 1, 24)
   - `docs/migration.md` (dòng 1, 5)
   - `docs/server.md` (dòng 42)
3. **Kiểm thử & Changelog**:
   - `docker/tests/test_backup_tooling.py` (dòng 41, 233, 266, 302, 312, 522)
   - `CHANGELOG.md`: chuyển mục `## [Unreleased]` thành `## [1.25.0] - YYYY-MM-DD` và mở mục `## [Unreleased]` mới ở trên cùng.

## 3. Quy trình cắt tag & xác minh trước phát hành

1. Cập nhật các vị trí phiên bản ở mục 2 và gom thay đổi trong một commit `chore(release): prepare v1.25.0`.
2. Build & kiểm thử đầy đủ:
   - Release: `cmake -S . -B /tmp/nbase-release -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/nbase-release -j && ctest --test-dir /tmp/nbase-release --output-on-failure`
   - ASan/UBSan: cấu hình `NBASE_ENABLE_SANITIZERS=ON`, chạy toàn bộ `nbase_suite`, `nbase_cpp_suite`, `cli_suite`, `nbased_suite`.
   - TSan: cấu hình `NBASE_ENABLE_TSAN=ON`, chạy toàn bộ `nbase_suite`, `nbase_cpp_suite`, `cli_suite`, `nbased_suite`.
   - Chạy lại cả 4 SDK test suites (Python, Node.js, Rust, .NET).
3. Kiểm tra không còn tham chiếu `1.24.0` ngoài lịch sử trong `CHANGELOG.md` / `docs/plans/`.
4. Tạo tag `git tag -a v1.25.0 -m "nbase v1.25.0"` và đẩy lên `origin`.

## 4. Trạng thái tối ưu ARM64 NEON cho `nbase_distance_indexed_batch` (`src/distance.c`)

- **Bị chặn tại chỗ**: máy host là `x86_64` và không có `aarch64-linux-gnu-gcc` (cũng không có runner ARM64 nội bộ), nên không thể biên dịch và kiểm thử nhánh ARM64 NEON tại đây. Chưa chỉnh sửa `src/distance.c` để tránh đưa code chưa kiểm chứng lên `main`.
- **Hiện trạng đã khảo sát trong `src/distance.c`**:
  - Dòng 13–18: `NBASE_HAS_ARM_NEON` bật khi `__ARM_NEON` hoặc `__aarch64__`.
  - Dòng 1718–1720: `nbase_distance_batch()` đã gọi `distance_batch_neon(...)` trên ARM64.
  - Dòng 1734–1763: `nbase_distance_indexed_batch()` chỉ có `distance_indexed_batch_avx2(...)` trên x86_64 và `cosine_indexed_batch_scalar(...)` khi `!NBASE_HAS_ARM_NEON`; trên ARM64 nó rơi xuống vòng lặp `nbase_get_distance_fn(metric)` từng phần tử (chưa tính sẵn `norm_a_sqrt` cho cosine và chưa có nhánh NEON indexed batch).
- **Đặc tả triển khai khi có toolchain/CI `aarch64`**:
  1. Thêm `distance_indexed_batch_neon(metric, query, vectors, slots, count, dim, out_distances)` dùng cùng công thức/clamp như `distance_batch_neon` và `cosine_indexed_batch_scalar` (precompute `norm_a_sqrt` cho `NBASE_METRIC_COSINE`).
  2. Trong `nbase_distance_indexed_batch`, thêm nhánh `#elif NBASE_HAS_ARM_NEON` gọi `distance_indexed_batch_neon(...)`.
  3. Biên dịch & chạy `test_distance_indexed_batch_all_metrics_and_dims` trong `tests/test_distance.c` trên `aarch64` (Release + ASan/UBSan).
