# Full-System Performance & Responsiveness Investigation (Xiaomi 13T Pro)

## 1. Methodology Fix (Unfiltered Real-UX + Perfetto FrameTimeline)

Earlier P3 benchmarks excluded frame intervals `>= 60 ms` / `>= 500 ms` and relied solely on `dumpsys SurfaceFlinger --latency`. That masked real user-perceived stalls. All measurements below use `work/diag/perf/real_ux_bench.py` with:
- **Zero interval exclusion** on complete workloads (reporting complete actual displayed FPS, P50/P95/P99/P99.9, max, and counts exceeding `8.33`, `16.67`, `33.33`, `50`, and `100 ms`), plus separately identified animation periods (`< 100 ms`).
- **Perfetto** (`android.surfaceflinger.frametimeline`, `android.gpu.memory`, `sched/sched_switch`, `sched/sched_waking`, `power/cpu_frequency`, `atrace gfx/input/view`).
- **`gpu-host.log`** GPU execution time, GPU idle %, completion delivery delay, and `swapToPictureMs`.
- **9-app cold & warm startup profiling** (`work/diag/perf/app_startup_bench.py`) across Calendar, Photos, Notes, Clock, Settings, Safari, Files, Contacts, and Calculator, plus native Android equivalents via `am start -W`.

## 2. Unfiltered Real-UX Comparison (P3 → P4 → P5 → P6, 120 Hz Display)

| Workload | **P3 Baseline** (`200 µs` poll, spin bug) | **P4** (`vk_sync_timeline_wait_many`) | **P5 Adaptive** (`200→500→1000 µs`) | **P5 Event-Driven** (`POLL_US=0`) | **P6 Production** (Event-IRQ + `2 ms` fallback + idle-only `wake_fd`) |
| --- | --- | --- | --- | --- | --- |
| **Home Scroll** (Complete) | `35.31 FPS` (`P50 24.8 / P95 74.6 / P99 124.3 / max 132.6 ms`, `>33ms: 23`, `>100ms: 3`) | `41.20 FPS` (`P50 16.6 / P95 49.7 / P99 74.6 / max 74.7 ms`, `>33ms: 15`, `>100ms: 0`) | **`47.31 FPS`** (`P50 16.6 / P95 41.5 / P99 58.2 / max 58.2 ms`, `>33ms: 9`, `>100ms: 0`) | `40.86 FPS` (`P50 24.8 / P95 49.7 / P99 82.9 / max 99.5 ms`, `>100ms: 0`) | `41.42 FPS` (`P50 24.7 / P95 49.7 / P99 82.9 / max 107.8 ms`, GPU `13.16 ms/comp`) |
| **Settings Launch+Scroll** (Complete) | `71.67 FPS` (`P50 16.6 / P95 24.9 ms`, warm) | `56.03 FPS` (`P50 16.6 / P95 41.4 ms`, `>100ms: 0`, GPU `8.20 ms/comp`) | `62.16 FPS` anim (`GPU 7.77 ms/comp`, cold UUID) | **`61.06 FPS`** (`P50 16.6 / P95 41.4 / max 58.0 ms`, `>100ms: 0`, GPU `8.07 ms/comp`) | `55.30 FPS` anim (`P50 16.6 ms`, GPU `8.31 ms/comp`) |
| **Control Center** (Anim `<100ms`) | `34.84 FPS` (`P50 25.3 ms`, GPU `20.10 ms/comp`) | `38.14 FPS` (`P50 24.9 ms`, GPU `11.80 ms/comp`) | `27.38 FPS` (cold UUID, GPU `10.73 ms/comp`) | **`39.01 FPS`** (`P50 24.9 ms`, GPU `12.01 ms/comp`) | `34.88 FPS` (`P50 24.9 ms`, GPU `15.47 ms/comp`) |
| **Spotlight** (Anim `<100ms`) | `35.00 FPS` (`P50 24.9 ms`, GPU `23.91 ms/comp`) | `35.71 FPS` (`P50 25.0 ms`, GPU `23.14 ms/comp`) | `32.24 FPS` (GPU `25.48 ms/comp`) | `33.58 FPS` (`P50 33.1 ms`, GPU `23.25 ms/comp`) | `32.92 FPS` (`P50 24.9 ms`, GPU `22.11 ms/comp`) |

## 3. Perfetto CPU & Context-Switch Breakdown (`homeScroll`, 4.5 s trace)

| Thread | **P3 Baseline** | **P6 Event-IRQ + `wait_many`** | Delta |
| --- | --- | --- | --- |
| **`m2v-complete`** | `160,069` slices / `1,261.9 ms` CPU (`avg 7.9 µs`) | **`5,193` slices / `196.5 ms` CPU** | **-96.8% wakeups, -84.4% CPU** |
| **`libgpuhost.so` (`kbase_csf_thread`)** | `26,597` slices / `747.8 ms` CPU | **`4,765` slices / `342.4 ms` CPU** | **-82.1% wakeups, -54.2% CPU** |
| **`backboardd`** | `38,133` slices / `2,965.6 ms` CPU | **`12,232` slices / `2,229.3 ms` CPU** | **-67.9% wakeups, -24.8% CPU** |
| **`reims-vgpu.grap`** | `16,372` slices / `1,317.3 ms` CPU | **`3,650` slices / `1,070.8 ms` CPU** | **-77.7% wakeups, -18.7% CPU** |
| **Combined `m2v-complete` + `libgpuhost.so`** | **`186,666` slices / `2,009.7 ms` CPU** | **`9,958` slices / `538.9 ms` CPU** | **-94.7% wakeups, -73.2% CPU** |

## 4. Root Causes Identified & Fixed

1. **Mesa `vk_sync_timeline` 100%-CPU busy-spin on `VK_SEMAPHORE_WAIT_ANY_BIT` — FIXED (`repro/jim-panvk-timeline-wait-many.patch`):**
   - On `kbase`, PanVK disables native `VK_SYNC_FEATURE_TIMELINE` and uses Mesa's emulated `vk_sync_timeline_type`, which advertised `VK_SYNC_FEATURE_WAIT_ANY` without providing `.wait_many`.
   - Every `m2v-complete` call to `vkWaitSemaphores(..., VK_SEMAPHORE_WAIT_ANY_BIT)` on >= 2 timelines fell into `__vk_sync_wait_many`'s unconditional spin loop, causing `160,069–195,891` context switches per 4.5–5.5 s, hammering `ks_lock`, and starving `kbase_csf_thread` and `backboardd`.
   - Implemented event-driven `vk_sync_timeline_wait_many()` delegating submitted timeline points to `vk_sync_wait_many()` on the underlying binary syncobjs (`pthread_cond_wait` on `ks_cond`), cutting `m2v-complete` wakeups by **96.8%** and CPU by **84.4%**.
2. **PanVK CSF completion polling (`200 µs`) replaced with hardware-IRQ event-driven completion — FIXED (`repro/jim-panvk-csf-1.18-event-driven.patch`):**
   - Instrumented `kbase_csf_thread` with `KBASE_CSF_POLL_STATS=1` and proved `mali_kbase` CSF 1.18 delivers real hardware `POLLIN` interrupts on `kdev->base.fd` for GPU completions (`done=3000, irq=3611, tmo=1` vs `tmo=22,622` under polling).
   - Switched default to hardware-IRQ event-driven completion with a `2 ms` safety fallback while busy, idle-only `wake_fd` writes (eliminating premature busy-path wakeups), and `PANVK_CSF_POLL_US` runtime override for A/B testing.
3. **Android `PanelLink` touch queuing behind 100–200 Hz `MotionSensors` & unbatched TCP writes — FIXED (`app/src/dev/idroid/panel/PanelLink.java`):**
   - Separated `inputQueue` (touches, pointers, keys, wheel) from `sensorQueue` so `writeLoop()` always drains input first, packed `TIME`+event into single contiguous buffers, and coalesced queued writes into batched `out.write()` calls.
4. **Configurable Native Full-Screen Aspect Ratio (`1170×2598`, 20:9 on Xiaomi 13T Pro) — IMPLEMENTED & LIVE-VERIFIED (`PhoneDisplay.java`, `Kernel.java`, `SettingsActivity.java`, `kernel/identity.cpp`):**
   - Live-verified on Xiaomi 13T Pro (`1220×2712`) via `--panel 1170x2598@460`: Home Screen, Spotlight, and Settings render edge-to-edge with clean safe areas, zero stretching, and zero cropping. Defaults to OFF (`false`) so controlled 19.5:9 benchmarks are unaffected.

## 5. Remaining System-Level Constraints (Measured)

1. **MIUI `scaling_max_freq` CPU cap (`2.2 GHz` on `cpu4` and `cpu7`):**
   - Hardware max is `3.0 GHz` (`cpu4`) / `3.35 GHz` (`cpu7`), but MIUI's unrooted thermal/powerkeeper caps `scaling_max_freq` to `2200000 kHz` during sustained iDroid workloads.
2. **Memory pressure / `kswapd0` reclaim (`MemFree 96 MB`, `4.92 GB` swapped to ZRAM):**
   - `libgpuhost.so` holds `~1.93 GB` RSS alongside ~266 guest iOS processes, causing `kswapd0` to burn `0.6–2.3 s` CPU during Control Center and Spotlight transitions and triggering occasional background widget extension `SIGKILL` (`PassbookWidgetsExtension`, `ScreenTimeWidgetExtension`).
3. **Liquid Glass / backdrop render-pass volume (`12–23 ms` GPU time per frame on `own-inputs` `VkRenderPass`):**
   - Disabling `VK_EXT_attachment_feedback_loop_layout` (E4) remains mandatory for visual correctness (zero Notes widget tile corruption, zero red-only frames). Sustained 90–120 FPS on heavy backdrop scenes (Control Center / Spotlight) is bounded by this per-frame GPU work (`12–23 ms`) and `backboardd`/`SpringBoard` guest CPU (`~2.2 s` each per 4.5 s).
4. **Persistent Shader Caches Verified:**
   - `files/gpu/.cache/mesa` (`23 MB`, `4,628` files), `files/gpu/.cache/reims-vgpu-rt/g1` (`8,814` translated SPIR-V entries), and `reims-vgpu-rt/pipelines-<uuid>` (`8.8–23 MB`) all persist across iDroid restarts; rebuilding `libvulkan_panfrost.so` intentionally generates a new `pipelineCacheUUID` file.

## 6. 9-App Cold & Warm Startup Reference (P3 Baseline vs Native Android)

| App | iOS Cold Settled (P3) | iOS Warm Settled (P3) | Native Android Cold (`am start -W`) |
| --- | --- | --- | --- |
| Calendar | `1,188 ms` (`1,110 ms` on P6) | `1,219 ms` (`1,188 ms` on P6) | `415 ms` |
| Photos | `1,047 ms` (`1,078 ms` on P6) | `1,156 ms` (`1,187 ms` on P6) | `1,145 ms` |
| Notes | `1,031 ms` (`1,062 ms` on P6) | `1,125 ms` (`1,188 ms` on P6) | `828 ms` |
| Clock | `1,203 ms` | `1,203 ms` | `618 ms` |
| Settings | `2,031 ms` | `1,469 ms` | `665 ms` |
| Safari / Browser | `2,156 ms` | `2,094 ms` | `650 ms` |
| Files | `2,078 ms` | `1,125 ms` | — |
| Contacts | `1,922 ms` | `1,094 ms` | `278 ms` |
| Calculator | `2,078 ms` | `1,985 ms` | `326 ms` |
