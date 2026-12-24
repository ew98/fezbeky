#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the app and writes fezbeky.flatpak and its SHA-256 checksum to dist/.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/flatpak"
triplet=x64-linux-fezbeky
libs="$root/.deps/installed/$triplet"
source "$root/tools/phases.sh"
flathub=https://dl.flathub.org/repo/flathub.flatpakrepo

begin_phase "Flatpak: check that everything is built"
"$root/tools/bootstrap.sh"
cd "$root"
cmake --preset release -B "$build" -DCMAKE_INSTALL_PREFIX=/app -DBUILD_TESTING=OFF
begin_phase "Flatpak: compile what is missing, check licences"
cmake --build "$build"
python3 tools/check_licences.py "$libs"

begin_phase "Flatpak: put the files together"
# Assemble /app: our files plus the replaceable shared libraries.
rm -rf "$build/stage"
DESTDIR="$build/staging" cmake --install "$build" --strip
mv "$build/staging/app" "$build/stage"
mkdir -p "$build/stage/lib" "$build/stage/share/licenses"
cp -a "$libs"/lib/*.so* "$build/stage/lib/"
# The runtime has these, and they must match its configuration files and drivers.
for name in libfontconfig libfreetype libexpat libdbus-1 libz libpng16 libva libva-drm
do
    rm -f "$build/stage/lib/$name".so*
done
cp -a "$libs/Qt6/plugins" "$libs/Qt6/qml" "$build/stage/lib/"
for notice in "$libs"/share/*/copyright
do
    install -Dm644 "$notice" "$build/stage/share/licenses/$(basename "$(dirname "$notice")")/copyright"
done
python3 tools/third_party.py notices "$build/stage/share/licenses/fezbeky/THIRD-PARTY-NOTICES.txt"
printf '[Paths]\nPrefix=..\nPlugins=lib/plugins\nQmlImports=lib/qml\n' > "$build/stage/bin/qt.conf"
cp "$build/stage/bin/qt.conf" "$build/stage/libexec/fezbeky/qt.conf"
sed -i 's|Prefix=..|Prefix=../..|' "$build/stage/libexec/fezbeky/qt.conf"

app_id="$(basename "$build"/*.metainfo.xml .metainfo.xml)"
begin_phase "Flatpak: package"
flatpak remote-add --user --if-not-exists flathub "$flathub"
flatpak-builder --user --force-clean --install-deps-from=flathub --state-dir="$build/state" \
    --repo="$build/repo" "$build/app" "$build/$app_id.yml"
mkdir -p "$root/dist"
begin_phase "Flatpak: compress into one file"
flatpak build-bundle --runtime-repo="$flathub" "$build/repo" "$root/dist/fezbeky.flatpak" "$app_id"
cd "$root/dist" && sha256sum fezbeky.flatpak > fezbeky.flatpak.sha256
ls -l "$root/dist"
