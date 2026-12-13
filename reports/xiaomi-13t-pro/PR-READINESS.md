# PR Readiness & Contribution Split

## Contribution A — PanVK upstream (`JimVulkan/mali-panvk`)
- **Ready:** `reports/xiaomi-13t-pro/repro/jim-panvk-csf-1.18.patch`
  - ABI-aware `ENOTTY` fallback from 112-byte to 40-byte `KBASE_IOCTL_CS_QUEUE_GROUP_CREATE` for Mali CSF 1.7–1.18 kernels.
  - Preserves modern CSF 1.19+ behavior; zero hardcoded device names.

## Contribution B — iDroid alternate PanVK driver integration (`tiann/iDroid`)
- **Ready (local working tree, awaiting human DCO sign-off):**
  - `app/src/dev/idroid/panel/GpuDriver.java`: capability-checked optional `PANVK` candidate with full GPU composition (`needsCpuCompositor() == false`) and `MESA_GRALLOC_LINEAR=1`.
  - `app/src/dev/idroid/panel/Gpu.java` & `Kernel.java`: clean driver ordering and fallback.
  - `gpu/host/vulkan_shim.c`: strict PanVK identity check (`VK_DRIVER_ID_MESA_PANVK`) when `IDROID_VULKAN_REQUIRE_DRIVER=1`.
  - `scripts/build-gpu.sh` & `scripts/build-apk.sh`: optional PanVK packaging and `shim` target.
  - `tests/app/GpuDriverTest.java`: updated and passing (`GpuDriverTest: passed`).

## Contribution C — `metal2vulkan` rendering correctness on PanVK (`gpu/patches/metal2vulkan`)
- **Recommended next PR:** Prefer `own-inputs` `VkRenderPass` + `VK_EXT_rasterization_order_attachment_access` over `VK_EXT_attachment_feedback_loop_layout` on `VK_DRIVER_ID_MESA_PANVK` in `floor.rs`, eliminating `TwoPlaneBlend` refusals and Liquid Glass / backdrop / widget corruption on unmodified upstream PanVK.

## APK signing & installation note
- Locally built APKs cannot overwrite (`adb install -r`) the official `tiann/iDroid` release APK because Android requires the same signing certificate (owned by `tiann/iDroid` release CI).
- Until the PR is merged and built by official CI, the Xiaomi 13T Pro runs the official v0.7.1 APK with the source-built PanVK driver staged in `files/dev/exp-e4-no-fbl/` and configured via `files/gpu-host.args` — this persists across reboots and works without USB debugging.
