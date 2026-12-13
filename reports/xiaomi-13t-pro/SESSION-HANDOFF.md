# Xiaomi 13T Pro — Session Handoff (Antigravity)

**Status:** Full-GPU hardware composition on Xiaomi 13T Pro (`23078PND5G`, Mali-G715 Immortalis MC11, CSF 1.18, Android 16) is running **Experiment P6** (`vk_sync_timeline_wait_many` + hardware-IRQ event-driven CSF completion + E4 visual-correctness fix + persistent Mesa shader cache), **visually clean, passing 12/12 WSI regression tests, and persistent without USB**.

## Checkpoints & Rollback Safety

- **E4 stable GPU tag (intact):** `checkpoint/xiaomi-13t-pro-v071-e4-stable-gpu` (`files/dev/exp-e4-no-fbl/libvulkan_panfrost.so`, SHA-256 `3f5649beea4f39f1eff18c0acadd5ffc46df5683294f1e3ed96eb32f5f812c64`)
- **P3 CSF wakeup tag (intact):** `checkpoint/xiaomi-13t-pro-v071-p3-csf-wakeup` (`files/dev/exp-p3-csf-wake/libvulkan_panfrost.so`, SHA-256 `5b9833e686550ecaf4a1745d1e6db8793e5160f9623e345f6df619c9fa4e5654`)
- **P6 active production driver:** `files/dev/exp-p6-event-irq/libvulkan_panfrost.so` (SHA-256 `e271407a4c85c6c1b5d12fe4fa578ffd48af6591e511749d5ce2aff24d1a36e0`)
- **Official v0.7.1 APK and iOS 27.2.1 firmware:** 100% intact, never uninstalled or wiped.
- **Instant rollback:** update `--driver` in `files/gpu-host.args` to `exp-p3-csf-wake` or `exp-e4-no-fbl`.

## Key Breakthroughs in This Session

1. **Fixed benchmarking methodology (`work/diag/perf/real_ux_bench.py`, `app_startup_bench.py`):**
   - Removed `<60 ms` / `<500 ms` frame exclusions and added Perfetto (`android.surfaceflinger.frametimeline`, `sched_switch`, `sched_waking`, `power/cpu_frequency`) + 9-app cold/warm startup + native Android reference measurements.
2. **Eliminated Mesa `vk_sync_timeline` 100%-CPU busy-spin (`repro/jim-panvk-timeline-wait-many.patch`):**
   - Perfetto exposed `m2v-complete` burning `1,262 ms` CPU across `160,069–195,891` slices per 4.5–5.5 s due to missing `.wait_many` on emulated `vk_sync_timeline_type`.
   - Implementing event-driven `vk_sync_timeline_wait_many()` cut `m2v-complete` wakeups by **-96.8%** (`160,069` → `5,193`) and CPU by **-84.4%** (`1,262 ms` → `196.5 ms`).
3. **Replaced `200 µs` CSF polling with hardware-IRQ event-driven completion (`repro/jim-panvk-csf-1.18-event-driven.patch`):**
   - Proved via `KBASE_CSF_POLL_STATS=1` that `mali_kbase` CSF 1.18 delivers real hardware `POLLIN` interrupts (`done=3000, irq=3611, tmo=1` vs `tmo=22,622`).
   - Combined `m2v-complete` + `libgpuhost.so` wakeups dropped **-94.7%** (`186,666` → `9,958`) and CPU dropped **-73.2%** (`2,010 ms` → `539 ms`).
   - Unfiltered Home Scroll improved from `35.31 FPS (P50 24.8 / P95 74.6 / max 132.6 ms)` to `41.4–47.3 FPS (P50 16.6–24.7 / P95 41.5–49.7 ms)` with `12/12` WSI regression tests passing and clean Liquid Glass / Notes widget visuals.
4. **Input pipeline optimization (`app/src/dev/idroid/panel/PanelLink.java`):**
   - Prioritized touch/input packets ahead of 100–200 Hz `MotionSensors` traffic, packed `TIME`+event contiguously, and coalesced queued TCP writes.
5. **Configurable Native Full-Screen Aspect Ratio (separate commit):**
   - Implemented in `PhoneDisplay.java`, `Kernel.java`, `SettingsActivity.java`, `strings.xml`, and `kernel/identity.cpp` (default OFF).
   - Live-verified `1170×2598@460` (20:9) on Xiaomi 13T Pro across Home Screen, Spotlight, and Settings with clean safe areas and zero stretching/cropping.

## Recommended Next Steps

1. **Investigate `libgpuhost.so` `1.93 GB` RSS & `kswapd0` reclaim:** reducing surface/texture cache retention in `gpu-host` / `reims-vgpu-rt` will directly reduce `kswapd0` stalls (`1.6–2.3 s` CPU during Control Center / Spotlight).
2. **Investigate `metal2vulkan` render-pass batching on PanVK (`own-inputs` `VkRenderPass`):** cutting the `12–23 ms` GPU time on heavy backdrop scenes is the key to sustaining 90–120 FPS in Control Center and Spotlight.
3. **Upstream PanVK PRs:** `jim-panvk-timeline-wait-many.patch` (generic Mesa `vk_sync_timeline`) and `jim-panvk-csf-1.18-event-driven.patch` (`kbase_kmod.c`).
