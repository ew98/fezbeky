#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Fetches the pinned vcpkg and prepares the overlay ports. Run once before configuring.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tag=2026.10.16
commit=9eec002df1cd109f8f104cd966a763daf9751489
deps="$root/.deps"
mkdir -p "$deps"
if [ ! -d "$deps/vcpkg" ]
then
    git -c advice.detachedHead=false clone -q --depth 1 --branch "$tag" https://github.com/microsoft/vcpkg "$deps/vcpkg"
fi
[ "$(git -C "$deps/vcpkg" rev-parse HEAD)" = "$commit" ] || { echo "vcpkg is not at the pinned commit" >&2; exit 1; }
[ -x "$deps/vcpkg/vcpkg" ] || "$deps/vcpkg/bootstrap-vcpkg.sh" -disableMetrics

# FFmpeg's port has no switch for networking, so use a copy of the pinned port with one option added.
rm -rf "$deps/overlay" && mkdir -p "$deps/overlay"
cp -r "$deps/vcpkg/ports/ffmpeg" "$deps/overlay/ffmpeg"
sed -i 's/^set(OPTIONS "--enable-pic /&--disable-network /' "$deps/overlay/ffmpeg/portfile.cmake"
grep -q -- '--enable-pic --disable-network' "$deps/overlay/ffmpeg/portfile.cmake" || { echo "could not patch the ffmpeg port" >&2; exit 1; }
