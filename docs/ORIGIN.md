> **Historical document.** This is the original specification Fezbeky was started from, kept unchanged below except that the copyright holder and app ID have been filled in. Some of it was changed or dropped later, including searching inside videos and recognising people. [ARCHITECTURE.md](ARCHITECTURE.md) describes what is built and planned now.

# Build: "Fezbeky", a local video library with content search

## How to work on this

1. First write an architecture plan to `docs/ARCHITECTURE.md`: modules, database
   schema, indexing pipeline as a state machine, process and threading model,
   and how each hard constraint is enforced. **Stop and wait for my approval.**
2. Then build one milestone at a time (see "Milestones"). Each must build, run
   and pass its tests. Stop after each one, say what works, what doesn't and
   what you couldn't test, and wait for my go-ahead.
3. If a requirement is impractical or conflicts with another, say so and propose
   an alternative. Don't silently drop or weaken it.

Values for the first release:

- Copyright holder: `Ed Waldner`
- App ID: `io.github.ew98.Fezbeky`

## Goal

Build a desktop app in C++ that browses, plays and searches video files on local
drives. Searching what is *inside* the videos (speech, on-screen text, visual
content and people) is the main feature. Everything runs on the user's machine.

- **Platform:** Ubuntu 24.04 LTS and 26.04 LTS only, x86-64, Wayland and X11.
  Don't add code, abstractions or build options for Windows or macOS.
- **Name:** use "Fezbeky" for display and `fezbeky` for the binary, package,
  namespace and folder names. Define the name and app ID once in CMake and
  generate all other uses from there.

## Hard constraints

- **No network access at runtime.** No servers, cloud APIs, telemetry, update
  checks, crash reporting, or downloading of models or fonts. Local
  inter-process communication (Unix domain sockets, D-Bus) is allowed.
- **Local filesystem only.** The user adds folders from any mounted drive. There
  is no other source of media.
- **Never modify source video files.** Open them read-only. All app data lives in
  the app's own folders, found through `QStandardPaths`, never hardcoded.
  Outside Flatpak these are normally `~/.local/share/fezbeky/` and
  `~/.config/fezbeky/`.
- **Models are never fetched by the app.** A separate `install-models.sh`
  downloads them once, or the user imports a folder of model files in the app.
  Verify checksums. If a model is missing, disable only the features that need it
  and explain how to install it. Playback, browsing and tagging work without
  any models.

## Stack

- C++20, CMake, and vcpkg with a pinned manifest.
- UI: Qt 6, with QML for the grid and player. Choose and document one minimum Qt
  version. Don't rely on Ubuntu's Qt packages, whose versions differ between the
  two releases.
- Playback: libmpv through its render API, not window-ID embedding, which is
  unreliable on Wayland. Configure Qt Quick to use OpenGL to match.
- Media analysis: FFmpeg libraries (libavformat, libavcodec, libswscale).
- Speech: whisper.cpp, with Vulkan where available and CPU fallback.
- Visual search, OCR and faces: ONNX Runtime on CPU, with CLIP or SigLIP, PaddleOCR,
  YuNet and SFace models in ONNX format.
- Database: SQLite with FTS5 and sqlite-vec.
- Folder watching: efsw.

Everything must work without a GPU. Use smaller default models on CPU (Whisper
`base` or `small`, a ViT-B image model) and let the user choose larger ones.

### Process model

- Run indexing in a separate low-priority worker process, so a crash or heavy
  load never affects the UI. Restart it after a crash and skip a file that
  crashes it repeatedly.
- Never block the UI thread. All disk, database, decoding and inference work is
  asynchronous.

### System integration

- Keep system access (drive UUIDs through UDisks2, power state through UPower,
  show in file manager) in its own classes, so it can be faked in tests.
- Use `std::filesystem` for paths. Never assume mount locations or valid UTF-8
  filenames. Drives may be ext4, NTFS or exFAT.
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
- Skip corrupt or partly written files with a visible, logged reason, and retry
  when the file changes. They must never crash the app.

## Library and drives

- Watch added folders for new, changed and deleted files, with a periodic rescan
  for missed events.
- Identify files by size plus a hash of the first, middle and last 1 MB, so moved
  or renamed files keep their tags, index and thumbnails. Treat identical copies
  as one video with several locations.
- When a drive is unplugged, keep its videos and mark them "offline". Match drives
  by filesystem UUID, not mount path, and store paths relative to the volume root.
- Keep **user data** (tags, categories, named people and confirmed faces, chosen
  posters, playback positions, smart collections) separate from **derived data** (thumbnails, transcripts, OCR text,
  embeddings, unconfirmed face groups). "Clear derived data" must never delete user data.
- Version the database schema and migrate it safely between releases.

## Thumbnails sampled from the video

- **Poster icon:** sample frames across the video, skipping the first and last 5%.
  Reject black, blank, blurry and fade frames by scoring brightness, variance and
  sharpness, then pick the best. The user can set the current player frame as the
  poster instead.
- **Scene strip:** detect scene changes and keep one representative keyframe per
  scene, with a maximum interval so long static scenes are still sampled. Show it
  as a clickable strip in the player. Use embedded chapters as well if present.
- **Hover-scrub:** moving the pointer across a tile previews its scene frames.
- Cache thumbnails as WebP in two sizes, keyed by file identity. Show a
  placeholder while one is being made.

## Library view: icon grid grouped by category or tag

The home screen is a grid of poster icons arranged in sections under headings.

### Grouping

- "Group by" menu: Category (default), Tag, Person, Folder, Drive, Date, Duration,
  None.
  Remember the last choice.
- Each section has a heading, video count, and collapse/expand. Headings stay
  visible while scrolling.
- Each video has **any number of categories** (broad groups such as Family, Travel,
  Tutorials) and **any number of tags** (details such as beach, 2024, guitar).
- When grouped by Category, Tag or Person, a video appears under each one it has but
  counts once in library totals. Selecting it in one section selects it everywhere.
  "Uncategorized", "Untagged" and "No named people" come last.
- Sort within sections by name, date, duration or recently played. Users can
  reorder and pin sections.
- A sidebar lists categories, tags and named people with counts.

### Where categories and tags come from

1. Added by the user.
2. Suggested from folder names and embedded metadata.
3. Suggested from content: compare scene-keyframe embeddings with the names and
   descriptions of the user's categories and tags, plus a built-in starter list.

Suggestions look different from confirmed tags and can be accepted or rejected one
at a time or in bulk. Never re-suggest a rejected tag or category, and never
overwrite a user's choice.

### Editing

- Select multiple videos to add or remove categories and tags. Support dragging
  onto a sidebar item to add it, autocomplete, and undo.
- Rename, merge, delete and color tags and categories.
- Support JSON export and import of all user data.

### Tiles

- Show poster, title, duration, watched progress and up to 3 tags. Adjustable size.
- Arrow keys move across tiles and sections, Enter plays, T edits tags.
- Virtualize the grid so only visible tiles are loaded.

## Content indexing

Index each video in stages. Each stage is resumable, cancellable and rate-limited:

1. **Metadata:** duration, resolution, codecs, embedded tags, dates, path.
2. **Scenes:** scene detection, poster and scene keyframes.
3. **Subtitles:** embedded and sidecar `.srt`, `.ass` and `.vtt` text with
   timestamps. Image-based PGS subtitles only need to display, not be indexed.
4. **Speech:** local transcription with timestamps and language detection.
5. **On-screen text:** OCR on scene keyframes.
6. **Visual content:** image embeddings for scene keyframes, so "dog on a beach"
   or "whiteboard diagram" works.
7. **Faces:** detect and group faces (see "People"). Only runs if turned on.

An indexing panel shows progress per stage, with pause, resume, "index this first",
and an option to run only on AC power. Record which model produced each result, so
changing a model re-indexes only the affected stage.

## People (face recognition)

- Off by default. The first time the user turns it on, explain that face data is
  stored only on this machine and can be deleted at any time.
- Detect faces on scene keyframes plus extra sampled frames, since people often
  appear between keyframes. Ignore faces too small or blurry to identify.
- Compute a face embedding for each, and group similar faces across the whole
  library. Prefer splitting one person into two groups over mixing two people.
- A People screen shows each group as a face icon sampled from the video, with video
  and appearance counts. The user can name, merge, split, hide or ignore groups, and
  remove wrong faces.
- The app never guesses a name. It only matches new faces to people the user has
  named. Uncertain matches appear as "Is this Anna?" to confirm or reject.
- Never undo a user's correction when re-indexing or regrouping. If the face model
  changes, recompute embeddings from the confirmed faces' source frames. If a source
  is offline, keep the assignment and recompute later.
- Selecting a person shows their videos and each moment they appear. In the player,
  a People panel lists who appears, with clickable times.
- "Delete all face data" removes face crops, embeddings, groups and names after
  confirmation. It is separate from "Clear derived data". Leave face data out of JSON
  export unless the user chooses to include it.
- Use models whose weights allow redistribution and commercial use, such as YuNet for
  detection and SFace for recognition. Don't use InsightFace's pretrained model packs,
  which are for non-commercial research only. Verify the current licence terms.

## Search

One search box covers everything.

### Matching

- Combine full-text search (FTS5 over transcripts, subtitles, OCR text, filenames,
  tag names and category names) with visual similarity search (sqlite-vec, with the
  query embedded by the matching text encoder). Merge with reciprocal rank fusion.
- Apply a relevance cutoff to visual matches, adjustable in Settings. Similarity
  search always returns something, so without a cutoff every query looks like a hit.
- Content results are **moments**, not just files: thumbnail, timestamp, matching
  text with highlights, and source (speech, subtitle, on-screen text or visual).
  Selecting one plays from that moment. Filename, tag and category matches link to
  the whole video and are labelled as such.
- Merge near-duplicate moments, such as the same line in speech and subtitles.
- Other filters: folder, drive, date, duration, resolution, has-speech, language.

### Restricting by tag, category and person

| Typed | Meaning |
|---|---|
| `tag:beach` | Has this tag |
| `tag:beach tag:2024` | Has both tags |
| `tag:beach,lake` | Has either tag |
| `-tag:work` | Does not have this tag |
| `category:Family` or `cat:Family` | In this category |
| `cat:Family cat:Travel` | In both categories |
| `cat:Family,Travel` | In either category |
| `-cat:Work` | Not in this category |
| `tag:"road trip"` | Names with spaces |
| `tag:none` / `cat:none` | Untagged / uncategorized |
| `person:Anna` | Anna appears in the video |
| `person:Anna person:Ben` | Both appear in the video |
| `person:Anna,Ben` | Either appears |
| `-person:Ben` | Ben has not been identified in the video |

- Example: `cat:Family tag:beach -tag:2019 dog running` finds moments showing or
  mentioning a dog running, only in Family videos tagged beach and not 2019.
- With only `person:` and no search text, offer the moments that person appears as well
  as the videos. With search text, rank moments where they are on screen higher.
- The same restrictions can be set by clicking in the sidebar (match all, match any,
  exclude). They appear as removable chips, and typed and clicked filters stay in
  sync.
- Autocomplete names and show video counts. Names ignore case.
- With no search text, show all matching videos in the grid. With search text, show
  matching moments, optionally grouped by category.
- For an unknown name, show "No tag called X" with close matches. Never silently
  ignore it.
- If nothing matches, offer "Search all videos" to drop the restrictions.
- Only confirmed tags and categories restrict by default, with a toggle to include
  suggested ones. `person:` uses confirmed and high-confidence matches.
- Any filter combination can be saved as a smart collection.

### Search implementation

- Apply restrictions **before** ranking, in both full-text and vector search. Taking
  the top N and then filtering loses valid matches when the restriction is narrow.
- Benchmark vector search early with realistic data. If a full scan misses the
  performance target, use quantized vectors and re-score the best candidates at full
  precision.

## Player and keyboard controls

The player has play/pause, a seek bar, volume, the scene strip, subtitle and audio
track selection, and a transcript side panel where clicking a line jumps there. It
must be fully usable without a mouse.

| Key | Action |
|---|---|
| Space or K | Play / pause |
| Left / Right | Back / forward 5 s |
| Shift+Left / Shift+Right | Back / forward 1 s (exact) |
| Ctrl+Left / Ctrl+Right | Back / forward 60 s |
| Keypad 0-9 | Jump to 0%-90% of the video |
| Up / Down | Volume up / down 5% |
| M | Mute |
| , / . | Previous / next frame (while paused) |
| [ / ] | Slower / faster playback |
| PageUp / PageDown | Previous / next scene |
| N / Shift+N | Next / previous search match in this video |
| F or double-click | Fullscreen |
| Esc | Leave fullscreen, then return to the library |
| S / A | Cycle subtitles / audio track |
| Ctrl+F or / | Focus the search box |
| ? | Show the shortcut list |

- Holding Left, Right, Up or Down repeats the action. Combine rapid seeks so they
  don't queue up: fast keyframe seeks while held, then one exact seek on release.
- Clamp seeks to the start and end. Limit volume to 0-100%, with an optional setting
  to allow 130%.
- Show a brief overlay for each seek (time and position) and volume change, including
  in fullscreen.
- Remember volume and mute between sessions, and the last position per video.
- Player shortcuts apply only when the player has focus. Typing in the search box
  must never trigger them.
- Keypad digits work with Num Lock on or off, and are told apart from arrow keys
  (`Qt::KeypadModifier`). Top-row digits do the same jump by default.
- Shortcuts and step sizes can be changed in Settings, with conflict detection and
  "reset to defaults".
- Route all input through one command layer (such as `seekRelative`, `seekPercent`,
  `changeVolume`) shared by keys, buttons and menus.

## General UI

- Screens: library grid, search results, player, People, indexing panel, Settings (folders,
  models, performance, shortcuts, clear derived data) and About.
- Dark and light themes, HiDPI support, and accessible names on controls.

## Performance targets

Measure these with a synthetic library of 10,000 videos and 500 hours of indexed
content. Report the hardware and results, including any misses.

- Cold start under 1 s.
- Grid scrolling at 60 fps in any grouping.
- Search results in under 300 ms after the query is submitted, with and without
  restrictions, once models are loaded.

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
- Check the licence of each model's weights separately from its code.
- Maintain `THIRD_PARTY_NOTICES.md` with each component's version, licence and source
  link. Ship it with the full licence texts, show them on the About screen, and
  provide the corresponding source for LGPL libraries.
- Add a check that fails on a disallowed licence or a GPL build of FFmpeg or libmpv.

## Packaging

- **Flatpak is the primary package.** Set it up in milestone (a), since sandbox
  permissions affect folder access and drive detection.
  - Do **not** grant `--share=network`.
  - Grant read-only access to the home folder, `/media`, `/run/media` and `/mnt`.
  - Grant only what else is needed: display, audio, GPU, and D-Bus access to UDisks2
    (drive UUIDs) and UPower (power state).
  - Provide a script that produces a single `fezbeky.flatpak` bundle.
- **`.deb` is secondary**, in the final milestone. Build with CPack in clean 24.04 and
  26.04 containers, bundling the LGPL builds of mpv and FFmpeg rather than depending
  on Ubuntu's GPL builds.
- Distribute models separately from the app.
- Produce SHA-256 checksums for release files.

## Tests

- Unit tests for each indexing stage, using small clips generated with FFmpeg. Use
  real synthesized speech for transcription tests.
- Query parser: quotes, commas, exclusions, unknown names, and "both" versus
  "either" for tags, categories and people.
- A video in several categories appears in each section but counts once in totals.
- Restricted search: a narrow restriction still returns every valid match above the
  relevance cutoff.
- Faces: grouping, naming, merging and splitting; corrections survive re-indexing;
  "Delete all face data" leaves nothing behind in the database or on disk. Use
  synthetic or openly licensed face images.
- Keyboard: key mapping, focus handling, clamping, and Num Lock on and off.
- Source files are unchanged (content and modification time) after a full index,
  tag, play and clear cycle.
- Moved and renamed files, and unplugged and reconnected drives, keep their data.
- No network: run the full index and search pipeline in a container with
  `--network none`. Also trace it and fail on any attempt to open an internet socket.
  Don't depend on unprivileged `unshare`, which Ubuntu 24.04 restricts by default.
- Smoke test the packages on both Ubuntu versions.

## Milestones

- **(a) Play, browse and organize:** folders, poster icons, player with keyboard
  controls, manual categories and tags, grouped grid, tag and category filtering,
  and a working Flatpak.
- **(b) Scenes:** worker process, scene detection, scene strip, hover-scrub, and
  previous/next scene keys.
- **(c) Text search:** subtitles, transcription, transcript panel, restricted
  full-text search, search results as moments, and next/previous match keys.
- **(d) Visual search:** OCR, image embeddings, combined ranking, restricted visual
  search, and content-based tag suggestions.
- **(e) People:** face detection and grouping, People screen, naming and corrections,
  `person:` search, group by Person, and the player's People panel.
- **(f) Release:** `.deb` packages, performance tuning, licence checks, and a README
  covering installation, model setup, hardware guidance and shortcuts.

## Out of scope

Streaming, remote or phone access, user accounts, cloud sync, video editing or
conversion, and Windows or macOS support.
