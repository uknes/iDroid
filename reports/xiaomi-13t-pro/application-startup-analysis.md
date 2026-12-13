# Application Startup Latency Analysis (Xiaomi 13T Pro)

## Measured Cold vs Warm Startup Behavior

- **Cold launch (immediately after boot, before app shaders/surfaces are resident):**
  - Settings launch: `P95 = 140.97 ms`, `max = 422.61 ms` (run 1 after P3 boot).
  - Notes launch: `P95 = 66.38 ms`, `max = 331.54 ms` (run 1 after P3 boot).
  - `gpu-host.log` breakdown during cold launch:
    - `4/0x8` (surface / heap memory allocation): `3 calls = 74.8 ms`
    - `4/0x105` (command/pipeline creation, `submits 536:37–165`): `49.7–262.8 ms`
    - Guest `launchd` + `dyld` shared-cache page faults + `ikernel` process creation account for the remaining ~0.5–1.0 s before first app frame.
- **Warm launch (with `MESA_SHADER_CACHE_DIR` + `reims-vgpu-rt` `VkPipelineCache` + P3 CSF `eventfd` wakeup):**
  - Settings launch: **`P50 = 8.30 ms (120.5 FPS)`**, **`P95 = 24.96 ms`**, **`Mean = 53.52 FPS`** (down from `P95 = 256.98 ms` in E4 baseline — **90% reduction in P95 stall**).
  - Notes launch: **`P50 = 16.57 ms (60.4 FPS)`**, **`P95 = 24.88 ms`** (down from `P95 = 49.72 ms` — **50% reduction in P95 stall**).

## Active Device Configuration (Persistent Without USB)

- Driver: `/data/user/0/dev.idroid.panel/files/dev/exp-p3-csf-wake/libvulkan_panfrost.so`
- Driver SHA-256: `5b9833e686550ecaf4a1745d1e6db8793e5160f9623e345f6df619c9fa4e5654`
- `files/gpu-host.args`:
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
- Rollback to E4: point `--driver` back to `/data/user/0/dev.idroid.panel/files/dev/exp-e4-no-fbl`.
