# Reproducing the Xiaomi full-GPU diagnostic

## Driver inputs

- JimVulkan Mesa 27 r10, release `v1.6.0`, commit
  `58f2c55854bd48b18df756edb11f187af9cd2fde`.
- Published archive SHA-256
  `7e97db4d79d81ec9461d1e0676b62a865561cb56e21c151693aa25ffbe749f1c`.
- Published library SHA-256
  `80acd461bdf07f5fb99af5c7f516e272103340b6775c22dcd347a6d418c7ac0d`.
- Diagnostic library used on the phone SHA-256
  `14a52567d7f31e4e476d6ca014864003755f39ace2388809b6a4c88862950aa8`.

The diagnostic changed the queue-group request from `0xc070803a` to
`0xc028803a`, matching the handset's CSF 1.18 ABI. Input fields and Vulkan
feature reporting were left intact. The source-level change attempts the
40-byte request only after the current ioctl returns `ENOTTY`, so modern
drivers keep their normal request. The patch applied cleanly to the release
source. The source rebuild was stopped before completion.

The on-device proof used the published r10 binary with the single request
immediate changed after checking the exact source binary's SHA-256 and
matching disassembly. It is a diagnostic result with a source patch, without
a redistributed diagnostic binary.

Sources: [JimVulkan release v1.6.0](https://github.com/JimVulkan/mali-panvk/releases/tag/v1.6.0)
and [CSF UAPI layouts](https://github.com/zenithblue-oss/panvk-kbase-android/blob/main/worklogs/driver-remaining/110-kbase-csf-uapi-layouts.md).

## iDroid settings used in the successful test

The official v0.7.1 APK loads the test library named
`libvulkan_panfrost.so` from an app-private directory under `files/dev`.
Its `files/gpu-host.args` contains one argument per line:

```text
--env
IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so
--env
MESA_GRALLOC_LINEAR=1
--driver
<absolute-app-private-driver-directory>
-v
```

The full mode uses the normal compositor setup. The earlier hybrid test used
`--gpu-not backboardd` in `files/ikernel.args`. That file is absent in the
final full mode. The v0.7.1 APK, firmware, and guest disk stay in place.

## Validation order

1. Use the strict loader with `vk-probe.c` and `bda.comp` to require actual
   Mesa PanVK driver ID 20 and verify shaderInt64 with real GPU readback.
2. Use `wsi-pixel-probe.c` with the Android loader and the real
   `AImageReader` format, usage and size. Verify native buffer delivery
   and expected colors sampled by Android GLES.
3. Boot iOS and verify visible Home Screen, not only readiness and frame
   delivery logs. Compare screenshots during swipes and app transitions.

The usable hybrid configuration is preserved separately in the diagnostic
directory, should a later test need to restore it. No system GPU libraries
were replaced.
