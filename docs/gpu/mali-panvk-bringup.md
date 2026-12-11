# Experimental PanVK bring-up

The Xiaomi 13T Pro (Dimensity 9200+, Mali-G715 Immortalis MC11) refuses the
stock driver in the v0.5 graphics probe: `VK_EXT_robustness2`, `shaderInt64`,
`nullDescriptor`, `logicOp` and `dualSrcBlend` are missing. The Redmi K60
Ultra report [#55](https://github.com/tiann/iDroid/issues/55) describes the
same SoC and GPU; [#28](https://github.com/tiann/iDroid/issues/28) tracks Mali.
This is a driver limitation, not a reason to weaken the runtime's floor.

The Adreno 740 investigation explains why `shaderInt64` is not optional:
the translator uses 64-bit device addresses. [#64](https://github.com/tiann/iDroid/pull/64)
explores typed stand-ins for null descriptors but does not establish support
for this device. Do not spoof feature bits or assume that a passing probe
means the system can render correctly.

## Isolated host probe before building an APK

The fork-only Mali host probe workflow builds the Android GPU host and loader
on Linux, without Xcode or an iOS firmware. Its artifact does not contain an
APK or the third-party PanVK binary. Download and unpack the artifact from
the fork's Actions tab. On a computer with adb and bash (Git Bash on Windows),
connect the Xiaomi, authorize USB debugging, and run from the extracted folder:

```sh
bash probe-panvk.sh .
```

The script downloads the exact Android arm64 PanVK 26.3.1 release binary
from the driver's publisher and verifies the published SHA-256. It stages
only a dedicated probe directory under the installed debuggable iDroid app,
runs the host as that app's user and captures `panvk-probe.log`. It does not
install an APK, change the firmware, or require root. Send the full log
even if the probe fails. The expected positive evidence is the actual
Mesa PanVK driver identity plus the host's listening message, not a green
check from the stock driver. A probe result does not prove Metal rendering.

The workflow and pinned download are experimental fork infrastructure.
Do not include them in an upstream PR unless the maintainers want them.

## Experimental build

[PanVK on Android kbase](https://github.com/zenithblue-oss/panvk-kbase-android)
lists Mali-G715 (Valhall v11) support. A bionic arm64 Android ICD with the
appropriate kbase UAPI and Android native buffer support is needed, not a
glibc or desktop DRM build. The existing loader shim is an experimental
candidate; neither its Mali behavior nor PanVK's compatibility with
metal2vulkan has been established on the Xiaomi.

Prepare the normal build components as described in
[building.md](../building.md) and [gpu/README.md](../../gpu/README.md),
including `scripts/build-gpu.sh driver` (which builds the loader shim).
Then, for a local development build only:

```sh
PANVK=/absolute/path/libvulkan_panfrost.so \
PANVK_NOTICES=/absolute/path/driver-notices.txt \
scripts/build-apk.sh
```

Use a pinned, source-identifiable Android driver with all applicable license
notices. Keep its source revision and SHA-256 with test results. No driver
is fetched automatically or committed. Normal builds do not include PanVK.
The app tries the system driver first, then the packaged alternatives,
remembering the successful candidate until a system or app update. PanVK's
loader must not silently fall back to the stock driver. The shim checks the
actual Vulkan 1.2 driver identity (`VK_DRIVER_ID_MESA_PANVK`) in a temporary
instance before the runtime initializes. The same capability probe and CPU
fallback as before apply. This identity check is not a rendering test.

Do not replace any system libraries. Follow the project's signing and
[trademark rules](../../TRADEMARKS.md) before distributing a changed APK.
Keep a separate copy of the IPSW and do not uninstall the official app to
test this branch unless you have backed up its data.

## Verification

Host-side driver selection regression (no Android SDK needed):

```sh
out=$(mktemp -d)
javac --release 8 -d "$out" app/src/dev/idroid/panel/GpuDriver.java tests/app/GpuDriverTest.java
java -cp "$out" dev.idroid.panel.GpuDriverTest
rm -rf "$out"
```

On the physical device, first record the exact Android build, kernel and
Vulkan capabilities (these commands are read-only):

```sh
adb shell getprop ro.product.model
adb shell getprop ro.soc.model
adb shell getprop ro.build.fingerprint
adb shell uname -r
adb shell cmd gpu vkjson > vulkan-stock.json
```

Use the first-run graphics probe and share its logs before restarting.
Verify that `libidroid_vulkan` reports the actual PanVK device and driver ID
20, that the GPU host accepts its device and that the compiler helper uses
the same ICD. A stock-driver
capability dump does not prove what the alternate ICD exposes.

Only after the probe succeeds, boot the full system, then run the existing
Metal tests in [gpu/README.md](../../gpu/README.md) against the app's firmware.
Test triangle/compute readback, surfaces, blending, Home Screen, Settings,
Safari, background/resume and repeated boots; check GPU host logs for
refused pipelines, device loss and aborts. Compare against CPU fallback,
and check stock/Turnip on a supported device for regression. A successful
host start alone is not an acceptance criterion.

Status: experimental loader and packaging path only. No physical Xiaomi
result, full APK build or GPU performance result is claimed here.
