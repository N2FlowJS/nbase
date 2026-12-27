# Triển khai `nbased` lên Android `YF_023D` (RK3566, `arm64-v8a`)

Hướng dẫn cross-compile và vận hành **`nbased` (Pure C11 Vector DB)** trực tiếp trên thiết bị Android `YF_023D` (`aarch64`, RAM 1.9 GB) với **SIMD NEON**, bộ nhớ idle chỉ ~`20 KB`, không cần Docker / Node.js / Python.

---

## 1. Yêu cầu môi trường

- **Android NDK** (đã kiểm chứng với **NDK r27c** đi kèm Unity 6 `6000.7.1f1`):
  ```bash
  NDK=/home/so95/Unity/Hub/Editor/6000.7.1f1/Editor/Data/PlaybackEngines/AndroidPlayer/NDK
  ```
- **CMake** >= 3.16
- **ADB** đã kết nối tới `YF_023D`:
  ```bash
  adb connect 192.168.1.75:5555
  adb devices -l
  ```

---

## 2. Lưu ý khi cross-compile `arm64-v8a` có NEON

Ở bản `v1.35.52`, trong `src/distance.c` hàm `cosine_batch_scalar(...)` được bọc bởi `#if !NBASE_HAS_ARM_NEON`, nhưng đoạn fallback cuối hàm `nbase_distance_batch(...)` vẫn gọi nó sau nhánh `#elif NBASE_HAS_ARM_NEON`.

Nếu gặp lỗi `-Wimplicit-function-declaration: cosine_batch_scalar`, bọc thêm `#if !NBASE_HAS_ARM_NEON ... #endif` quanh block fallback sau `#endif`:

```c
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
```

---

## 3. Build & strip binary cho `arm64-v8a`

```bash
cmake -S . -B /tmp/nbase-arm64 \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release \
  -DNBASE_BUILD_TESTS=OFF \
  -DNBASE_BUILD_BENCH=OFF \
  -DNBASE_BUILD_APPS=ON

cmake --build /tmp/nbase-arm64 -j --target nbased

STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
"$STRIP" -o /tmp/nbased_arm64_stripped /tmp/nbase-arm64/nbased
ls -lh /tmp/nbased_arm64_stripped
# Kết quả: ~274 KB (ELF 64-bit ARM aarch64, Android 24, NEON)
```

---

## 4. Đẩy lên `YF_023D` & cấu hình tự khởi động

Tạo thư mục `/data/nbase` và dữ liệu WAL bền vững `/data/nbase/data`:

```bash
adb -s 192.168.1.75:5555 shell 'mkdir -p /data/nbase/data && chmod 755 /data/nbase /data/nbase/data'
adb -s 192.168.1.75:5555 push /tmp/nbased_arm64_stripped /data/nbase/nbased
adb -s 192.168.1.75:5555 shell 'chmod 755 /data/nbase/nbased'
```

Tạo script `/data/nbase/start.sh` dạng **idempotent** (gọi nhiều lần không restart nếu PID đang sống):

```bash
adb -s 192.168.1.75:5555 shell 'cat > /data/nbase/start.sh << "EOF"
#!/system/bin/sh
DIR=/data/nbase
if [ -f "$DIR/nbased.pid" ] && kill -0 "$(cat "$DIR/nbased.pid")" 2>/dev/null; then
  exit 0
fi
nohup "$DIR/nbased" --host 0.0.0.0 --port 1307 --data-dir "$DIR/data" --dim 64 >> "$DIR/nbased.log" 2>&1 < /dev/null &
echo $! > "$DIR/nbased.pid"
EOF
chmod 755 /data/nbase/start.sh
/data/nbase/start.sh'
```

*(Tùy chọn)* Gắn vào `/data/connect-titok-live/boot_all.sh` để tự chạy cùng các dịch vụ khác trên `YF_023D`:

```sh
if [ -x /data/nbase/start.sh ]; then
  /data/nbase/start.sh
fi
```

---

## 5. Kiểm tra hoạt động qua LAN / mDNS

```bash
# Kiểm tra health & SIMD
curl -s http://192.168.1.75:1307/health
curl -s http://android.local:1307/health
# -> {"status":"ok","version":"1.35.52","simd":"neon"}

# Kiểm tra thống kê bộ nhớ & HNSW
curl -s http://192.168.1.75:1307/stats
```

### Hợp đồng REST nhanh đã kiểm chứng

| Thao tác | Method & Path | Payload mẫu |
|---|---|---|
| Upsert vector | `POST /api/vectors/upsert` | `{"id": 1001, "vector": [..64 float..], "metadata": {"user_id": "u_1"}}` |
| Search vector | `POST /api/search` | `{"query": [..64 float..], "k": 5, "includeMetadata": true}` |
| Delete vector | `POST /api/vectors/delete` | `{"ids": [1001]}` |

---

## 6. Thông số tham chiếu thực tế trên `YF_023D`

- **Binary stripped**: `274 KB` (`ELF 64-bit ARM aarch64`, Android API 24, `simd=neon`)
- **RAM sử dụng**: `memory_bytes: 19,368` (~`19–22 KB` idle với `dim=64`, `hnsw_enabled=true`)
- **Độ trễ tìm kiếm**: `search_p50_us: 2`–`49 µs`
- **Thư mục log**: `/data/nbase/nbased.log`
- **PID file**: `/data/nbase/nbased.pid`
