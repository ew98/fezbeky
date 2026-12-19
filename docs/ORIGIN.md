> **Original specification, trimmed.** This is the specification Fezbeky was started from, cut down to what the app actually does. Requirements that were dropped or haven't been built are removed, and ones that were built differently describe the app as it is. The full original is in the Git history of this file. [ARCHITECTURE.md](ARCHITECTURE.md) explains how the app works, what was added later and what is planned.

# Build: "Fezbeky", a local video library

- Copyright holder: `Ed Waldner`
- App ID: `io.github.ew98.Fezbeky`

## Goal

Build a desktop app in C++ that browses, organizes and plays video files on local
drives. Everything runs on the user's machine.

- **Platform:** Ubuntu 24.04 LTS and 26.04 LTS only, x86-64, Wayland and X11.
  Don't add code, abstractions or build options for Windows or macOS.
- **Name:** use "Fezbeky" for display and `fezbeky` for the binary, package,
  namespace and folder names. Define the name and app ID once in CMake and
  generate all other uses from there.

## Hard constraints

- **No network access at runtime.** No servers, cloud APIs, telemetry, update
  checks, or downloading of fonts. Local inter-process communication (Unix domain
  sockets, D-Bus) is allowed.
- **Never send logs or crash reports anywhere.** Keep them in a local log file that
  only the user can read, not in the system journal or Ubuntu's crash reporter.
- **Local filesystem only.** The user adds folders from any mounted drive. There
  is no other source of media.
- **Never modify source video files.** Open them read-only. All app data lives in
  the app's own folders, found through `QStandardPaths`, never hardcoded.
  Outside Flatpak these are normally `~/.local/share/fezbeky/` and
  `~/.config/fezbeky/`.

## Stack

- C++20, CMake, and vcpkg with a pinned manifest.
- UI: Qt 6, with QML for the grid and player. The minimum version is Qt 6.10. Don't
  rely on Ubuntu's Qt packages, whose versions differ between the two releases.
- Playback: libmpv through its render API, not window-ID embedding, which is
  unreliable on Wayland. Configure Qt Quick to use OpenGL to match.
- Media analysis: FFmpeg libraries (libavformat, libavcodec, libswscale).
- Database: SQLite.
- Folder watching: efsw.

Everything must work without a GPU.

### Separate processes

The app runs as three processes: the window (`fezbeky`), a background worker
(`fezbeky-worker`) and a player (`fezbeky-player`).

- Run indexing in the worker, at low priority, so a crash or heavy load never
  affects the UI. Restart it after a crash and skip a file that crashes it
  repeatedly.
- Run playback in the player, so a damaged video can't take down the window. If
  it crashes or hangs, show a message with a way to try again.
- Never block the UI thread. Scanning, decoding and library writes are
  asynchronous.

### System integration

- Keep system access (drive UUIDs through UDisks2) in its own classes, so it can
  be faked in tests.
- Use `std::filesystem` for paths. Never assume mount locations or valid UTF-8
  filenames.
- Launch subprocesses with argument lists, never shell strings.

### Code style

- Allman braces for every construct. Indent with 4 spaces, no tabs.
- Access specifiers (`public:`, `private:`) at the class's own indentation level.
- Prefer classes with clear interfaces over loose free functions or namespaces of
  helpers.
- Include a `.clang-format` that enforces this.

## Formats

- Play and index: mp4, mkv, webm, mov, avi, m4v, ts, m2ts, wmv, flv, ogv.
- Codecs include H.264, H.265/HEVC, VP9 and AV1.
- Support multiple audio tracks and embedded subtitles (SRT, ASS, PGS).
- Skip corrupt or partly written files with a logged reason, and retry when the
  file changes. They must never crash the app.

## Library and drives

- Watch added folders for new, changed and deleted files, with a periodic rescan
  for missed events.
- Identify files by size plus a hash of the first, middle and last 1 MB, so moved
  or renamed files keep their tags and thumbnails. Treat identical copies as one
  video with several locations.
- When a drive is unplugged, keep its videos and mark them as not connected. Match
  drives by filesystem UUID, not mount path, and store paths relative to the volume
  root.
- Keep **user data** (tags, categories, playback positions) separate from **derived
  data** (thumbnails, picture strips, video details), which can always be rebuilt.
- Version the database schema, and refuse a library made by a newer version.

## Thumbnails sampled from the video

- **Poster icon:** look at frames 10%, 25% and 40% into the video and use the first
  that isn't nearly black.
- **Picture strip:** take pictures at regular intervals, about every 10 seconds, and
  show them as a clickable strip in the player.
- **Preview:** resting the pointer on a tile flips through the pictures of its strip.
- Cache thumbnails as WebP. Show a placeholder while one is being made.

## Library view: icon grid, optionally grouped

The home screen is a grid of poster icons. It can be arranged in sections under
headings.

### Grouping

- "Group by" menu: None (default), Category, Tag, Folder. Remember the last choice.
- Each section has a heading and a video count.
- Each video has **any number of categories** (broad groups such as Family, Travel,
  Tutorials) and **any number of tags** (details such as beach, 2024, guitar).
- When grouped by Category or Tag, a video appears under each one it has but counts
  once in library totals. Selecting it in one section selects it everywhere.
  "Uncategorized" and "Untagged" come last.
- Sort within sections by name.
- A sidebar lists categories and tags with counts.

### Editing

- Categories and tags are added by the user.
- Select multiple videos to add or remove categories and tags.
- Rename and delete tags and categories.

### Tiles

- Show poster, title, duration, watched progress and up to 3 tags. Adjustable size.
- Arrow keys move across tiles and sections, Enter plays, T edits tags and C edits
  categories.
- Virtualize the grid so only visible tiles are loaded.

### Finding videos

- A box filters the grid by video name or folder, ignoring case. Ctrl+F focuses it.
- Choosing a category or tag in the sidebar shows only its videos. Both filters can
  be used together.

## Indexing

Index each video in stages. Each stage is resumable and cancellable, and runs at low
priority:

1. **Metadata:** duration, resolution, codecs, container, title and date.
2. **Poster:** the thumbnail.
3. **Strip:** the pictures for the player's strip and the preview in the grid.

## Player and keyboard controls

The player has play/pause, a seek bar, volume, the picture strip, and subtitle and
audio track selection by keyboard. It must be fully usable without a mouse.

| Key | Action |
|---|---|
| Space or K | Play / pause |
| Left / Right | Back / forward 5 s |
| Shift+Left / Shift+Right | Back / forward 1 s (exact) |
| Ctrl+Left / Ctrl+Right | Back / forward 60 s |
| Keypad 0-9 | Jump to 0%-90% of the video |
| Up / Down | Volume up / down 5% |
| M | Mute |
| , / . | Previous / next frame |
| [ / ] | Slower / faster playback |
| PageUp / PageDown | Previous / next picture of the strip |
| P | Show or hide the picture strip |
| F or double-click | Fullscreen |
| Esc | Leave fullscreen, then return to the library |
| S / A | Cycle subtitles / audio track |
| ? | Show the shortcut list |

- Holding Left, Right, Up or Down repeats the action. Combine rapid seeks so they
  don't queue up: fast keyframe seeks while held, then one exact seek on release.
- Clamp seeks to the start and end. Limit volume to 0-100%.
- Show a brief overlay for each seek (time and position) and volume change, including
  in fullscreen.
- Remember volume and mute between sessions, and the last position per video.
- Player shortcuts apply only when the player has focus. Typing in the filter box
  must never trigger them.
- Keypad digits work with Num Lock on or off, and are told apart from arrow keys
  (`Qt::KeypadModifier`). Top-row digits do the same jump.
- Route all input through one command layer (such as `seekRelative`, `seekPercent`,
  `changeVolume`) shared by keys and buttons.

## General UI

- Screens: library grid, player, and Settings (video folders, updating, backup, log
  and About).
- A dark theme, HiDPI support, and accessible names on controls.

## Licensing

- License all original code under MIT. Add a `LICENSE` file with
  "Copyright (c) 2026 Ed Waldner" and `SPDX-License-Identifier: MIT` at the top of each
  source file.
- Dependencies must be permissive (MIT, BSD, Apache 2.0, zlib, public domain) or
  LGPL. Don't add GPL, AGPL, non-commercial or proprietary dependencies without
  asking me. Don't copy code from GPL projects.
- Link Qt, libmpv and FFmpeg **dynamically** and let users replace them. Use a
  dynamic vcpkg triplet, since the default Linux triplet links statically.
- Build libmpv with `-Dgpl=false`, and FFmpeg without `--enable-gpl` or
  `--enable-nonfree`. Use no GPL-only Qt modules.
- List the main libraries and their licences in the README, and ship the licence
  texts in the Flatpak.
- Add a check that fails on a disallowed licence or a GPL build of FFmpeg or libmpv.

## Packaging

- The app is packaged as a **Flatpak**.
  - Do **not** grant `--share=network`.
  - Grant read-only access to the filesystem, so video folders can be anywhere.
  - Grant only what else is needed: display, audio, GPU, and D-Bus access to UDisks2
    (drive UUIDs) and the Files app (moving duplicates to the Trash).
  - Provide a script that produces a single `fezbeky.flatpak` bundle.
- Produce a SHA-256 checksum for the bundle.

## Tests

- Tests for each indexing stage, using small clips generated with FFmpeg.
- A video in several categories appears in each section but counts once in totals.
- Player: seeks are clamped, held-key seeks add up and then land exactly, and volume
  is limited and remembered.
- Source files are unchanged after scanning and indexing.
- Moved and renamed files, and unplugged drives, keep their data.
- No network: internet sockets are refused in the app and its child processes, and
  local ones still work.

## Out of scope

Searching inside videos, recognizing people, AI models, streaming, remote or phone
access, user accounts, cloud sync, video editing or conversion, and Windows or macOS
support.
