#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later

# Download exactly the Android (bionic) PanVK release used for this experiment.
# Keep the binary out of Git and do not substitute the desktop/glibc build.
set -eu
[ "$#" -eq 1 ] || { echo "usage: bash scripts/fetch-panvk.sh OUTPUT_DIRECTORY" >&2; exit 2; }
out=$1
mkdir -p "$out"
url=https://github.com/zenithblue-oss/panvk-kbase-android/releases/download/panvk-kbase-v26.3.1/libvulkan_panfrost-android-aarch64.so
sha=62c2b3f98ca987d5ab50b6f01e2d2c1c5b3ee995fe93666aa5da9415f65c3348
tmp=$(mktemp "$out/.panvk.XXXXXX")
trap 'rm -f "$tmp"' EXIT
curl --fail --location --retry 3 --proto '=https' --output "$tmp" "$url"
if command -v sha256sum >/dev/null; then
    actual=$(sha256sum "$tmp" | cut -d' ' -f1)
else
    actual=$(shasum -a 256 "$tmp" | cut -d' ' -f1)
fi
[ "$actual" = "$sha" ] || { echo "PanVK SHA-256 mismatch: $actual" >&2; exit 1; }
mv "$tmp" "$out/libvulkan_panfrost.so"
echo "Verified PanVK 26.3.1 ($sha)"
