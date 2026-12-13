# Reproducible PanVK Source Build Procedure

## Pinned source inputs

- Upstream repository: `https://github.com/JimVulkan/mali-panvk`
- Release tag: `v1.6.0` (Mesa 27.0.0-devel r10)
- Exact commit: `58f2c55854bd48b18df756edb11f187af9cd2fde`
- Applied patches:
  1. `repro/jim-panvk-csf-1.18.patch` — ABI-aware fallback from 112-byte `KBASE_IOCTL_CS_QUEUE_GROUP_CREATE` (`0xc070803a`) to 40-byte CSF 1.7–1.18 prefix (`0xc028803a`) on `ENOTTY`, preserving modern kernel behavior.
  2. `repro/jim-panvk-disable-feedback-loop-layout.patch` — disables `EXT_attachment_feedback_loop_layout` / `EXT_attachment_feedback_loop_dynamic_state` for current v0.7.1 `metal2vulkan` compatibility until `metal2vulkan` prefers `own-inputs` `VkRenderPass` on PanVK.

## Build environment (WSL2 Ubuntu 24.04 + local Android NDK 27.1 sysroot)

Prerequisites installed in WSL Ubuntu 24.04:
- `meson >= 1.4.0` (installed via `pip3`: Meson 1.12.1)
- `ninja-build`, `python3-mako`, `python3-packaging`, `python3-yaml`, `pkg-config`, `glslang-tools`, `flex`, `bison`
- `llvm-20-dev`, `libclang-20-dev`, `libclc-20-dev`, `libllvmspirvlib-20-dev`, `clang-20`, `lld-20`
- Local Android NDK 27.1.12297006 sysroot (`aarch64-linux-android`, API 31)

Note on `abi_override/__config_site` with NDK 27.1:
Generate `gralloc/abi_override/c++/v1/__config_site` from NDK 27.1's own `sysroot/usr/include/c++/v1/__config_site` with `sed 's/__ndk1/__1/g'` so `_LIBCPP_HAS_MUSL_LIBC` matches LLVM 18's `#ifdef` checks while preserving the platform `__1` C++ ABI namespace for `u_gralloc_imapper5_api.cpp`.

## Verified build outputs

| Build | Patches | Size (bytes) | SHA-256 | ELF `NEEDED` |
| --- | --- | ---: | --- | --- |
| Clean CSF 1.18 | `jim-panvk-csf-1.18.patch` | 18,766,608 | `f668975cb2cfaea65f0ee9829acd3ab1a7be9fcbd2939648f3dd2c20276c4a1f` | `libhardware.so`, `liblog.so`, `libnativewindow.so`, `libsync.so`, `libm.so`, `libc++.so`, `libdl.so`, `libc.so` |
| E4 (full-GPU clean) | CSF 1.18 + disable feedback-loop | 18,766,560 | `3f5649beea4f39f1eff18c0acadd5ffc46df5683294f1e3ed96eb32f5f812c64` | Same |

Both builds pass 12/12 tests in `repro/wsi_regression.c` with `Driver ID 20` (`PanVK-G715-Immortalis MC11`, `Mesa 27.0.0-devel (git-58f2c55854)`, `Vulkan 1.4.363`).
