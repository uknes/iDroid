# Changes in the development workspace

- Added a capability-checked optional PanVK candidate to iDroid's existing
  Vulkan driver selection. Its strict native-loader path rejects a missing
  driver or a different identity.
- Split out the native loader and hooks into the `shim` build target. APK
  packaging accepts a local PanVK driver with its notices, including when the
  build omits Turnip.
- Ported the Java driver-selection regression test and documented the
  matching-host/guest probe workflow.
- Prepared the alternate Mesa 27 driver's source-level CSF 1.18 compatibility
  patch. Full-device trials used a matching diagnostic library and linear
  gralloc allocation to obtain visible GPU composition on the Xiaomi.
- Kept fork main at `45d4d3555579f8559c50af30fed0b27c101c5cef`. The new
  local branch is based on the official v0.7.1 tag.
