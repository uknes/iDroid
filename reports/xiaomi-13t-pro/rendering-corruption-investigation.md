# Rendering Corruption Investigation (Xiaomi 13T Pro / PanVK)

## Reproduced defects (before fix)

1. **Red-and-black frames (`R > 0, G = 0, B = 0`)** on Settings and Home Screen whenever `backboardd` performed partial/static compositing (`28/58` frames in baseline recording, `21/70` in E3).
2. **16×16 blocky yellow/gray tile corruption** on the Notes Home Screen widget header.
3. **Purple static noise** in the Display & Brightness Liquid Glass top navigation bar (`CABackdropLayer`).
4. **Missing Home Screen wallpaper** and hidden Liquid Glass UI elements.
5. **`backboardd` pipeline refusal** in `gpu-host.log`:
   `Translation-Format-TwoPlaneBlend` on attachment format `550` (`fixed_frag_lph_cph`).

## Isolation methodology

1. **Isolated WSI & Android bridge (`repro/wsi_regression.c`):**
   - Verified 12 multi-frame tests (alternating colors, checkerboard, gradients, moving rects, `LOAD_OP_LOAD` partial updates, alpha blending, sRGB/UNORM, sample-after-render, CRC aliasing, 2× recreation, odd width `1171×2532`) with both pre-present Vulkan readback and Android GLES readback. All 12 passed with `vk_bad=0, gles_bad=0`.
2. **Controlled PanVK debug flag ablation (E1–E3):**
   - `PANVK_DEBUG=no_crc,noafbc` (E1): All visual glitches persisted.
   - `PANVK_DEBUG=sync,implicit_others_inv,no_crc,noafbc` (E2): All visual glitches persisted; captured a razor-sharp partial-damage boundary at `x=768, y=1304` separating newly drawn normal pixels from corrupted red-and-black pixels.
   - `PANVK_DEBUG=linear` (E3): Wallpaper appeared, but red-and-black Settings frames (`21/70`) and Notes widget blocks persisted.
3. **Root cause attribution (E4):**
   - PanVK exposes `VK_EXT_attachment_feedback_loop_layout = true` and `VK_EXT_shader_tile_image = true` on `PAN_ARCH >= 9`.
   - `metal2vulkan` therefore selected its dynamic-rendering feedback-loop + `OpColorAttachmentReadEXT` path instead of its `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` path.
   - On the dynamic-rendering path, `metal2vulkan` leaves `input_attachments` empty and refuses `TwoPlaneBlend` (`RGB10A8_2P_XR10`) for `backboardd` (`fixed_frag_lph_cph`), and Core Animation's Liquid Glass / backdrop / widget passes corrupted output on PanVK.
   - Disabling `EXT_attachment_feedback_loop_layout` (Experiment E4, `repro/jim-panvk-disable-feedback-loop-layout.patch`) routed `metal2vulkan` onto the `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` path (matching Adreno 840 and Mali-G715 stock ARM).

## Verified result after E4

- `backboardd` `TwoPlaneBlend` refusals: **0**.
- Red-and-black frames across 74-frame Settings & Home Screen recordings: **0/74**.
- Notes widget header: **clean solid yellow gradient, 0 corrupt tiles**.
- Spotlight / Liquid Glass blur & wallpaper: **clean, all UI elements visible**.
- Multi-frame WSI regression suite (`wsi_regression`): **12/12 PASS**.

## Recommended upstream placement

- **In `metal2vulkan` (`gpu/patches/metal2vulkan`):** Prefer `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` over `feedback_loop` on `VK_DRIVER_ID_MESA_PANVK` (or whenever `TwoPlaneBlend` + `rasterizationOrderColorAttachmentAccess` are needed), so unmodified upstream PanVK works without stripping `VK_EXT_attachment_feedback_loop_layout`.
- **In `JimVulkan/mali-panvk`:** Submit `repro/jim-panvk-csf-1.18.patch` for Mali CSF 1.7–1.18 kernel UAPI compatibility.
