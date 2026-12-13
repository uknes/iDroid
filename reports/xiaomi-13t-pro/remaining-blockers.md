# Remaining items before upstream merge

1. **Sustained 60+ FPS optimization:**
   - Active animations currently reach **P50 60.3 FPS (16.58 ms)** and **81–108 host buffers/s**, with occasional spikes (`P95 49.72 ms`) during cold pipeline compilation or heavy Liquid Glass blur passes.
   - Next optimizations to evaluate: warm pipeline-cache persistence, `kbase` async submission overhead (`panvk_AcquireImageANDROID`), and whether `metal2vulkan` can keep `own-inputs` `VkRenderPass` fast while reducing render-pass count.
2. **Move E4 workaround from PanVK into `metal2vulkan` (`floor.rs`):**
   - Preferring `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` on `VK_DRIVER_ID_MESA_PANVK` avoids disabling `VK_EXT_attachment_feedback_loop_layout` inside PanVK itself.
3. **Long-duration stress & CI verification:**
   - Run 30-minute thermal/stability soak, 5× cold-boot verification, and GitHub Actions CI for full APK + Rust `metal2vulkan` + `reims-vgpu` build.
4. **Human DCO sign-off (`Signed-off-by:`):**
   - Required before committing and pushing PRs to `uknes/iDroid` and `tiann/iDroid`.
