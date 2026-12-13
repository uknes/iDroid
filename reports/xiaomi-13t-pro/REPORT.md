# Xiaomi 13T Pro GPU bring-up handoff

**The phone was left running official iDroid v0.7.1 with experimental full GPU
composition enabled.** iOS reached a visible Home Screen, responded to input, and
Android received hardware buffers rendered by backboardd. The user reports that
it feels faster, but sees pixel errors, intermittent disappearing or reappearing
icons during swipes or changes, and occasional wrong colors. These artifacts
remain open. The full-mode result is an on-device bring-up result, with
production stability and visual correctness still unverified.

## What changed on the phone

- The APK was updated in place using `adb install -r`, from official v0.6
  (310) to official v0.7.1 (426). Two initial downloads failed integrity
  verification. The accepted APK came from the official release workflow,
  matched the published SHA-256, and had the same signing certificate as the
  installed v0.6. The device tree and launchd hashes were unchanged and the
  guest disk stayed installed.
- v0.7.1 remains the official APK with app-private GPU boot arguments. The final
  proof driver is derived from JimVulkan Mesa 27 r10 and has the CSF 1.18
  queue-group request adjustment. The app sets `MESA_GRALLOC_LINEAR=1`, and
  **backboardd is included in GPU rendering**. No experimental APK was installed.
- The firmware-copy request was canceled. The downloaded test IPSW was not
  established as the original installed source. No completed firmware backup
  was produced and the phone's file was left alone.

## What the device tests established

| Path | Observed result |
| --- | --- |
| Official ARM stock, v0.6 and v0.7.1 | Vulkan 1.3.219, ARM r38p1. Native presentation and exact pixels pass. Missing `shaderInt64` blocks iDroid's Metal hardware runtime. |
| Zenithblue PanVK v26.3.1 | Mesa ID 20, Vulkan 1.4.363. Exact 64-bit buffer-address compute, Metal triangle, compute and IOSurface tests passed. Full GPU startup produced a black screen because native buffer import failed at `vkCreateSwapchainKHR` with `VK_ERROR_INVALID_EXTERNAL_HANDLE`. The same driver could run guest GPU work with CPU composition. |
| JimVulkan Mesa 27 r10 as published | Correct PanVK identity. `vkCreateDevice` failed because the Mali CSF 1.18 kernel rejected the newer queue-group request with `ENOTTY`. |
| JimVulkan r10 with the CSF 1.18 test adjustment | Logical-device creation, exact 64-bit physical addressing, swapchain, and buffer delivery passed. Android GLES still read transparent black from the presented buffers. The user saw this black screen after boot. |
| JimVulkan r10 CSF 1.18 with linear gralloc usage | Android read exactly RGBA `(255, 64, 128, 255)` at all three positions in the isolated Vulkan-to-Android pixel test. The full iDroid boot reached visible Home Screen in about 20 seconds. The host recorded backboardd render passes and up to 68 buffers sent to Android in a 1.01-second window during interaction. The Home Screen was visible and page navigation was exercised. |

The linear setting changes the gralloc layout selected for the surface. PanVK
still executes the render commands and produces the Android buffer on the GPU.
GPU work includes the guest compositor in the final setup, while the CPU
continues to execute OS instructions, scheduling and driver calls.

## Source and evidence

- [Final full-GPU Home Screen](screenshots/panvk-v071-full-gpu-home.png),
  [final GPU host log](gpu-host-v071-full-gpu-final.log) and [test matrix](test-results.md)
- [Black output despite frame delivery](android-wsi-panvk-csf118-pixels.log)
  and [correct linear-buffer pixels](android-wsi-panvk-csf118-linear-usage-pixels.log)
- [Official APK update](official-update.log), [stock Vulkan capabilities](vulkan-stock.json),
  [PanVK physical address test](vulkan-runtime-csf118-diagnostic-shim.log)
  and [measured frame samples](benchmark-results.json)
- [Device setup and rebuild handoff](repro/full-gpu-setup.md),
  [CSF 1.18 source patch](repro/jim-panvk-csf-1.18.patch) and
  [remaining issues](remaining-blockers.md)
- [Upstream comparison](upstream-comparison.md) and [v0.5 migration](v05-to-v06-migration.md)

The local iDroid integration branch `gpu/xiaomi-13t-pro-v071` is based on
`685e40306781170c75f1e2fef44cac36e6cfe705`. The historical checkpoint is
`4aa35485d67ac129c5e56d8fd58a756a97e03a35`. The JimVulkan source patch
applies to `58f2c55854bd48b18df756edb11f187af9cd2fde`. At the user's stop
request, background source-build preparation was stopped before a driver
rebuild completed. The currently running diagnostic driver was verified on
this phone. No development commit was signed off or pushed.

Official APK provenance: [v0.7.1 release](https://github.com/tiann/iDroid/releases/tag/v0.7.1),
[release build](https://github.com/tiann/iDroid/actions/runs/49119193314) and
[artifact](https://github.com/tiann/iDroid/actions/runs/49119193314/artifacts/16678860717).
