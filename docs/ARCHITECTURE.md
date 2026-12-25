# Fezbeky: architecture

How Fezbeky works today, and why. The original requirements, trimmed to what was built, are in `ORIGIN.md`; where the two differ, this document is right.

## Scope

Fezbeky is a local video library and player: it browses, organises and plays videos. What it doesn't do is listed once, under "Skipped features" at the end.

## Decisions

1. **App ID and copyright holder: settled.** App ID is `io.github.ew98.Fezbeky`. The licence line is `Copyright (c) 2026 Ed Waldner`.
2. **Separate worker process.** Making thumbnails decodes untrusted files. Decoding them in the window's process would break "corrupt files must never crash the app".
3. **Files edited in place: agreed.** Rewriting a file's tags changes its size/hash identity, which would orphan your tags. If the path is the same but the content changed, user data carries over to the new identity and derived data is rebuilt. If another copy of the old content still exists, user data is copied instead.
4. **Build tools.** `build.sh` lists the packages it needs and checks for them.
5. **Startup: settled.** The app takes no video file on the command line; it opens on the library.
6. **Settings: settled.** A settings (gear) button in the main window opens a Settings screen. One of its sections is **Video folders**, where the user adds and removes the folders the library scans. Settings are stored in the app's config folder (QStandardPaths), never hardcoded.
7. **Quitting.** Ctrl+Q quits from the window. Termination signals (logout, shutdown) also close the app cleanly. Ctrl+C in a terminal isn't a supported way to use the app.
8. **Hardware decoding.** Intel and AMD GPUs use VA-API. On NVIDIA cards mpv decodes on the CPU, because the open-source nouveau driver can't decode video on many of them.
9. **Default grid layout: changed from the original specification.** The home screen opens as one flat grid of all videos from all video folders. "Group by" offers None (the default), Category, Tag and Folder. Tiles show up to 3 tags under the title, and the sidebar lists categories and tags with counts. A small badge in the thumbnail's top right corner counts a video's categories and tags; pointing at it for 0.2 seconds lists them all over the picture, as part of the tile, so the wheel keeps scrolling the grid.
10. **The app never writes to video folders.** Moving files to the Trash, from the Duplicates tool (decision 20) or from the library when Settings allows it (decision 24), is the one way files there can change, and even then it is the desktop's file manager that moves them. Video folders can be anywhere on the filesystem, with any ownership and permissions. Whatever the filesystem would allow, the app itself never creates, writes, renames, deletes or changes the permissions or timestamps of anything in a video folder. It only lists directories, reads file stats and opens files with `O_RDONLY`. The folder tree, database, thumbnails and settings live only in the app's own folders. How this is enforced:
    - **In code:** only `FolderScanner`, `FileIdentifier` and the player and worker file openers touch video folders. They use a read-only API, `SourceFile`, with no write methods. A lint check rejects write calls (`O_WRONLY`, `O_RDWR`, `QFile::WriteOnly`, `rename`, `unlink`, `remove`, `chmod`, `utime`, `QFile::setPermissions`, `QDir::mkpath`) outside the app-data code.
    - **In tests:** an integration test scans, indexes and plays from a fixture tree. It then checks that every file and folder in the tree, including its timestamps, is unchanged.
    - **Flatpak:** `--filesystem=host:ro`, so folders anywhere on the system are visible but the sandbox refuses writes to all of them. This replaces the earlier `home`, `/media`, `/run/media` and `/mnt` list, which hid folders elsewhere.
    - **Outside Flatpak:** there is no sandbox, so the code and test guarantees above are what protect the folders.
    - Files and folders the user can't read are skipped. They are listed in Settings → Video folders as "not readable" and are never treated as errors.
11. **Keeping the library in sync with changing source trees.** `library.db` records every folder and video location: volume UUID, path relative to the volume root, size, modification time and content identity. It is synced with the source folders in four ways:
    - **At startup:** a full rescan, since the app can't see changes made while it was closed.
    - **While running:** efsw watches each video folder and applies changes within seconds.
    - **Periodically:** a full rescan every 30 minutes by default, set in Settings → Video folders, plus a "Rescan now" button. This catches missed watch events, which are common on network and removable drives.
    - **When a drive is mounted:** a rescan of that drive.

    A rescan only reads directory listings and file stats. It re-hashes a file only when its size or modification time changed. It reconciles as follows:
    - A new file becomes a new video.
    - A moved or renamed file, recognized by its content identity, keeps its tags, categories, posters and index.
    - A video whose file is gone leaves the library, with its thumbnail, whatever the reason. There is no list of missing videos, because a scan can make everything again except what the user added. Tags, categories and the watch position are kept out of sight, and return if a file with the same content is found, also under another name.
    - Videos on an unplugged drive are marked **offline** and stay.
    - Videos of a video folder that is gone from a connected drive stay too, dimmed and marked "Folder not found", until the folder is back, changed or removed (decision 23). The folder watcher doesn't see a watched folder itself being renamed, so every 5 seconds the app asks whether each video folder is still there; that stats the folders and opens nothing.
    - A removed or emptied folder disappears from the tree.
    - Nothing is ever written to the source folders.
12. **Backup and restore, in Settings and by command, for keeping the library safe and moving it to another machine.**
    - **In the app:** Settings → Backup has **Back up…** and **Restore from a backup…**.
      - These use the desktop's own file dialogs. From the Flatpak they go through the file chooser portal, which gives the app access to just the chosen file.
      - A backup is built in the app's data folder, then copied into the chosen file, because SQLite needs files beside the one it writes.
      - Before a restore, the chosen file is copied in and checked in the background, and a confirmation shows what it holds. Cancel deletes the copy, and leaving Settings during the check drops it.
      - The restore stops the indexer, then closes, replaces and reopens `library.db` on the library thread, reloads the settings, and starts the indexer again.
      - Poster URLs carry a library generation, so the window never shows a cached poster for a video number that now means another video.
    - **By command:** `fezbeky --backup FILE`, `--restore FILE` and `--backup-info FILE` run without a window, so they work over SSH. `-` means standard output or input, which is how they work from the Flatpak: `flatpak run io.github.ew98.Fezbeky --backup - > fezbeky-backup.db`. A restore by command refuses while the app is open; the app holds a lock file.
    - **What a backup holds:** one SQLite file made with `VACUUM INTO`, so it's consistent while the app runs. It holds `library.db` (tags, categories, video identities, folders, locations, watch positions), `settings.ini`, and by default `derived.db`'s details and the poster images. They can be left out (`--without-thumbnails`, or the checkbox) for a smaller file, and are rebuilt by indexing.
    - **Restore safety:** the file's integrity, format and schema are checked first, and nothing changes if any check fails. The replaced library and settings are kept beside them as `*.before-restore-<time>`. A damaged library, which SQLite can't copy, is kept byte for byte. An older backup is upgraded by the usual migrations.
    - **Other machine, other paths:**
      - USB drives are found by filesystem UUID wherever they're mounted.
      - `--map-folder OLD=NEW`, or removing the folder and adding the new one in Settings, re-points a folder, and its videos are recognised by content on the first scan.
      - A folder at the same path on a different disk is handled the same way: its old disk's entries are dropped, and videos with user data keep it until found again.
13. **Fullscreen playback cost.**
    - Frames are drawn at the video's own size, or the window's if that is smaller, and the window enlarges them on the GPU. Drawing at screen size made a 720p frame take 53 ms on the CPU path in a 2560×1440 window, and dropped 37% of frames.
    - On the CPU (shared-memory) path, mpv uses libswscale's fast mode: 1.4 ms per 1080p frame instead of 26 ms, which 60 fps video needs. It can soften fine coloured edges slightly; the GPU path isn't affected.
    - The window updates one texture per buffer in place instead of making a new one per frame.
    - On the CPU path mpv leaves the black bars transparent, so the player makes them solid. Otherwise the desktop shows through, which flickered.
    - **Slow graphics cards.** If drawing takes more than 90% of the time between two frames, averaged over 25 frames of steady playback (`DrawingPace`), the player switches to the CPU path in the middle of the video and logs why. A GT 1030 with the nouveau driver needed 83 ms for a 720p frame and showed 12 of 25 frames per second.
      - The video track is turned off while mpv's renderer is replaced, and back on after. The sound plays on and the window keeps the last picture.
      - The same switch happens if the card can be opened but then can't share its pictures with the window.
      - If 10 frames in a row take more than twice the time there is, it switches at once, without waiting for steady playback.
      - Later videos start on the CPU path. The settings remember the card for 30 days, with its driver and the kernel version, so a new card or driver gets its chance at once, and a computer that was only busy gets another one later.
      - `FEZBEKY_SLOW_CARD_MS=80` makes any card seem that slow, for tests.
      - `FEZBEKY_CARD_FAILS_AT=1` makes any card seem unable to share its first set of buffers, for tests.
      - `FEZBEKY_MEMORY_FAILS=1` makes shared memory seem unavailable, for tests.
    - When playback stops, the log reports the video's frame rate and the rate shown, the drawing times and mpv's dropped frames. `PlaybackStats` counts only steady playback at normal speed, from 1 second after a pause or jump. `StartPace` measures the first 2 seconds instead, in the player and in the window. `ShownPace` counts the pictures that really reach the window. It separates preparing a frame, waiting for the graphics card (with the time the card itself measured, if it can) and waiting for the window to hand back a buffer.
    - If the graphics card refuses to decode a video, mpv's warnings stay in the log, followed by a line that says the processor does it instead.
    - **Decoding and drawing open the graphics device separately.** The kernel numbers a card's memory per open file. With one file for both, Mesa's and Intel's drivers interfered: decoding failed after about ten pictures, and the player sometimes crashed.
    - If decoding fails partway, the player sets mpv's `hwdec` to `no`, which goes on from the current position. mpv's own fallback tries the card in another way and shows nothing until the next keyframe.

14. **Hiding a category or tag (a reverse filter).**
    - The eye button next to a label in the sidebar, or **Hide this category / tag** in its right-click menu, hides it in every view: the flat grid, groupings, other filters and search.
    - A video stays visible while any category it is in is shown. It is hidden once all its categories are. Uncategorised videos are only affected by tags.
    - A hidden tag always hides its videos. Otherwise it would do nothing for videos that have a shown category.
    - A hidden category has no section of its own when grouping by category.
    - Several labels can be hidden at once. "N hidden · Hide all · Show all" sits under **All videos**. **Hide all** hides every category and tag there is at that moment. Videos without any stay visible, and a label added later is shown.
    - Choosing a hidden label in the sidebar still shows all its videos, including those in other hidden labels.
    - Videos that a filter or search takes out of view are deselected, so labels only go to videos that are visible.
    - Hidden labels are remembered in `settings.ini` (`view/hiddenLabels`, label ids), so they are carried by backups. A deleted label stops being hidden.

15. **No popups over the grid.** A `ToolTip` is a popup and swallows the mouse wheel, so the full title is drawn as part of the tile instead.
16. **Own folder picker (`FolderPicker.qml`).** Qt's non-native `FolderDialog` can't choose the folder it is showing: it selects the first folder inside, or disables its button if there is none. Ours adds the folder it is in, or the one clicked, and its button names that folder. It only lists folders.
17. **Posters from awkward videos.**
    - If the wanted time can't be reached (keyframes far apart, or a picture that ends before the stated length), the last decoded frame is used.
    - Decoding for a poster stops after 1,000 picture packets per position, or about 20 seconds once there is a frame.
    - The scaler draws into padded, aligned rows. It writes whole blocks of pixels, which went past the end of the buffer for some picture widths and crashed the indexer.
    - `DerivedStore::kIndexerRevision` is raised when the indexer learns to read more files. Failed and skipped videos are then tried again.
    - A failed video is tried once more each time the indexer starts, five attempts at most, and again whenever the file changes. The reason is logged.

18. **Picture strip in the player.**
    - One picture about every 10 seconds: closer together in videos shorter than 2 minutes, and further apart in ones longer than an hour, with at most 360 per video.
    - Each is the keyframe just before the wanted time, so spacing varies by a few seconds, and only a small part of the file is read and decoded. A 20-minute 1080p video took 4 seconds. Where keyframes are too far apart, frames between them are decoded, for up to about 30 seconds per video.
    - Every picture keeps its exact time, so a click lands on the picture that was clicked.
    - A video's pictures are one file, `<id>.strip`, beside its thumbnail. `derived.db` keeps its schema, so existing thumbnails aren't made again. Backups with thumbnails include the strips.
    - Strips are made after all thumbnails. New work interrupts them between videos, so a new video's thumbnail never waits for the strips of old ones.
    - At the start of each indexing run, thumbnails, strips and details of videos no longer in the library are deleted.
19. **Flip-through preview in the grid.** Resting the mouse on a thumbnail for half a second flips through the video's strip, three pictures a second, and starts again at the end. At most 40 pictures, spread over the whole video, so a long one takes about 13 seconds. It uses the strips of decision 18, so it opens no video file and works while a drive is unplugged. Scrolling under a still mouse doesn't start it.
20. **Duplicates.** A tool, opened from the sidebar, that finds identical files and other versions of a video, and can have the ones the user ticks moved to the Trash. This, and moving videos from the library (decision 24), are the agreed exceptions to decision 10.
    - **First a rescan:** each search starts by checking the video folders, which only reads folder listings, and compares only once that is done. The library can be behind the disk, as for the minutes after folders were renamed and changed in Settings, and the search opens the files themselves. Files it still can't open are counted, and the page suggests checking the video folders.
    - **Finding:** the library already knows files that share an identity (size and three samples). Those are read in full and compared by a BLAKE2b hash, so only files with exactly the same contents are listed. One file reached by two paths (a hard link, or a folder mounted twice) is not a duplicate.
    - **Choosing:** nothing is ticked at first, and one copy of each video can't be ticked. "Are you sure?" lists every file, with Cancel as the default button.
    - **Checking by eye:** every copy has a Play button that plays that very file, with its full path shown. These previews don't change the video's saved position.
    - **Just before moving:** every file, and a copy that stays, must still have the size and modification time seen in the search. Otherwise nothing is moved.
    - **Moving:** the app asks Files (Nautilus) over D-Bus to do it (`org.gnome.Nautilus.FileOperations2.TrashURIs`), then checks which files have gone. The app keeps its read-only access. The Trash portal can't be used, because it refuses files the app can't write to.
    - **Limits:** it needs the Files app, so it doesn't work on other desktops. The Flatpak's permission to talk to Files covers everything Files offers over D-Bus, which includes deleting; the app only ever calls `TrashURIs`. If a drive has no Trash, Files itself may ask whether to delete permanently.
    - **Other versions of a video** (converted, smaller, cut shorter) are found by percentage, 80% by default and set with a slider from 30% to 100%. At 100% only identical files are listed.
        - The strips (decision 18) show which pairs are worth a look and roughly how far one is shifted against the other. They can't give the percentage, because each file's strip has its pictures at different moments: versions of one test clip scored from 25% to 100% that way.
        - So the worker then decodes both videos' pictures at the same moments, up to 20 of the shorter one's. The percentage is the share that match, on a 16 × 16 brightness grid. What both videos show all the time (bars at the sides, a light middle, a fixed background) is subtracted first: without that, different videos of the same shape scored up to 100%. At least 4 pictures that differ from it must match. On three sets of generated clips, versions scored 90% to 100%, other videos 0%, also with the same bars or light, and a video sharing about half its length 58%. It hasn't been measured on real videos.
        - When fewer than 6 pictures differ from what is common and no percentage comes out, the app can't tell. If at least half of the pictures look alike, the pair is still listed as "Might be alike", at every setting below 100%: the user would rather judge than miss one.
        - The page shows at most 99% for these, because 100% would read as identical.
        - A group is built around its longest video. The first one listed is the sharpest of the full-length ones, and the percentages shown are against it.
        - These are suggestions: "Tick identical copies" leaves them out, and the confirmation says how many ticked files are only alike. When one is moved, its tags and categories are added to the file that stays.
    - **After moving:** a video with no other file leaves the library at once, as with any deleted file. Put back from the Trash, it returns with its tags. One that has another copy stays, also if that is on a drive that isn't connected.
        - Not recognised: mirrored, rotated or strongly cropped versions, and videos without any usable picture.
    - **In the background:** a search goes on while the user does something else in the app. The library's top bar shows its progress, and a message tells when it is done. It runs at the lowest processor and disk priority, and stands still while a video plays, so it can't disturb playback.
    - **Kept results:** `comparisons.db` keeps the hash of every file read in full and the percentage of every pair looked at closely, so a later search only does what is new. They are used only while a file's size and time, or a strip's time, are the same. Backups leave it out.
21. **Window size.** One window for the library and the player, freely resizable; the video fills it, keeping its proportions.
    - The first time it takes at most 80% of the screen's width and height. GNOME maximizes a new window that is nearly as large as the screen, and a maximized window can't be resized.
    - The last size, and whether it was maximized, are kept in `settings.ini` (`view/windowSize`, `view/windowMaximized`). The position can't be: Wayland doesn't let apps choose it.
    - On Wayland the app draws its own frame, and Qt's has edges of 3 pixels. `WindowEdges` adds 6 pixels inside the left, right and bottom edges, and 16 at the lower corners.
    - `CursorTheme` gives Qt the name and size of the desktop's pointer theme, from the settings portal, and the Flatpak sets `XCURSOR_PATH`. Without them the Flatpak only has a few built-in pointers, none of them for resizing.
22. **A private log.** For finding out afterwards what went wrong. It is never sent anywhere.
    - **Where:** `logs/fezbeky.log` in the app's data folder; in the Flatpak that is `~/.var/app/io.github.ew98.Fezbeky/data/fezbeky/logs/`. The folder has mode 0700 and the file 0600. At most 5 files of about 2 MB, and backups leave them out.
    - **What:** start and end, warnings and errors of all three processes, crashes with the call stack, files that couldn't be read, the file the indexer was on when it crashed or hung, and folders whose drive isn't connected. It names the user's files, because finding a problem usually needs that.
    - **How:** `AppLog` handles Qt's messages, and points stdout and stderr at the file, for what libraries write there. The processes append to one file, and each notices when another has started a new one. The worker and player find it through `FEZBEKY_LOG`. The same message several times in a row is written once, with a count.
    - **FFmpeg in the worker** reports through `FfmpegLog` instead of printing. Its decoding errors name the frame, so they never repeat word for word, and a damaged video gave one or two for every frame: on one test machine 270,000 lines in a day, which pushed the rest of the log out. Only warnings and errors are kept, and of those the first 10 for each file read, followed by how many were left out.
    - **Not in the system journal,** unless the app is started from a terminal: then messages are shown there as well. The journal still shows that the app was started and stopped, which the desktop writes. The commands that run without a window, such as `--backup`, don't use the log. Neither do the messages before it is opened, such as that the data folder can't be written to. A second start while the app is open only leaves a line in the log.
    - **Not to Ubuntu's crash reporter:** `CrashHandler` writes its note, then marks the process as not dumpable, so the kernel makes no memory dump and doesn't start Apport. This is done only during the crash, because it also hides a process from debuggers and desktop portals. `FEZBEKY_CORE_DUMP=1` leaves the crash to the system, for debugging.
    - **Crash of the window itself:** `SessionMark` keeps the file `logs/running` while the app is open. If it is there at the next start, the log says that the app didn't end properly.
    - **Settings → Log** opens the folder and clears the log.

23. **Changing a video folder in place.** Settings → Video folders has **Change…** next to **Remove**, for a folder that was renamed or moved, also to another drive. It takes a typed path or **Browse…**, and the folder keeps its place in the list.
    - **What is kept:** the library points the folder's records at the new path in one step, so every video keeps its number, and with it its tags, categories, watch position, poster, thumbnails, strips, details, the date it was added and the strip comparisons of the Duplicates tool. Removing the folder and adding the new one instead keeps only what the user added; the rest is made again.
    - **The scan that follows** finds a file at the same place in the new folder by its name, size and time, without reading it. A file rearranged inside the folder, or copied without its time, is read and recognised by its content, as always. A file that is really gone leaves the library.
    - **Not moved:** the checksums the Duplicates tool keeps for videos with more than one file. They are keyed by path and are read again once, which only touches those few files.
    - **Refused:** a path that isn't a folder, one already in the list, and one inside or around another folder in the list.
    - When the new folder is inside the old one on the same drive, or around it, nothing needs moving; what the new folder doesn't hold leaves the library.
    - **Typing a path:** the boxes for adding and changing a folder, and the one at the top of the folder picker (Ctrl+L or "/" from its list), suggest folders as you type. `PathCompleter` lists the folders inside the typed parent on a thread of its own, so a slow drive never holds up typing, and matches the last part loosely: every typed character in order, ignoring case, ranked by a match at the start, at the start of words and in one run. Up and Down choose, Tab or Enter takes one, Esc closes the list. It only lists folders, as the picker does.
    - **Remove waits 5 seconds** with **Undo** in the folder's row, instead of asking first. Its label is red, to tell it from Change… next to it. Leaving Settings removes what waits at once; closing the app meanwhile keeps the folder.

24. **Moving videos to the Trash from the library.** Off at first; Settings → Moving videos to the Trash turns it on (`library/allowTrash` in `settings.ini`).
    - **Choosing:** the Delete key, or **Move to Trash** in a video's right-click menu, takes the selected videos, or the current one when none is selected. Both are missing while the setting is off.
    - **Undo instead of a question:** the videos are dimmed for 5 seconds, with a bar under the grid that counts down and has **Undo**. Choosing more starts the 5 seconds again for all of them. Quitting the app meanwhile moves nothing.
    - **Only the file the tile plays** is moved. Other copies of the video stay where they are, and keep it in the library with its labels; the next one becomes the file it plays. A video whose drive isn't connected, or whose file can't be found, is left out, and the bar says so.
    - **Moving** is done by `VideoTrash` as in the Duplicates tool: just before, each file must still have the size and modification time it had when it was chosen; the Files app moves it (`FileTrash`); the app then checks which files have gone and takes their videos out of the library at once. Put back from the Trash, a video returns with its tags and categories, as any file that comes back. The bar says how many were moved, and why any weren't. The log notes the numbers, not the names.
    - **Open Trash in Files,** under Tools in the sidebar, shows the Trash of every mounted drive in the Files app, which is where videos are put back. Fezbeky has no Trash view of its own: it couldn't restore anything, since it never moves files itself. It asks Files through `org.freedesktop.Application.Open` on Files' own bus name, which the Flatpak may already talk to, so no new permission is needed. It is there whether or not the setting is on, since the Duplicates tool moves files to the Trash too.

## Requirements that conflict or have limits

- **Playback crashes (agreed):** libmpv runs in its own process, `fezbeky-player`, so a file that crashes or hangs it cannot take down the app. The app shows a warning dialog and stays open. Video frames are shared between the processes.
- **Hash limits:** an edit only in the unhashed middle of a file keeps the same identity. A changed modification time therefore also triggers re-indexing.

## Platform choices

- **Qt 6.10 minimum**, built by vcpkg. From 6.10 the Wayland client [lives in qtbase](https://lists.qt-project.org/pipermail/development/2025-May/046362.html), so we avoid the qtwayland module, whose compositor is [GPL-only](https://doc.qt.io/qt-6/qtwaylandcompositor-index.html).
- **Flatpak runtime:** `org.freedesktop.Platform`, not KDE's, so there is only one Qt. The version is pinned in the manifest.
- **vcpkg:** pinned baseline and a custom dynamic `x64-linux` triplet. libmpv gets our own overlay port with `-Dgpl=false -Dlibmpv=true -Dcplayer=false`. libplacebo and libdisplay-info, which mpv needs, have overlay ports too.
- **FFmpeg:** LGPL build with `--disable-network`, no GPL or nonfree flags.

## Processes and threads

- **`fezbeky` (UI process):** the GUI thread, Qt's render thread, one thread that writes `library.db`, and one that searches for duplicates.
- **`fezbeky-worker`:** scans and hashes files, reads video details and makes thumbnails. It is the only writer of `derived.db`. Runs at nice 19 with idle I/O priority. Stands still while a video is opened or plays, between files and between the pictures of a strip.
- **`fezbeky-player`:** runs libmpv and its audio output at normal priority. It draws through the render API into GPU buffers and passes them to the UI as dma-buf handles. If the graphics driver can't share buffers, it falls back to shared memory, which is slower.
- **Player failure:** if the process exits or stops answering, the UI shows "This video can't be played; the file may be damaged" with Try again and Back to library, then starts a fresh player process. Ordinary decode errors show a similar dialog without a restart. If neither the graphics card nor shared memory can bring pictures to the window, the player says so (`NoPictures`) and is stopped, and the dialog doesn't blame the file.
- **IPC:** unnamed Unix socket pairs (`MessageChannel`), where one packet is one CBOR message. They can also pass file descriptors, which video frames need. Messages cover jobs, progress, discovered files, cancel, heartbeat.
- **Supervision:** the UI restarts the worker with backoff. The worker records file and stage before starting, so a crash is blamed on the right file; 3 crashes skip it until it changes.
- **Non-blocking:** scanning, hashing, decoding and library writes never run on the GUI thread.

## Modules (`src/`)

- `core/`: `PictureStrip` (the strip's file format), `VideoProperties` (the basic facts about a video), `LocationState` (whether its file can be reached), `LabelKind` (tag or category), `ScanEntry` (one file found by a scan), `AppPaths` (QStandardPaths), `AppSettings` (settings.ini), `AppLock` (one instance), `AppLog`, `CrashHandler` and `SessionMark` (decision 22), `NetworkGuard`, `NaturalOrder`, `QuitSignals`, `UniqueFd` (owns an open file and closes it).
- `ipc/`: `MessageChannel`.
- `db/`: `Database`, `LibraryStore` (user data), `DerivedStore`, `ComparisonStore`, `UserDataBackup` (decision 12).
- `library/`: `FolderScanner`, `FileIdentifier`, `SourceFile` (read-only file access), `DuplicateChecker`, `VolumeResolver`, `DriveMonitor` (UDisks2).
- `decoder/`: `VideoReader` (details, thumbnails and strip pictures, with FFmpeg), `FfmpegLog` (FFmpeg's messages, decision 22).
- `index/`: `WorkerSupervisor`, `WorkerProtocol`. Used by the UI to run the worker.
- `catalog/`: the app's record of the videos and their tags. `LibraryService` keeps it in step with the video folders, `LibraryWriter` owns `library.db` on a thread of its own, and `LibrarySnapshot` is what the library held at one moment, for the screens.
- `duplicates/`: `DuplicateSearch` (finds identical files and other versions of videos, on a thread of its own), `StripComparer` (tells whether two videos show the same, by their pictures), `DuplicateGrouping` (which files are listed together, and in what order).
- `trash/`: `FileTrash` (asks the file manager to move files to the Trash), `TrashMover` (the same, and watches until they are gone).
- `worker/`: `WorkerHost`, `ScanTask`, `IndexTask`, `LookTask` (pictures at exact times, for comparing videos).
- `player/`: `PlayerHost` (libmpv, in the player process), `VideoOutput` (draws its pictures into buffers for the window), `FrameRenderer` (GPU and shared-memory versions), `PlayerSupervisor` (in the UI), `PlayerProtocol` (the messages between the two).
- `ui/`: `main.cpp`, and the library `fezbeky_ui` with the QML screens in `ui/qml/` and the classes behind them: `LibraryModel`, `PlayerController`, `VideoItem`, `PosterProvider`, `DuplicateFinder`, `VideoTrash`, `LogFolder`, `CommandLine`, and `QmlTypes.hpp`, which names classes from the other folders for QML. The grid is one flat list of header and tile rows, so any grouping stays virtualized.

## Database: three SQLite files in WAL mode

Each file has exactly one writing process. The worker reports the files it finds, and the UI records them.

**`library.db` (user data, written by the UI)**
- `volume(id, key, label, last_seen)`; `root_folder(id, path, volume_id, rel_path)`
- `video(id, size, hash, added_at)`, unique on `(size, hash)`
- `location(id, video_id, volume_id, rel_path, size, mtime_ns, state, seen_scan)`. Paths are raw bytes, so names that aren't valid UTF-8 work.
- `label(id, kind[tag|category], name, name_folded, description, color, position, pinned)`; `name_folded` makes names match whatever their case.
- `video_label(video_id, label_id, decision)`
- `playback(video_id, position_ms, last_played)`
- `poster_choice` and `smart_collection` exist but aren't used yet, like a label's `description`, `color`, `position` and `pinned`.

**`derived.db` (written by the worker; can always be rebuilt)**
- `stage_run(video_id, stage, state, attempts, crashes, error, source_mtime)`
- `video_properties(video_id, duration_ms, width, height, video_codec, audio_codec, container, bit_rate, title, creation_time)`

**`comparisons.db` (written by the search for duplicates in the UI process; can always be rebuilt)**
- `file_digest(path, size, mtime_ns, digest)`
- `compared(part_id, part_strip, whole_id, whole_strip, revision, percent)`; `revision` is `StripComparer::kRevision`.

**Schema changes:** a `library.db` from a newer version is refused, not altered. `derived.db` is rebuilt instead of migrated, except from version 1, whose table `media_info` is renamed to `video_properties` so that nothing is indexed again. Backup files still call their copy `backup_media_info`. The schema of `library.db` hasn't changed yet; its first migration must back it up before it starts.

## Indexing (per video, per stage)

The stages are `metadata`, then `poster`, then `strip` (decision 18).

- **States:** `pending`, `running`, `done`, `failed`, `skipped`.
- `running → done`: the results are saved.
- `running → failed`: the reason is logged. Decision 17 says when it is tried again.
- `running → pending`, or `skipped` after 3 crashes: the worker crashed or was stopped for hanging. If the app stopped the worker itself, the file isn't blamed.
- `done → pending`: the file changed.
- Files still being written wait until their size and modification time stop changing.

## How each hard constraint is enforced

- **No network:** no `--share=network` in Flatpak, and no network support in FFmpeg. `NetworkGuard` installs a hand-written seccomp filter (no libseccomp) at startup in all three processes. It blocks internet sockets and allows Unix ones; a test checks both.
- **Read-only sources:** our own code opens videos through `SourceFile` (`O_RDONLY`), mpv's file-writing features are disabled, and the Flatpak mounts are read-only. See decision 10, and decisions 20 and 24 for moving files to the Trash.
- **Local files only:** mpv only receives plain local paths, with its config, scripts and ytdl hook off.
- **App folders only:** `AppPaths` is the only source of writable paths. The lint test rejects hardcoded ones.
- **User data safe:** it is in a separate file from everything that can be rebuilt.
- **Licences:** `tools/check_licences.py` checks every vcpkg package against an allowlist, and the built FFmpeg and libmpv for GPL parts. It runs with the tests and before a Flatpak is made. `tools/third_party.py` writes the notices the app shows, including those of the code inside Qt, and the archive of LGPL sources for a release. It finds the sources by the checksums vcpkg recorded.

## Skipped features

Everything Fezbeky doesn't do is here, and only here.

- **Dropped on 2026-12-18:** searching inside videos (speech, subtitles, on-screen text and pictures), recognising people, and the face recognition and other AI models they needed. The full original specification, in the Git history of `ORIGIN.md`, describes them.
- **Planned, not built:**
  - undo, and merging and colouring labels
  - dragging videos onto a label
  - sorting by date or duration, and grouping by drive, date or duration
  - clearing thumbnails and video details from Settings
  - shortcuts the user can change
  - showing why a video couldn't be read
  - a `.deb` package, and automatic builds on GitHub
- **Not decided:**
  - finding real scene changes. The picture strip (decision 18) takes pictures at regular intervals instead. On test clips only 5 of 11 cuts had a keyframe, so keyframes alone can't find them.
  - NVIDIA hardware decoding (NVDEC).
  - publishing on Flathub, whose reviewers may question `--filesystem=host:ro` (decision 10).
