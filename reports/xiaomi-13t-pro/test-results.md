# Validation on the Xiaomi 13T Pro

| Check | Result |
| --- | --- |
| Installed package | iDroid v0.6, version code 310. APK SHA-256 matches the official release. Android signature verification passed. |
| Stock Vulkan | ARM r38p1, Vulkan 1.3.219, driver ID 9. Instance, physical-device enumeration and logical-device creation passed. BDA present, `shaderInt64` absent. |
| Official v0.6 Metal runtime | Isolated GPU host rejected the stock device specifically for missing `shaderInt64`. |
| Official v0.7.1 update | Verified published checksum and matching certificate, then installed over v0.6 with `adb install -r`. Existing firmware markers matched after the update and iOS booted again. |
| Official v0.7.1 with stock ARM | Isolated GPU host again refused for missing `shaderInt64`. The official app could boot and display Settings through CPU rendering. |
| v0.7.1 PanVK boot, GPU compositor | GPU work completed, but no frame presented visibly. A standalone WSI test isolated the native-buffer import failure at swapchain creation. |
| v0.7.1 PanVK boot, CPU compositor | Home Screen reached, Settings launched and responded to touch, and the GPU host recorded actual guest command completion. |
| Mesa 27 r10 with CSF 1.18 request | Strict driver ID 20, logical device creation, exact 64-bit compute result and Android swapchain passed. The Android GLES control read transparent black from that driver's default gralloc buffer. |
| Mesa 27 r10 with CSF 1.18 request and linear gralloc usage | Android GLES sampled the exact expected RGBA at all three positions. iDroid booted to a visible Home Screen and responded to page navigation with backboardd completing GPU render passes. User reported visual artifacts during transitions. |
| PanVK direct ICD and Android loader | Both enumerated one Mali-G715, Mesa PanVK ID 20, Vulkan 1.4.363, with `shaderInt64` and BDA. Logical-device creation passed. |
| Strict loader regressions | New Android arm64 shim accepted PanVK by ID; the same test without the PanVK library failed to resolve `vkCreateInstance`. Stock and Turnip retain the upstream loader fallback path. No physical Adreno regression device was used. |
| GPU compute, BDA and readback | Created and mapped a 64-byte coherent allocation. GPU used a 64-bit pointer plus an offset for a 64-bit read/modify/write. Expected and observed `0x8b45de96523c9eef`; adjacent sentinel preserved. Passed directly and through the shim. |
| Matching v0.6 Metal stack | `metaldev` obtained an `RgfxMetalDevice`. `metaltri` passed all four 4,032-pixel checks and its 1,024-word compute check. `metalsurf` passed 5,954 pixels on a shared IOSurface; teardown reported one surface block held after a release status of 5. |
| GPU host memory | Startup diagnostics reported 16 MiB private allocations, rising to 32 MiB in the idle host sample before teardown. The runtime did not run a guest workload in that allocation sample. |
| Java | Original v0.5 selection test, migrated test, and Android app Java compilation passed. Android resource generation passed. |
| Native build | New shim and pinned libadrenotools/hooks were compiled with CMake, Ninja and available NDK 27.1. The standalone Vulkan probe and its SPIR-V were rebuilt locally. |
| Shell and whitespace | Bash and POSIX shell syntax checks passed for the two changed build scripts. `git diff --check` passed. |
| Android swapchain and hardware buffer | Stock presented to an `AImageReader` and returned an Android hardware buffer. PanVK failed at swapchain creation with `VK_ERROR_INVALID_EXTERNAL_HANDLE`. The reader's size, format, and default usage matched iDroid's. |

The matching `metaltri` fixture's program and shader source blobs match v0.6.
It came from [upstream CI run 48977752528](https://github.com/tiann/iDroid/actions/runs/48977752528)
and [artifact 16618326678](https://github.com/tiann/iDroid/actions/runs/48977752528/artifacts/16618326678).
The reports contain both an initial fixture run and the run with the confirmed
v0.6 shader source. The newer fixture included two unused surface shaders.
Both runs used the signed v0.6 host, runtime and exact installed guest bundle.

The Metal runtime also logged a device color-conversion precision note. The
integer and pixel comparisons above passed, while broader coverage is needed
for the stated precision caveat and IOSurface teardown behavior.

The v0.7.1 Metal triangle also passed with the matching v0.7.1 host, runtime
and guest bundle. The guest shader sources matched the fixture from
[run 49121127745](https://github.com/tiann/iDroid/actions/runs/49121127745).
