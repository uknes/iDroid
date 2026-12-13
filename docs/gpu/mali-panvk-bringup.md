# Android PanVK bring-up

The iDroid Vulkan runtime requires `shaderInt64`. Metal buffer pointers use
Vulkan buffer device addresses, and translated shaders operate on those addresses
as 64-bit integers. The stock Xiaomi 13T Pro driver exposes buffer device addresses
but reports `shaderInt64 = 0`. Allowing the shaders through that check would leave
their integer and pointer operations unsupported.

The fork's v0.5 Mali bring-up introduced an optional PanVK driver and an explicit
identity check. This port retains those pieces alongside upstream's guarded
descriptors, optional blend and logic features, driver fallback settings, and
macOS device-loss handling. The driver choice is independent of the guest.

## Local build

Build the matching host, translator, and guest Metal bundle as described in
[the GPU build guide](../../gpu/README.md). Build the alternate-driver loader with
`scripts/build-gpu.sh shim`. It uses the same libadrenotools revision and hooks as
Turnip. The loader also applies to the shader compile helper.

The Android arm64 asset tested here is the bionic build in
[PanVK kbase v26.3.1](https://github.com/zenithblue-oss/panvk-kbase-android/releases/tag/panvk-kbase-v26.3.1).
Its SHA-256 is `62c2b3f98ca987d5ab50b6f01e2d2c1c5b3ee995fe93666aa5da9415f65c3348`.
The driver identifies as Mesa PanVK (Vulkan driver ID 20) with
`Mesa 26.3.0-devel (git-795ca7ff3e, p0175, 2026-10-31)`.
On the Xiaomi 13T Pro that build renders offscreen, while its Android swapchain
fails importing native buffers (`VK_ERROR_INVALID_EXTERNAL_HANDLE`). iDroid
uses it for guest apps while the guest compositor uses the CPU. Keep this mode
until Android swapchain creation and frame presentation pass on the target.

For a local APK build, pass `PANVK=/path/to/libvulkan_panfrost.so` and
`PANVK_NOTICES=/path/to/notices.txt` to `scripts/build-apk.sh`. Supply the source
and redistribution notices applicable to the exact binary before sharing an APK.
Standard builds omit PanVK. An APK must have a compatible signing certificate to
update an existing iDroid installation and preserve access to its guest data.

## Verify on a device

Use a fresh app-private test directory through `adb shell run-as dev.idroid.panel`
on a debuggable APK. Stage the matching host and compiler, the loader and hooks
beside the host executable, and PanVK in a driver directory with the basename
`libvulkan_panfrost.so`. Start the host with a test-only abstract socket:

```sh
./gpu-host --env IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so \
    --env IDROID_VULKAN_REQUIRE_DRIVER=1 --driver "$driver_dir" \
    -v @dev.idroid.panel.panvk-probe
```

The loader checks the enumerated physical device and requires driver ID
`VK_DRIVER_ID_MESA_PANVK`. Missing driver files or a different Vulkan driver fail
this attempt and allow the app to continue its normal fallback order.

Use the upstream `metaldev` and `metaltri` guest tests with the matching GPU
bundle. Check actual pixels, compute readback, and the GPU host log. Exercise
Android presentation and cold and sustained guest boots separately. On a v0.6
host, disable frame hints for MediaTek experiments because its thread list
predates the [upstream cap](https://github.com/tiann/iDroid/pull/1047).
