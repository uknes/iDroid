# Xiaomi 13T Pro — Session Handoff (Antigravity)

**Status:** Full-GPU hardware composition on Xiaomi 13T Pro (`23078PND5G`, Mali-G715 Immortalis MC11, CSF 1.18, Android 16) is now **visually clean, reproducibly built from source, and running on-device with zero USB dependency**.

## Summary of verified breakthroughs in this session

1. **Reproducible PanVK source build completed (no manual binary patching).**
   - Built `libvulkan_panfrost.so` from `JimVulkan/mali-panvk` commit `58f2c55854bd48b18df756edb11f187af9cd2fde` in WSL Ubuntu 24.04 using native `clang-20` + `lld-20` against the local Android NDK 27.1 sysroot (`api-31`, `aarch64-linux-android`).
   - Clean CSF 1.18 build SHA-256: `f668975cb2cfaea65f0ee9829acd3ab1a7be9fcbd2939648f3dd2c20276c4a1f` (`18,766,608` bytes).
   - Experiment E4 build SHA-256: `3f5649beea4f39f1eff18c0acadd5ffc46df5683294f1e3ed96eb32f5f812c64` (`18,766,560` bytes).
2. **Multi-frame WSI & feature regression suite (`repro/wsi_regression.c`, `repro/panvk_feature_probe.c`, `repro/load_op_probe.c`).**
   - **12/12 multi-frame WSI tests passed** (`vk_bad=0`, `gles_bad=0`) covering 12-frame alternating colors, checkerboard, RGBA gradients, moving rects with swapchain reuse, `LOAD_OP_LOAD` partial updates, alpha blending, sRGB vs UNORM, sample-after-render, CRC memory aliasing, 2× surface recreation (`780×1688`), and odd width (`1171×2532`).
   - **14/14 dynamic-rendering `LOAD_OP_LOAD`** and **8/8 `VK_EXT_shader_tile_image` + `dualSrcBlend`** tests passed across `RGBA8_UNORM`, `BGRA8_UNORM`, `A2R10G10B10_UNORM_PACK32`, and `RGBA16_SFLOAT`.
3. **Root cause isolated and fixed for all visual glitches.**
   - Eliminated AFBC (`noafbc`), Transaction Elimination CRC (`no_crc`), async sync/cache races (`sync,implicit_others_inv`), and u-interleaved tiling (`linear`) as causes of the red-and-black Settings frames and 16×16 Notes widget header corruption.
   - Isolated the cause via `gpu-host.log` (`TwoPlaneBlend` refusal on `format 550`, `fixed_frag_lph_cph` in `backboardd`) + Experiment E4: PanVK advertising `VK_EXT_attachment_feedback_loop_layout` routed `metal2vulkan` onto its dynamic-rendering feedback-loop path instead of its proven `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` path.
   - Disabling `EXT_attachment_feedback_loop_layout` (Experiment E4) immediately eliminated:
     - Red-and-black Settings/Home frames (**0/74 frames** vs 21/70 and 28/58 before).
     - 16×16 blocky yellow/gray tile corruption on the Notes widget header.
     - Purple static noise in the Display & Brightness Liquid Glass navigation bar.
     - Missing wallpaper and hidden Liquid Glass UI elements.
     - `TwoPlaneBlend` pipeline refusals in `backboardd` (**0 refusals**).
4. **Measured performance (SurfaceFlinger actual-present timestamps & host delivery).**
   - Active Home Screen swipe animation frames (`<60 ms`): **P50 = 16.58 ms (60.3 FPS)**, **Mean = 47.0 FPS**, **Min = 8.26 ms (121 FPS)**, **P95 = 49.72 ms** (up from 18.17 FPS in hybrid mode).
   - Host-to-app display delivery during active interaction: **81–108 frames/s**, **0 dropped frames**.
   - Thermal state: GPU `58.9 °C`, `mStatus = 0` (normal).
5. **Device persistence & rollback.**
   - Official v0.7.1 APK and iOS 27.2.1 firmware remain 100% intact.
   - Phone is left running Experiment E4 (`/data/user/0/dev.idroid.panel/files/dev/exp-e4-no-fbl/libvulkan_panfrost.so`) via `files/gpu-host.args`, which persists across app restarts and works **without USB debugging**.
   - Rollback to previous Codex diagnostic driver: `cp files/dev/xiaomi-final-panvk-1797175190341877100/full-gpu-host.args.bak files/gpu-host.args`.

## Experiment matrix

| ID | Driver SHA-256 (prefix) | Config | Hypothesis | Observed result | Conclusion |
| --- | --- | --- | --- | --- | --- |
| Baseline | `14a52567` (diag) | `MESA_GRALLOC_LINEAR=1` | Baseline reproduction | 28/58 red-only Settings frames; missing wallpaper; Notes 16×16 blocks | Reproduced |
| E1 | `14a52567` (diag) | `PANVK_DEBUG=no_crc,noafbc` | CRC or AFBC corruption | 13/60 red-only frames; Notes blocks remain; purple nav-bar noise | Ruled out CRC/AFBC |
| E2 | `14a52567` (diag) | `PANVK_DEBUG=sync,implicit_others_inv,no_crc,noafbc` | Async race / cache inv | Half-screen red-and-black at `x=768, y=1304`; Notes blocks remain | Ruled out sync race |
| E3 | `14a52567` (diag) | `PANVK_DEBUG=linear` | U-interleaved tiling | Wallpaper appeared; 21/70 red-only frames + Notes blocks remain | Ruled out tiling |
| SrcClean | `f668975c` (src) | `MESA_GRALLOC_LINEAR=1` | Reproducible source build | 12/12 WSI regression tests pass (`vk_bad=0, gles_bad=0`) | Verified source build |
| **E4** | **`3f5649be` (src)** | **`EXT_attachment_feedback_loop_layout=false` + `MESA_GRALLOC_LINEAR=1`** | **Route `metal2vulkan` to `own-inputs` `VkRenderPass` + `raster_order`** | **0/74 red frames; Notes widget clean; Liquid Glass clean; 0 `TwoPlaneBlend` refusals; 12/12 WSI pass; P50 60.3 FPS (81–108 buf/s)** | **Root cause confirmed & fixed** |
