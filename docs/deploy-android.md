# Deploying `nbased` on Android (`arm64-v8a`)

Guide to cross-compiling and running **`nbased` (Pure C11 Vector DB)** directly on an Android `arm64-v8a` device (API 24+) with **SIMD NEON** acceleration — no Docker, Node.js, or Python runtime required.

---

## 1. Prerequisites

- **Android NDK** (verified with NDK r27c):
  ```bash
  export NDK=/path/to/android-ndk-r27c
  ```
- **CMake** >= 3.16
- **ADB** connected to the target Android device (USB or TCP/IP):
  ```bash
  adb connect <DEVICE_IP>:5555
  adb devices -l
  ```
  *(Note: Writing to `/data/nbase` requires a rooted shell or `adb root`. On unrooted devices, deploy to `/data/local/tmp/nbase` instead.)*

---

## 2. ARM64 NEON Guard Note (`v1.35.52`)

*(Fixed on `main` after `v1.35.52`.)* In `v1.35.52`, `cosine_batch_scalar(...)` in `src/distance.c` is guarded by `#if !NBASE_HAS_ARM_NEON`, while the fallback block at the bottom of `nbase_distance_batch(...)` sits outside that guard. If cross-compiling with NEON fails with `-Wimplicit-function-declaration: cosine_batch_scalar`, wrap the fallback block in `#if !NBASE_HAS_ARM_NEON ... #endif`:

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

## 3. Cross-Compile & Strip (`arm64-v8a`)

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
# Output: ~274 KB ELF 64-bit ARM aarch64 executable (Android API 24, NEON)
```

---

## 4. Deploy & Start on Device

Push the stripped binary and create a persistent WAL data directory (replace `/data/nbase` with `/data/local/tmp/nbase` on unrooted devices):

```bash
adb shell 'mkdir -p /data/nbase/data && chmod 755 /data/nbase /data/nbase/data'
adb push /tmp/nbased_arm64_stripped /data/nbase/nbased
adb shell 'chmod 755 /data/nbase/nbased'
```

Create an **idempotent** startup script (`/data/nbase/start.sh`) that leaves an existing running instance untouched:

```bash
adb shell 'cat > /data/nbase/start.sh << "EOF"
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

*(Optional)* Call `/data/nbase/start.sh` from your device boot/watchdog script to keep `nbased` running across reboots:

```sh
if [ -x /data/nbase/start.sh ]; then
  /data/nbase/start.sh
fi
```

> **Security & Embedded Tuning**: When binding `--host 0.0.0.0` over LAN, pass `--api-key <key>` (or set `NBASE_API_KEY`) to require Bearer authentication on API endpoints. For local-only Android apps/WebViews, bind `--host 127.0.0.1` instead. On memory- or battery-constrained devices, add `--threads 2` to limit worker overhead.

---

## 5. Verify Over LAN

```bash
# Health check & SIMD backend
curl -s http://<DEVICE_IP>:1307/health
# -> {"status":"ok","version":"1.35.52","simd":"neon"}

# Memory & HNSW stats
curl -s http://<DEVICE_IP>:1307/stats
```

### Quick REST API Reference

| Operation | Method & Path | Example JSON Payload |
|---|---|---|
| Upsert vector | `POST /api/vectors/upsert` | `{"id": 1001, "vector": [0.1, ...], "metadata": {"key": "value"}}` |
| Search vector | `POST /api/search` | `{"query": [0.1, ...], "k": 5, "includeMetadata": true}` |
| Delete vector | `POST /api/vectors/delete` | `{"ids": [1001]}` |

---

## 6. Reference Footprint

- **Stripped binary**: `~274 KB` (`arm64-v8a`, Android API 24+, `simd=neon`)
- **Idle memory**: `~19–22 KB` (`dim=64`, `hnsw_enabled=true`, 4 worker threads)
- **Typical search latency**: `2–50 µs` (`p50`) on embedded ARM64 SBCs
- **Logs / PID**: `/data/nbase/nbased.log` and `/data/nbase/nbased.pid`
