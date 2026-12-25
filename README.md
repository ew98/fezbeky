# Fezbeky

A local video library for Ubuntu. Point it at the folders where your videos are, and it shows them as a grid of thumbnails that you can browse, tag, filter and play.

- **Private:** the app has no network access while it runs. A seccomp filter blocks it, and the Flatpak doesn't have the network permission.
- **Doesn't change your videos:** video folders are only read. The one exception is moving videos you choose to the Trash, which Ubuntu's Files app does for it: from the Duplicates tool, after asking you, or from the library, which is off until you allow it in Settings. Tags, categories, thumbnails and playback positions are kept in the app's own folders.

**Status:** version 0.4, in development. What works now:

**Library**

- several video folders, on internal or removable drives, kept in sync as files change
- a folder that was renamed or moved can be changed in Settings, and its videos keep their tags and thumbnails
- a grid of thumbnails in the size you like, grouped by category, tag or folder, with a filter by name or folder
- tags and categories for one or many videos at once, and hiding the ones you don't want to see
- a preview in the grid: rest the mouse on a thumbnail to flip through the video

**Player**

- seeking, frame by frame too, speeds from a button or the keyboard, volume, subtitles, audio tracks and full screen
- goes on where you stopped watching
- a strip of pictures from the whole video, to find a moment by eye and jump to it
- keyboard shortcuts (press `?` while playing for the list)
- the mouse's back button goes back, like the arrow at the top left
- uses the graphics card when it can, and the processor when the card is too slow or can't do it

**Looking after your videos**

- finding identical copies and other versions of videos, such as smaller or converted ones, and moving the ones you choose to the Trash
- moving videos to the Trash from the library, with a few seconds to undo it, once you allow it in Settings
- backup and restore of tags, categories, video folders, playback positions, settings and thumbnails, from Settings or the command line

Moving to the Trash needs Ubuntu's Files app (Nautilus), so it doesn't work on desktops without it.

What's planned next is in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Quick start

You need Ubuntu 24.04 on a 64-bit Intel or AMD computer (26.04 has all the packages too, but a build there hasn't been tested), about 25 GB of free disk space, and internet for the first build.

```
git clone https://github.com/ew98/fezbeky.git
cd fezbeky
./build.sh --estimate     # how long it will take on this computer
./build.sh                # if packages are missing, it prints the command to install them
./build/release/bin/fezbeky
```

## Dependencies

### Ubuntu packages

`build.sh` checks for these and prints an `apt` command with only the missing ones. The full list:

```
sudo apt install autoconf autoconf-archive automake bison build-essential ca-certificates \
    cmake curl flex git glslang-tools gperf hwdata libtool libltdl-dev meson \
    nasm ninja-build pkg-config python3 python3-venv tar unzip zip \
    libasound2-dev libdrm-dev libegl-dev libgbm-dev libgl-dev libgles-dev libopengl-dev \
    libpipewire-0.3-dev libpulse-dev libva-dev libwayland-dev wayland-protocols \
    libx11-dev libx11-xcb-dev libxext-dev libxfixes-dev libxi-dev libxkbcommon-dev \
    libxkbcommon-x11-dev libxrandr-dev libxrender-dev libxtst-dev \
    libxcb1-dev libxcb-cursor-dev libxcb-glx0-dev libxcb-icccm4-dev libxcb-image0-dev \
    libxcb-keysyms1-dev libxcb-randr0-dev libxcb-render-util0-dev libxcb-render0-dev \
    libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-util-dev libxcb-xfixes0-dev \
    libxcb-xinerama0-dev libxcb-xinput-dev libxcb-xkb-dev
```

Two more, only if you need them:

- the tests: `sudo apt install clang-format ffmpeg` (the code style check, and making test clips)
- the Flatpak: `sudo apt install flatpak flatpak-builder`

### Libraries

You don't install these yourself. These are the main ones; they bring some smaller ones with them. The first build downloads them at fixed versions with [vcpkg](https://github.com/microsoft/vcpkg) and compiles them into `.deps/`, inside the project folder.

| Library | Used for | Licence |
|---|---|---|
| Qt 6.11 | the interface | LGPL 3 |
| FFmpeg 9 | reading videos, thumbnails | LGPL 2.1 or later (built without GPL parts or networking) |
| mpv 0.42 (libmpv) | playback | LGPL 2.1 or later (built without GPL parts) |
| SQLite | the library database | public domain |
| libwebp | thumbnail files | BSD |
| efsw | noticing changed folders | MIT |
| D-Bus | drives being connected | AFL 2.1 |

`tools/check_licences.py` fails the Flatpak build and the tests if a library with another kind of licence gets in.

## Building

```
./build.sh release    # optimised build (the default): build/release/bin/fezbeky
./build.sh dev        # debug build:                   build/dev/bin/fezbeky
./build.sh test       # debug build, then all the tests
./build.sh flatpak    # installable package:           dist/fezbeky.flatpak
```

### How long it takes

Before it starts, `build.sh` says whether this is a first build or a later one and how long it should take on your computer. During the first build it also says how much is left after each library. Add `--estimate` to see the estimate without building.

Measured on a laptop with a 4-thread Intel i7-7500U processor from 2016:

| Build | Time |
|---|---|
| First build: the libraries, once only | about 1 h 25 min |
| First build: Fezbeky itself | about 2 to 3 min |
| Later build after a small change | under half a minute |
| Later build with the tests | about half a minute |
| Flatpak, once the libraries are built | about 3 min the first time, then about 1 min |

Most of the first build is Qt, so a computer with more processor threads is much quicker. Downloading isn't counted in the estimate and depends on your connection. Changing a library's version or options can mean building some of them again, and `build.sh` says so.

The estimate is scaled to your number of processor threads. Once you have built Fezbeky, later estimates use the times measured on your computer.

If the first build is interrupted, run the same command again. Finished libraries are kept.

### Where the time goes

Each build ends with a report: when each phase began and how long it took, and the slowest libraries, compile steps and tests. The last 10 reports are kept in `build/profile/`. If a build fails, the start times of its phases stay there in a `.phases` file until the next build.

The phases inside CMake are marked with `fezbeky_begin_phase` from `cmake/BuildPhases.cmake`, and those in the scripts with `begin_phase` from `tools/phases.sh`. Without `build.sh`, CMake still shows its own phases with the time, but there is no report.

### Disk space

The first build needs a lot of room while it compiles Qt. Afterwards the project folder takes up about 1.5 GB: the finished libraries, the source code of some of them, and the compiled app.

`build.sh` cleans up by itself, before and after each build. It deletes what compiling the libraries and packaging the Flatpak leave behind, downloads that aren't needed again, and compiled files whose source is gone. It never touches the packages in `dist/`. `tools/tidy.py after` does the same without building.

To start again from nothing, delete `.deps/` and `build/`. vcpkg also keeps a cache of finished libraries in `~/.cache/vcpkg`, about 110 MB. With it, the libraries are back within seconds instead of being compiled again, as long as the compiler and the settings are the same.

### Without the script

```
./tools/bootstrap.sh            # fetches vcpkg
cmake --preset dev              # builds the libraries the first time, then configures
cmake --build --preset dev
ctest --preset dev
```

## Installing

The Flatpak is the way to install Fezbeky, on this computer or another one. It puts the app in the menu, and brings its own libraries with it.

1. Set up Flatpak, once per computer:
   ```
   sudo apt install flatpak
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   ```
2. Build the package with `./build.sh flatpak`. To install on another computer, copy `dist/fezbeky.flatpak` and `dist/fezbeky.flatpak.sha256` there, and check the copy in the folder you put them in:
   ```
   sha256sum -c fezbeky.flatpak.sha256
   ```
3. Install it. The first time, this also downloads the base system it runs on, a few hundred MB:
   ```
   flatpak install --user ./dist/fezbeky.flatpak
   ```
   On another computer, use the path you copied it to.
4. Open Fezbeky from the app menu, or with `flatpak run io.github.ew98.Fezbeky`.

If it isn't in the menu, log out and back in. With zsh as your login shell it may still be missing, because zsh doesn't read `/etc/profile`, where Flatpak's menu folders are added. The `flatpak run` command works either way.

To update, install a newer package the same way. Your library is kept. To remove the app:

```
flatpak uninstall --user io.github.ew98.Fezbeky
```

### First use

Open Settings with the gear button and add your video folders: type a path, with suggestions as you type, or browse to it. Thumbnails appear as the videos are read. This work waits while a video plays, so that playback stays smooth.

To tag videos, select them and press `T` for tags or `C` for categories, or right-click one.

### If something goes wrong

Fezbeky keeps a log of problems and crashes. **Settings → Log** opens its folder and can clear it. The log stays on your computer and only your user account can read it. It names video files and folders, so look through it before you share it with anyone.

### Moving your library to another computer

Use **Back up** and **Restore** in Settings, or the command line:

```
flatpak run io.github.ew98.Fezbeky --backup - > fezbeky-backup.db
flatpak run io.github.ew98.Fezbeky --restore - < fezbeky-backup.db
```

Close Fezbeky before restoring from the command line. A restore replaces the library on that computer; the old one is kept beside it in the app's data folder.

`--help` lists the other options, such as `--map-folder` for videos that are in a different place on the new computer.

## Project layout

```
build.sh            builds everything; start here
CMakeLists.txt      the app's name and ID, and the top of the build
VERSION             the version; the only place to change it
CMakePresets.json   the dev and release build settings
vcpkg.json          the libraries and their options
docs/
  ARCHITECTURE.md   how it works, the decisions behind it, and what's planned
  ORIGIN.md         the original requirements, trimmed to what was built
src/
  core/             paths, settings, log, network blocking, single-instance lock
  db/               databases, backup and restore
  ipc/              messages between the processes
  library/          scanning folders, identifying files and drives
  decoder/          reading video details and making thumbnails
  index/, worker/   the background process that scans and makes thumbnails
  catalog/          the videos and their tags, kept in step with the folders
  duplicates/       finding identical files and other versions of a video
  trash/            having the Files app move videos to the Trash
  player/           the playback process
  ui/               the app itself; screens are in ui/qml/
tests/              one program per area, run by ctest
packaging/
  flatpak/, linux/  the Flatpak manifest, menu entry and icon
  vcpkg/            our own library recipes and build settings
tools/              setup, Flatpak build, cleaning up, build times, licence and source checks
```

Not in Git, and recreated by the build: `.deps/` (libraries), `build/` (compiled files) and `dist/` (the finished package).

Fezbeky runs as three processes: the window, a player and a background worker. A damaged video can crash the player or the worker without taking the window down.

## Versions

The version is in the `VERSION` file. The last number goes up for fixes, the middle one for new features. The app shows it at the bottom of Settings and with `--version`, together with the Git commit it was built from, and "modified" if there were changes that weren't committed.

For a release, change `VERSION`, commit, build, and tag the commit, for example `git tag v0.5.0` and `git push origin v0.5.0`.

The LGPL of some libraries asks that their source code is offered along with the package. There are no packages to download on GitHub yet. When you publish one, put these on the release page together, after building the package:

```
./tools/third_party.py notices dist/THIRD-PARTY-NOTICES.txt
./tools/third_party.py sources dist/fezbeky-$(cat VERSION)-library-sources.tar
```

and `dist/fezbeky.flatpak` with its `.sha256` file.

## Licence

Fezbeky is under the [MIT licence](LICENSE). The libraries keep their own licences, listed above, and are linked so that they can be replaced. The Flatpak includes their licence texts, which the app shows under Settings → About → Licences. When a package is published on the [releases page](https://github.com/ew98/fezbeky/releases), the source code of the LGPL libraries goes next to it.
