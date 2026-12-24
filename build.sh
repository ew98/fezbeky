#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds Fezbeky, and says how long that should take before it starts. Run ./build.sh --help.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
source tools/phases.sh

triplet=x64-linux-fezbeky
info=.deps/installed/vcpkg/info
times=.deps/build-times

packages=(
    autoconf autoconf-archive automake bison build-essential ca-certificates cmake curl flex
    git glslang-tools gperf hwdata libtool libltdl-dev meson nasm ninja-build pkg-config
    python3 python3-venv tar unzip zip
    libasound2-dev libdrm-dev libegl-dev libgbm-dev libgl-dev libgles-dev libopengl-dev libpipewire-0.3-dev
    libpulse-dev libva-dev libwayland-dev wayland-protocols
    libx11-dev libx11-xcb-dev libxext-dev libxfixes-dev libxi-dev libxkbcommon-dev
    libxkbcommon-x11-dev libxrandr-dev libxrender-dev libxtst-dev
    libxcb1-dev libxcb-cursor-dev libxcb-glx0-dev libxcb-icccm4-dev libxcb-image0-dev
    libxcb-keysyms1-dev libxcb-randr0-dev libxcb-render-util0-dev libxcb-render0-dev
    libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-util-dev libxcb-xfixes0-dev
    libxcb-xinerama0-dev libxcb-xinput-dev libxcb-xkb-dev
)
test_packages=(clang-format ffmpeg)
flatpak_packages=(flatpak flatpak-builder)

# Seconds each library took to build on the reference computer (4 threads, Intel i7-7500U).
declare -A library_seconds=(
    [qtdeclarative]=2640 [qtbase]=1020 [ffmpeg]=500 [harfbuzz]=160 [qtshadertools]=140 [dav1d]=66
    [qtlanguageserver]=60 [qtsvg]=37 [mpv]=27
)
other_seconds=6   # any library that isn't listed
reference_threads=4
# Seconds to compile the app from nothing on the same computer, and to package the Flatpak.
declare -A app_seconds=([dev]=145 [release]=155 [flatpak]=85)
packaging_seconds=80

usage()
{
    cat <<'TEXT'
Usage: ./build.sh [release|dev|test|flatpak] [--estimate]

  release   optimised build, run with build/release/bin/fezbeky (the default)
  dev       debug build, run with build/dev/bin/fezbeky
  test      debug build, then all the tests
  flatpak   installable package: dist/fezbeky.flatpak

  --estimate   only say how long the build should take
TEXT
}

duration()
{
    local seconds=$1
    if ((seconds < 60))
    then
        echo "$seconds s"
    elif ((seconds < 5400))
    then
        echo "$(((seconds + 30) / 60)) min"
    else
        printf '%d h %02d min\n' $((seconds / 3600)) $((seconds % 3600 / 60))
    fi
}

about()
{
    if (($1 < 60))
    then
        echo "less than a minute"
    else
        echo "about $(duration "$1")"
    fi
}

range()
{
    if (($1 < 60))
    then
        echo "less than a minute"
    else
        echo "between $(duration $(($1 * 7 / 10))) and $(duration $(($1 * 3 / 2)))"
    fi
}

# Scales reference seconds to this computer. About 15% of the work can't use more threads.
scaled()
{
    echo $(($1 * 15 / 100 + $1 * 85 * reference_threads / 100 / threads))
}

# The libraries that aren't installed yet, at their measured times.
library_seconds_left()
{
    local total=0 name
    for name in "${!library_seconds[@]}"
    do
        compgen -G "$info/${name}_*_$triplet.list" > /dev/null || total=$((total + library_seconds[$name]))
    done
    local built
    built=$(compgen -G "$info/*_$triplet.list" | wc -l || true)
    local others=$((library_count - ${#library_seconds[@]}))
    local others_built=$((built > others ? others : built))
    total=$((total + (others - others_built) * other_seconds))
    scaled "$total"
}
library_count=49

all_library_seconds()
{
    local total=$(((library_count - ${#library_seconds[@]}) * other_seconds)) seconds
    for seconds in "${library_seconds[@]}"
    do
        total=$((total + seconds))
    done
    scaled "$total"
}

# What decides whether the libraries must be built again.
library_key()
{
    { cat vcpkg.json vcpkg-configuration.json tools/bootstrap.sh; find packaging/vcpkg -type f | sort | xargs cat; } |
        sha256sum | cut -d' ' -f1
}

recorded()
{
    [ -f "$times" ] && awk -v key="$1" '$1 == key { value = $2 } END { if (value != "") print value }' "$times" || true
}

record()
{
    mkdir -p .deps
    { [ -f "$times" ] && grep -v "^$1 " "$times" || true; echo "$1 $2"; } > "$times.new"
    mv "$times.new" "$times"
}

check_packages()
{
    command -v dpkg-query > /dev/null || return 0
    local missing=() package
    for package in "$@"
    do
        [ "$(dpkg-query -W -f='${db:Status-Status}' "$package" 2> /dev/null)" = installed ] || missing+=("$package")
    done
    if ((${#missing[@]} > 0))
    then
        echo "These Ubuntu packages are needed first:" >&2
        echo "  sudo apt install ${missing[*]}" >&2
        exit 1
    fi
}

# Passes the output through, and says how much is left after each finished library.
show_progress()
{
    local line
    while IFS= read -r line
    do
        printf '%s\n' "$line"
        if [[ $line == "Elapsed time to handle "* ]]
        then
            echo ">>> Libraries: $(about "$(library_seconds_left)") left"
        fi
    done
}

target=release
estimate_only=false
for argument in "$@"
do
    case $argument in
        release | dev | test | flatpak) target=$argument ;;
        --estimate) estimate_only=true ;;
        -h | --help) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done
preset=$([ "$target" = test ] && echo dev || echo "$target")
threads=$(nproc)

if [ "$(uname -m)" != x86_64 ]
then
    echo "Only 64-bit Intel and AMD computers are supported." >&2
    exit 1
fi

# Which kind of build is this?
key=$(library_key)
libraries=ready
left=0
if [ "$(cat .deps/libraries-key 2> /dev/null)" != "$key" ]
then
    left=$(library_seconds_left)
    if [ ! -d "$info" ]
    then
        libraries=none
    elif [ -f .deps/libraries-key ]
    then
        libraries=changed
        left=$(all_library_seconds)
    elif ((left >= 60))
    then
        libraries=partial
    fi
fi
if [ -f "build/$preset/build.ninja" ]
then
    kind=next
    # Ninja lists the steps it would run: "[1/34] Building ...".
    steps=$(ninja -C "build/$preset" -n 2> /dev/null | sed -n 's|^\[[0-9]*/\([0-9]*\)\].*|\1|p' | tail -1 || true)
    all=$(recorded "$preset-steps")
    full=$(recorded "$preset-full")
    full=${full:-$(scaled "${app_seconds[$preset]}")}
    app=$((full * ${steps:-0} / ${all:-100}))
    ((app <= full)) || app=$full
else
    kind=first
    app=$(recorded "$preset-full")
    app=${app:-$(scaled "${app_seconds[$preset]}")}
fi
[ "$target" != flatpak ] || app=$((app + $(scaled $packaging_seconds)))

echo "Building: $target, with $threads threads"
case $libraries in
    none)
        echo "First build: Qt, FFmpeg, mpv and other libraries are downloaded and compiled."
        echo "  Libraries: $(range "$left"), once only. This part needs internet and about 20 GB of disk space."
        ;;
    partial)
        echo "Continuing the first build: some libraries are still to be built."
        echo "  Libraries: $(range "$left")"
        ;;
    changed)
        echo "The library versions or settings changed since the last build."
        echo "  Libraries: from a few minutes to $(duration $((left * 3 / 2))), depending on which must be rebuilt"
        ;;
    ready)
        echo "The libraries are already built."
        ;;
esac
echo "  Fezbeky:   $([ $kind = first ] && range "$app" || about "$app")"
[ "$libraries" = ready ] || echo "Later builds only compile what changed, and take from a few seconds to a few minutes."
if $estimate_only
then
    exit 0
fi

needed=("${packages[@]}")
[ "$target" != test ] || needed+=("${test_packages[@]}")
[ "$target" != flatpak ] || needed+=("${flatpak_packages[@]}")
check_packages "${needed[@]}"
if [ "$libraries" = none ]
then
    free=$(($(df --output=avail -k . | tail -1) / 1024 / 1024))
    if ((free < 25))
    then
        echo "Only $free GB of disk space is free here. The first build needs about 25 GB." >&2
        exit 1
    fi
fi
echo

# Cleaning up under another build that is still running would break it.
mkdir -p .deps
exec 9> .deps/build-lock
flock -n 9 || { echo "Another build is running in this folder." >&2; exit 1; }

began=$SECONDS
# When each phase began is noted here; tools/build_profile.py makes the report.
mkdir -p build/profile
rm -f build/profile/*.phases*
export FEZBEKY_PHASES="$PWD/build/profile/$(date +%Y%m%d-%H%M%S)-$target.phases"
begin_phase "Clean up and set up vcpkg"
tools/tidy.py before
tools/bootstrap.sh
options=()
[ "$target" != flatpak ] || options=(-B build/flatpak -DCMAKE_INSTALL_PREFIX=/app -DBUILD_TESTING=OFF)
cmake --preset "$([ "$target" = flatpak ] && echo release || echo "$preset")" "${options[@]}" 2>&1 | show_progress
echo "$key" > .deps/libraries-key
library_time=$((SECONDS - began))

compiled=$SECONDS
if [ $kind = first ]
then
    steps=$(ninja -C "build/$preset" -n | sed -n 's|^\[[0-9]*/\([0-9]*\)\].*|\1|p' | tail -1)
fi
[ ! -f "build/$preset/.ninja_log" ] || cp "build/$preset/.ninja_log" "$FEZBEKY_PHASES.ninja"
begin_phase "Compile and link"
cmake --build "build/$preset"
if [ $kind = first ]
then
    record "$preset-full" $((SECONDS - compiled))
    record "$preset-steps" "${steps:-100}"
fi
[ "$target" != flatpak ] || tools/build-flatpak.sh
if [ "$target" = test ]
then
    begin_phase "Tests"
    ctest --test-dir build/dev --output-on-failure -j "$(((threads + 1) / 2))" --output-junit "$FEZBEKY_PHASES.tests.xml"
fi
begin_phase "Clean up"
tools/tidy.py after
begin_phase "End"
tools/build_profile.py "$FEZBEKY_PHASES" "build/$preset"
rm -f "$FEZBEKY_PHASES"*

echo
echo "Done in $(duration $((SECONDS - began))) (libraries and setup: $(duration $library_time))."
case $target in
    flatpak) echo "Install it with: flatpak install --user ./dist/fezbeky.flatpak" ;;
    test) echo "All tests passed. Run the app with: build/dev/bin/fezbeky" ;;
    *) echo "Run it with: build/$preset/bin/fezbeky" ;;
esac
