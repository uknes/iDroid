#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later

# Run a separate graphics probe as the installed debuggable app, without touching
# its firmware, settings, package signature or boot processes.
set -euo pipefail
[ "$#" -eq 1 ] || { echo "usage: bash scripts/probe-panvk.sh PROBE_BUNDLE" >&2; exit 2; }
bundle=$(cd "$1" && pwd)
pkg=dev.idroid.panel
remote=files/dev/panvk-probe
for name in gpu-host reims-vgpu-compile libreims_vgpu.so libidroid_vulkan.so \
            libmain_hook.so libhook_impl.so libfile_redirect_hook.so libgsl_alloc_hook.so; do
    test -s "$bundle/$name" || { echo "Missing $name in probe bundle" >&2; exit 1; }
done
adb get-state >/dev/null
adb shell run-as "$pkg" mkdir -p "$remote"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cp "$bundle"/gpu-host "$bundle"/reims-vgpu-compile "$bundle"/*.so "$stage/"
bash "$(dirname "$0")/fetch-panvk.sh" "$stage"
tar -C "$stage" -cf - . | adb exec-in run-as "$pkg" tar xf - -C "$remote"
adb shell run-as "$pkg" sh -s <<'DEVICE' | tee panvk-probe.log
set -eu
cd files/dev/panvk-probe
chmod 700 gpu-host reims-vgpu-compile
dir=$(pwd)
mkdir -p tmp
export HOME="$dir" TMPDIR="$dir/tmp" LD_LIBRARY_PATH="$dir"
# Use a unique abstract socket and clean up only this process.
socket="@dev.idroid.panel.panvk-probe.$$"
log=host.log
: > "$log"
./gpu-host --env IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so \
    --env IDROID_VULKAN_REQUIRE_DRIVER=1 --driver "$dir" -v "$socket" \
    > "$log" 2>&1 < /dev/null &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; sleep 1; kill -9 "$pid" 2>/dev/null || true' EXIT
i=0
while [ "$i" -lt 30 ] && kill -0 "$pid" 2>/dev/null; do
    if grep -q "listening on $socket" "$log"; then
        cat "$log"
        echo "HOST STARTED: rendering still untested"
        exit 0
    fi
    sleep 1
    i=$((i+1))
done
cat "$log"
echo "HOST DID NOT START" >&2
exit 1
DEVICE
