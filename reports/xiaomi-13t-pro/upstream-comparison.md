# Upstream comparison

iDroid v0.6 is `bb5e85dde574eee6d9bfb25d044f6c4ae754efa7`. v0.7.1 is
`685e40306781170c75f1e2fef44cac36e6cfe705`, and matched upstream main when checked
on December 13, 2026 UTC. It is the latest stable tag and was selected for the
development branch. It retains the Mali capability work, fixes installed
GPU-bundle permissions and carries the MediaTek frame-hint thread cap.

| Upstream change | Source check and relevance |
| --- | --- |
| [#163](https://github.com/tiann/iDroid/pull/163), `905be2f` | Relaxed other optional capabilities for Mali-G715 on a Pixel 9a with r54p3 and for newer Mali. GPU family alone does not determine feature availability. |
| [#541](https://github.com/tiann/iDroid/pull/541), `f6b8f10` | `0028` in the metal2vulkan series makes robustness2/native null descriptors optional using substituted descriptors, occupancy tracking and guarded texture accesses. |
| [#770](https://github.com/tiann/iDroid/pull/770), `965e64a` | `0034` makes `logicOp` and `dualSrcBlend` optional at device creation. Pipelines that need an absent feature can still fail. |
| [#549](https://github.com/tiann/iDroid/pull/549), `946a790` | The runtime can use eligible non-coherent host-pointer imports with explicit coherence handling. |
| [#903](https://github.com/tiann/iDroid/pull/903), `7b300e9` | Records a Mali-G615 MC6 result on the Motorola Edge 60 Pro. It is a capability data point for a different GPU and driver. |
| [#28](https://github.com/tiann/iDroid/issues/28) and [#55](https://github.com/tiann/iDroid/issues/55) | Mali device reports include driver-dependent capabilities and a Redmi K60 Ultra with the same SoC/GPU family. The stock Xiaomi 13T Pro capability dump and isolated v0.6 refusal are the evidence for this phone. |
| [#1047](https://github.com/tiann/iDroid/pull/1047), `26d5f75` | Caps frame-hint thread lists at 32 after a v0.6 MediaTek power HAL panic. Use the upstream cap or disable hints on a pre-fix host. |
| [#1354](https://github.com/tiann/iDroid/pull/1354), `685e403` | v0.7.1 restores readability and execute permissions on guest GPU files and includes this fix in the official stable release. |

The stock driver exposes buffer device addresses, while the translator still
requires shader-side 64-bit integers. A split-32-bit arithmetic implementation
would also have to implement Metal's pointer representation, casts, offset
propagation and physical addressing for the runtime's generated shaders. The
stock driver remains a candidate if an official firmware or game driver exposes
the full capability set. This phone reports a MediaTek game-driver package, but
the tested stock device was the system ARM driver; no global driver setting was
changed. The open implementation tested here already runs the required physical
addressing operation, making shader lowering a lower-priority engineering route.

The pinned PanVK release remains the latest stable release in its repository.
The upstream notes list one Android arm64 bionic binary for several kbase
generations. The tested asset provides both a direct ICD entry point and
Android's HAL export. The native loader through libadrenotools keeps Android's
loader in the presentation path, while direct ICD loading is useful for
isolating capability and execution failures. The latter requires separate WSI
integration for app presentation.

Sources: [iDroid v0.7.1](https://github.com/tiann/iDroid/releases/tag/v0.7.1),
[PanVK kbase v26.3.1](https://github.com/zenithblue-oss/panvk-kbase-android/releases/tag/panvk-kbase-v26.3.1),
[upstream Vulkan requirements](https://github.com/tiann/iDroid/blob/v0.7.1/docs/gpu/adreno-740-turnip.md).
