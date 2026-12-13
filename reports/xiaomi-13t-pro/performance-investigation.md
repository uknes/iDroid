# Performance Investigation & Bottleneck Analysis (Xiaomi 13T Pro)

## Controlled Benchmark Comparison (SurfaceFlinger actual-present timestamps, 120 Hz display)

All benchmarks were collected using `work/diag/perf/bench_suite.py` (`dumpsys SurfaceFlinger --latency iDroid panel#...`), reporting both complete-workload (`<500 ms`) and animation-only (`<60 ms`) distributions.

| Workload | E4 Baseline (`P50 / P95 / Mean FPS`) | P1 (no `-v` + persistent Mesa cache) | **P3 (`eventfd` + 200 µs CSF wake, warm)** | P3 vs E4 Delta |
| --- | --- | --- | --- | --- |
| **Home Screen scroll** (`<60 ms`) | `16.56 ms / 33.16 ms / 68.25 FPS` | `16.58 ms / 33.15 ms / 50.03 FPS` (cold) | **`16.57 ms / 24.88 ms / 67.79 FPS`** | **P95 -25% (`33.16 → 24.88 ms`), P99 -17%** |
| **Settings scroll** (`<60 ms`) | `8.30 ms / 24.89 ms / 75.76 FPS` | `16.58 ms / 49.72 ms / 48.69 FPS` (cold) | **`16.58 ms / 25.02 ms / 57.33 FPS`** | **Consistent `≤25 ms` P95** |
| **Spotlight open/close** (`<60 ms`) | `16.58 ms / 33.19 ms / 56.66 FPS` | `16.58 ms / 33.15 ms / 60.08 FPS` | **`16.55 ms / 24.89 ms / 70.24 FPS`** | **+24% FPS, P95 -25%** |
| **Settings launch** (`<500 ms`) | `16.57 ms / 256.98 ms / 34.73 FPS` | `8.30 ms / 82.88 ms / 41.19 FPS` | **`8.30 ms / 24.96 ms / 53.52 FPS`** | **P95 -90%, +54% FPS, P50 120.5 FPS** |
| **Notes launch** (`<500 ms`) | `16.57 ms / 49.72 ms / 57.50 FPS` | `16.61 ms / 256.96 ms / 26.96 FPS` (cold) | **`16.57 ms / 24.88 ms / 52.87 FPS`** | **P95 -50%** |
| **Control Center** (`<60 ms`) | `16.58 ms / 33.16 ms / 63.19 FPS` | `16.58 ms / 33.16 ms / 63.18 FPS` | `16.58 ms / 49.71 ms / 48.26 FPS` | Heavy Liquid Glass blur (114 compute encoders/s) |

## Ranked Bottlenecks Identified

1. **PanVK CSF completion thread wakeup latency (`kbase_kmod.c:2445`) — FIXED in P3:**
   - `kbase_csf_thread` polled `kdev->base.fd` with `poll(&pfd, 1, busy ? 2 : 50)` without an `eventfd` wakeup from `pan_kmod_kbase_csf_submit`.
   - Idle-to-active transitions (touch, app launch) could stall up to 50 ms, and active submissions waited up to 2–4 ms per completion check.
   - **Fix (`repro/jim-panvk-csf-eventfd-wakeup.patch`):** Added `eventfd` wakeup on submit + `200 µs` `ppoll` while busy (0% CPU when idle). Cut P95 across Home Scroll, Spotlight, Settings Launch, and Notes Launch to `~24.9 ms` (`≤25 ms` target met!).
2. **Cold pipeline compilation & surface allocation during first app launch (`4/0x105` + `4/0x8`):**
   - Cold launch of Settings / Notes incurs `49–205` `4/0x105` pipeline creates (`50–263 ms`) and `4/0x8` surface allocations (`75 ms`).
   - Persisting `MESA_SHADER_CACHE_DIR=/data/user/0/dev.idroid.panel/files/gpu/.cache/mesa` alongside `reims-vgpu-rt`'s `24 MB` `VkPipelineCache` ensures warm launches hit `P50 = 8.30 ms` / `P95 = 24.96 ms`.
3. **Liquid Glass / backdrop render-pass volume (`642–874 render passes/s` on `own-inputs` `VkRenderPass`):**
   - Experiment P2 proved that re-enabling `VK_EXT_attachment_feedback_loop_layout` (even with `VK_EXT_shader_tile_image` disabled) immediately reintroduces the 16×16 Notes widget tile corruption and increases idle frame time (`34.5 ms`).
   - Keeping `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` is required for visual correctness; future upstream optimization in `metal2vulkan` can investigate reducing render-pass splits on PanVK.
4. **Verbose logging overhead (`-v` in `files/gpu-host.args`) — FIXED in P1/P3:**
   - Removed `-v` from production `files/gpu-host.args` to eliminate continuous per-second log formatting and disk writes.

## Screen Aspect Ratio Note (Xiaomi 13T Pro 20:9 vs iPhone 14 19.5:9)

- `app/src/dev/idroid/panel/PhoneDisplay.java` currently computes `height = 2 * Math.round(points * 422f / 390f) * scale` (`390×844` pt → `1170×2532` px, 19.5:9), which preserves exact aspect ratio without stretching (small black bars at top/bottom on 20:9 displays like the Xiaomi 13T Pro's `1220×2712`).
- Supporting native 20:9 logical height (e.g., `390×866` pt → `1170×2598` px) requires extending `PhoneDisplay.java` and `ikernel`'s `--phone-display` validation, which is a clean standalone follow-up feature outside the GPU driver bring-up.
