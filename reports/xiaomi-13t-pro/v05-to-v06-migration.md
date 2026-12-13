# Migration from the v0.5 fork

The local checkpoint `checkpoint/mali-v05-ci` points to
`4aa35485d67ac129c5e56d8fd58a756a97e03a35`. GitHub reports success for its
[native compilation run](https://github.com/uknes/iDroid/actions/runs/48842102358)
and provides the [old host artifact](https://github.com/uknes/iDroid/actions/runs/48842102358/artifacts/16552374602).
The integration work is in the working tree on `gpu/xiaomi-13t-pro-v071`.

| v0.5 component | Disposition |
| --- | --- |
| Stock Vulkan, Turnip fallback, CPU fallback | Upstream implementations retained. The Java change adds PanVK to that selection with the existing Turnip settings and early macOS device-loss preference. |
| Custom-driver injection | Upstream Android loader interception retained. The fork's explicit request and device-identity validation were ported to the existing shim. |
| Silent-fallback protection | Still required. Real PanVK diagnostic run returned ID 20. A missing test driver caused strict initialization to fail. |
| Optional packaging and notices | Adapted to v0.7.1's GPU bundle variants. A build can package only the shim and PanVK, or both alternatives. The test used the published raw binary locally. |
| Independent loader build | Ported as the `shim` target. The runtime tests also used a new Android arm64 shim built from the v0.7.1 branch. |
| SHA-256 pinning and isolated probing | Reused the release and digest, and verified the published asset before staging. The host and guest test ran in a per-test directory and abstract socket, using the official v0.6 bundle already installed. |
| Java regression tests | Adapted for PanVK selection, stale/missing records, the macOS Turnip override, and unchanged Turnip arguments. |
| GPU source patches | Native null-descriptor fallback, optional blend/logic features and non-coherent imports are upstream. Current upstream GPU patches were left intact. |
| v0.5 CI and host artifact | CI is proven for the original commit only. GPU source pins match on these trees, but patch series and iDroid's host/guest code changed. The v0.5 binaries were kept as historical evidence and were not mixed into the device runs. |
| Old device-test instructions | Replaced by local build and strict-probe instructions. Removing the package to test an alternate signer is unsuitable for this installation. |

The loader patches derive from the prior fork's explicit-driver and validation
commits `5164679`, `27ca047`, and `e8d3b9f`. The driver selection and test
derive from `06929db` and `a5c5ee4`, and the packaging and independent shim
build derive from `8dbaea6` and `464014d`. Their original history is kept in the
checkpoint. The working changes have no user DCO sign-off.
