# Apple services compatibility investigation

This experimental branch starts with transport diagnostics only. It does not
enable account services, modify Apple binaries, change launchd policy, register
a device, authenticate an account, install purchases, or change any GPU settings.

## Baseline and evidence

Base: `9dd1e7f0f27827160f7608cfd3641819083806b7` on the fork's
`gpu/xiaomi-13t-pro-v071` branch as retrieved from GitHub. Local-only work
or newer unpushed commits are not included.

- `tools/fwprep/launchd.go`: akd, appleaccountd, appleidsetupd, apsd and
  cloudd are disabled; amsaccountsd, appstored, itunesstored and jetpackassetd
  are on-demand. securityd and trustd are core jobs. FairPlay is outside scope.
- `docs/architecture.md`: guest network state uses en0, NECP and the Android
  IPv4 DNS bridge. The existing network check targets example.com only.
- [iDroid #410](https://github.com/tiann/iDroid/issues/410) tracks account login.
- [iDroid #1192](https://github.com/tiann/iDroid/pull/1192) restored store jobs
  on demand; it did not implement authentication or protected app execution.
- [OnePlus macOS v0.9.1](https://github.com/yzddmr6/onepluspad-2pro-macos/releases/tag/v0.9.1)
  reports sign-in and improved Wi-Fi link reporting. This is a different OS
  and platform and does not demonstrate iOS device eligibility.
- [Apple APNs connectivity](https://support.apple.com/en-us/102266) describes
  network requirements, not a mechanism to obtain device credentials.

## Phase 1: explicit guest transport diagnostic

New source: `tests/guest/apple_service_network.m`. The existing
`scripts/build-guest.sh` discovers .m files automatically and builds them
with the iOS SDK and Foundation. This program is deliberately not part of
the default runtime test list, boot sequence or app network check.

On a Mac with the matching SDK:
```sh
mkdir -p build/guest
xcrun -sdk iphoneos clang -arch arm64e -miphoneos-version-min=27.0 -O1 -g \
  -fobjc-arc -framework Foundation tests/guest/apple_service_network.m \
  -o build/guest/apple_service_network
codesign -s - build/guest/apple_service_network
```

Use a separate disposable developer guest with its network daemons running,
and the repository's supported guest-test deployment workflow. Run the
built executable once with `--check-public-endpoints`. Do not overwrite
the installed official APK or edit the user's live root. A standalone
ikernel test without configd/DNS services is not equivalent to a booted guest.

The opt-in argument makes DNS and HTTPS HEAD requests to example.com,
apps.apple.com and account.apple.com. The sites see the originating network
address. No cookies, credentials, query parameters, custom trust overrides,
redirects, request/response bodies or IP addresses are logged. The test logs
only interface family presence, DNS result, HTTPS status/error category and
elapsed time. Deadlines bound execution; a timed-out worker ends the run.
A 3xx/4xx/5xx response is transport evidence only. No successful status
establishes account sign-in, APNs registration, purchase eligibility or DRM
support. A failed HEAD may reflect endpoint behavior rather than network loss.

Compare an ordinary booted guest, the same Android network and a supported
Apple device if available. Repeat on Wi-Fi and cellular where appropriate.
Distinguish DNS failure, missing interface, TLS error, timeout and HTTP
response. Inspect NECP route notifications and configd state if the guest
fails while Android succeeds. Keep all captures credential-free.

## Phase 2: gated compatibility research

After transport validation, investigate missing general Mach/XPC, network
state and service lifecycle behavior using clean-room tests and synthetic
data on a disposable guest. Inspect the existing disabled-service rationale
before proposing a narrowly scoped, opt-in on-demand policy change.
Do not enable account daemons indiscriminately or change the stable boot
policy. Validate boot time and absence of retry loops before moving further.
Use synthetic credentials only for isolated storage tests, never real
Apple account tokens. Preserve genuine security and authorization responses.

## Boundaries and acceptance

No activation bypass, forged device identity or attestation, altered trust
checks, FairPlay bypass, credential capture or unofficial account backend.
Do not treat public web reachability as authentication. If Apple rejects
the environment, record the limitation and stop rather than circumvent it.
Any sign-in/purchase test must use an approved, supported path and separate
explicit user authorization. No account credentials should enter debug logs.
Retain the official APK, firmware, P6 and native panel config and all rollback
tags. No upstream PR until the actual change is tested and legitimate DCO
certification is obtained.

Current status: source authored and reviewed; iOS SDK build, on-device
runtime validation, account authentication and application downloads are
not yet verified. No changes to production code or Apple firmware.

## Android network lifecycle hardening

The previous NetworkLink implementation sampled the default network before
registering its callback; a failed registration could leave that snapshot
published indefinitely. Link-property callbacks also unconditionally selected
their network instead of tracking the currently available default. The revised
bridge clears stale route and DNS state before registration, follows ordered
onAvailable/onLinkPropertiesChanged/onLost callbacks, rejects properties and
loss events for a superseded network, and preserves existing Private DNS policy.
This assumes the API 26+ default-network callback ordering; iDroid's minimum
Android version is newer. A handover may briefly publish an empty snapshot
until the new properties arrive.

DefaultNetworkStateTest exercises initial, duplicate, superseded, disconnected
and reconnected networks with 15 assertions. The exact host-test sources were
compiled with javac --release 8 -Xlint:all -Xlint:-options -Werror and passed
locally. The workflow includes the test. The Android integration and guest
network handover still require device validation. This is a preventive network
compatibility fix, not a demonstrated cause or fix for Apple Account sign-in.
No changes to Apple services, firmware, authentication or authorization.
