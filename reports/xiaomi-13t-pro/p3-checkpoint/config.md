# Experiment P3 Checkpoint — Xiaomi 13T Pro

- **Date:** 2026-12-13
- **Branch:** `gpu/xiaomi-13t-pro-performance`
- **Base Release:** iDroid v0.7.1 (`iOS 27.2.1` / `24B156`, `iPhone14,7`)
- **Device:** Xiaomi 13T Pro (`23078PND5G`, MediaTek Dimensity 9200+ / MT6985, Mali-G715 Immortalis MC11, CSF 1.18, Android 16, Linux `5.15.180-android13-8`)
- **Upstream Driver Base:** `JimVulkan/mali-panvk` commit `58f2c55854bd48b18df756edb11f187af9cd2fde` (`v1.6.0`, Mesa 27.0.0-devel r10)
- **Applied Patches:**
  - `reports/xiaomi-13t-pro/repro/jim-panvk-csf-1.18-and-eventfd-wakeup.patch`
  - `reports/xiaomi-13t-pro/repro/jim-panvk-disable-feedback-loop-layout.patch`
- **Built Driver SHA-256:**
  - P3 (`files/dev/exp-p3-csf-wake/libvulkan_panfrost.so`): `5b9833e686550ecaf4a1745d1e6db8793e5160f9623e345f6df619c9fa4e5654`
  - E4 rollback (`files/dev/exp-e4-no-fbl/libvulkan_panfrost.so`): `3f5649beea4f39f1eff18c0acadd5ffc46df5683294f1e3ed96eb32f5f812c64`
- **Active `files/gpu-host.args`:**
  ```text
  --env
  IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so
  --env
  MESA_GRALLOC_LINEAR=1
  --env
  MESA_SHADER_CACHE_DIR=/data/user/0/dev.idroid.panel/files/gpu/.cache/mesa
  --driver
  /data/user/0/dev.idroid.panel/files/dev/exp-p3-csf-wake
  ```
- **Regression Suite:** 12/12 WSI regression tests (`reports/xiaomi-13t-pro/repro/wsi_regression.c`), 0 red-only frames, Notes widget & Liquid Glass clean.
- **Preserved Benchmark Runs:**
  - `e4_baseline.json`
  - `p1_no_verbose_cache.json`
  - `p3_run1_cold.json`
  - `p3_run2_warm.json`
- **E4 Rollback Tag (intact):** `checkpoint/xiaomi-13t-pro-v071-e4-stable-gpu`
