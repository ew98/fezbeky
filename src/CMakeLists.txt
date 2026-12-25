# SPDX-License-Identifier: MIT
find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET GLOBAL egl)
pkg_check_modules(GLES REQUIRED IMPORTED_TARGET GLOBAL glesv2)
pkg_check_modules(GBM REQUIRED IMPORTED_TARGET gbm)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(WebP CONFIG REQUIRED)
find_package(efsw CONFIG REQUIRED)

add_library(fezbeky_core STATIC
    core/AppPaths.cpp core/AppPaths.hpp
    core/AppSettings.cpp core/AppSettings.hpp
    core/AppLog.cpp core/AppLog.hpp
    core/CrashHandler.cpp core/CrashHandler.hpp
    core/ScanEntry.hpp
    core/SessionMark.hpp
    core/AppLock.cpp core/AppLock.hpp
    core/LabelKind.hpp
    core/LocationState.hpp
    core/LowPriority.hpp
    core/NaturalOrder.cpp core/NaturalOrder.hpp
    core/NetworkGuard.cpp core/NetworkGuard.hpp
    core/PictureStrip.cpp core/PictureStrip.hpp
    core/QuitSignals.cpp core/QuitSignals.hpp
    core/UniqueFd.hpp
    core/VideoProperties.hpp
    ipc/MessageChannel.cpp ipc/MessageChannel.hpp ipc/MessageFormat.hpp)
target_include_directories(fezbeky_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(fezbeky_core PUBLIC Qt6::Core)
# For ui/QmlTypes.hpp: tells QML what the classes named there look like.
qt_extract_metatypes(fezbeky_core)

# User data, derived data and the read-only view of video folders.
add_library(fezbeky_library STATIC
    db/Database.cpp db/Database.hpp
    db/LibraryStore.cpp db/LibraryStore.hpp
    db/DerivedStore.cpp db/DerivedStore.hpp
    db/ComparisonStore.cpp db/ComparisonStore.hpp
    db/UserDataBackup.cpp db/UserDataBackup.hpp
    library/SourceFile.cpp library/SourceFile.hpp library/FolderPath.cpp library/FolderPath.hpp
    library/DuplicateChecker.cpp library/DuplicateChecker.hpp
    library/FileIdentifier.cpp library/FileIdentifier.hpp
    library/FolderScanner.cpp library/FolderScanner.hpp
    library/VolumeResolver.cpp library/VolumeResolver.hpp
    library/DriveMonitor.cpp library/DriveMonitor.hpp)
target_link_libraries(fezbeky_library PUBLIC fezbeky_core Qt6::DBus unofficial::sqlite3::sqlite3)

# What the app and the worker process say to each other.
add_library(fezbeky_worker_protocol STATIC index/WorkerProtocol.cpp index/WorkerProtocol.hpp)
target_link_libraries(fezbeky_worker_protocol PUBLIC fezbeky_core)

# Code that decodes untrusted video files. Only the worker links it.
add_library(fezbeky_decoder STATIC decoder/VideoReader.cpp decoder/VideoReader.hpp
    decoder/FfmpegLog.cpp decoder/FfmpegLog.hpp)
target_link_libraries(fezbeky_decoder PUBLIC fezbeky_library PkgConfig::FFMPEG WebP::webp)

add_library(fezbeky_worker_tasks STATIC
    worker/PauseGate.hpp
    worker/ScanTask.cpp worker/ScanTask.hpp
    worker/IndexTask.cpp worker/IndexTask.hpp
    worker/LookTask.cpp worker/LookTask.hpp
    worker/WorkerHost.cpp worker/WorkerHost.hpp)
target_link_libraries(fezbeky_worker_tasks PUBLIC fezbeky_decoder fezbeky_worker_protocol efsw::efsw)

add_executable(fezbeky-worker worker/main.cpp)
target_link_libraries(fezbeky-worker PRIVATE fezbeky_worker_tasks)
set_target_properties(fezbeky-worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")

add_library(fezbeky_worker_client STATIC index/WorkerSupervisor.cpp index/WorkerSupervisor.hpp)
target_link_libraries(fezbeky_worker_client PUBLIC fezbeky_library fezbeky_worker_protocol)

# The app's record of the videos and their tags, kept in step with the video folders.
add_library(fezbeky_catalog STATIC
    catalog/LibraryService.cpp catalog/LibraryService.hpp
    catalog/LibraryBackup.cpp catalog/LibraryBackup.hpp
    catalog/LibraryWriter.cpp catalog/LibraryWriter.hpp
    catalog/LibrarySnapshot.hpp
    catalog/UnreadableFiles.cpp catalog/UnreadableFiles.hpp)
target_link_libraries(fezbeky_catalog PUBLIC fezbeky_worker_client)
qt_extract_metatypes(fezbeky_catalog)

# Finds copies and other versions of videos.
add_library(fezbeky_duplicates STATIC
    duplicates/DuplicateGrouping.cpp duplicates/DuplicateGrouping.hpp
    duplicates/DuplicateSearch.cpp duplicates/DuplicateSearch.hpp
    duplicates/StripComparer.cpp duplicates/StripComparer.hpp)
target_link_libraries(fezbeky_duplicates PUBLIC fezbeky_catalog WebP::webp)

# Has the desktop's file manager move files to the Trash.
add_library(fezbeky_trash STATIC
    trash/FileTrash.cpp trash/FileTrash.hpp
    trash/TrashMover.cpp trash/TrashMover.hpp)
target_link_libraries(fezbeky_trash PUBLIC fezbeky_library)

# What the window and the player process say to each other.
add_library(fezbeky_player_protocol STATIC
    player/PlayerProtocol.cpp player/PlayerProtocol.hpp player/BufferLayout.hpp)
target_link_libraries(fezbeky_player_protocol PUBLIC fezbeky_core)

# The UI's side of the player. It must not link libmpv.
add_library(fezbeky_player_client STATIC
    player/StartPace.hpp player/PlayerSupervisor.cpp player/PlayerSupervisor.hpp player/VideoBuffer.hpp)
target_link_libraries(fezbeky_player_client PUBLIC fezbeky_core fezbeky_player_protocol)

add_executable(fezbeky-player
    player/main.cpp player/PlayerHost.cpp player/PlayerHost.hpp player/MpvProperty.hpp
    player/VideoOutput.cpp player/VideoOutput.hpp player/PlaybackStats.hpp player/DrawingPace.hpp
    player/FrameRenderer.hpp player/GpuFrameRenderer.cpp player/SharedFrameRenderer.cpp)
target_link_libraries(fezbeky-player PRIVATE fezbeky_core fezbeky_player_protocol PkgConfig::MPV PkgConfig::EGL PkgConfig::GLES PkgConfig::GBM)

set_target_properties(fezbeky-player PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")

# The screens and the classes behind them. A QML module, not just a library: otherwise it builds, but
# QML doesn't find the classes at run time. Whoever uses the screens also links fezbeky_uiplugin.
qt_add_library(fezbeky_ui STATIC)
set_source_files_properties(ui/qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(fezbeky_ui URI Fezbeky VERSION 1.0 RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/Fezbeky"
    QML_FILES ui/qml/Main.qml ui/qml/Theme.qml ui/qml/LibraryView.qml ui/qml/Tile.qml
        ui/qml/Sidebar.qml ui/qml/LabelEditor.qml ui/qml/SettingsView.qml ui/qml/PlayerView.qml
        ui/qml/FolderPicker.qml ui/qml/DuplicatesView.qml ui/qml/WheelScroll.qml ui/qml/PathField.qml
        ui/qml/LabelChip.qml ui/qml/TrashBar.qml ui/qml/LibraryToolBar.qml
        ui/qml/VideoGrid.qml ui/qml/AccentSlider.qml
        ui/qml/SettingsHeading.qml ui/qml/SettingsText.qml ui/qml/LicencesDialog.qml
        ui/qml/BackupSettings.qml ui/qml/FolderSettings.qml
        ui/qml/PageToolBar.qml ui/qml/ConfirmTrashDialog.qml
        ui/qml/DuplicateGroupCard.qml ui/qml/DuplicateFileRow.qml
        ui/qml/ShortcutHelp.qml ui/qml/PlayerMessage.qml
        ui/qml/PlayerControls.qml ui/qml/PictureStripView.qml ui/qml/AlreadyOpen.qml
    RESOURCES ui/qml/icons/settings.svg ui/qml/icons/back.svg ui/qml/icons/play.svg
        ui/qml/icons/playw.svg ui/qml/icons/replay.svg ui/qml/icons/pause.svg ui/qml/icons/volume.svg ui/qml/icons/muted.svg
        ui/qml/icons/fullscreen.svg ui/qml/icons/help.svg ui/qml/icons/eye.svg ui/qml/icons/eyeoff.svg
        ui/qml/icons/strip.svg ui/qml/icons/category.svg ui/qml/icons/tag.svg
    SOURCES ui/PlayerController.cpp ui/PlayerController.hpp ui/ShownPace.hpp ui/VideoItem.cpp ui/VideoItem.hpp
        ui/QmlTypes.hpp ui/LabelKindForQml.hpp
        ui/LibraryModel.cpp ui/LibraryModel.hpp ui/PosterProvider.cpp ui/PosterProvider.hpp
        ui/WindowEdges.cpp ui/WindowEdges.hpp ui/CursorTheme.cpp ui/CursorTheme.hpp
        ui/DuplicateFinder.cpp ui/DuplicateFinder.hpp ui/VideoTrash.cpp ui/VideoTrash.hpp
        ui/CommandLine.cpp ui/CommandLine.hpp ui/LogFolder.cpp ui/LogFolder.hpp
        ui/LicenceNotices.cpp ui/LicenceNotices.hpp ui/PathCompleter.cpp ui/PathCompleter.hpp
        ui/NaturalFolderOrder.cpp ui/NaturalFolderOrder.hpp)
target_include_directories(fezbeky_ui PUBLIC ui)
target_link_libraries(fezbeky_ui PUBLIC fezbeky_player_client fezbeky_catalog fezbeky_duplicates fezbeky_trash
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 PkgConfig::EGL PkgConfig::GLES WebP::webp)

qt_add_executable(fezbeky ui/main.cpp ui/App.cpp ui/App.hpp
    ui/GuiProgram.cpp ui/GuiProgram.hpp ui/ScreenPicture.cpp ui/ScreenPicture.hpp)
set_target_properties(fezbeky PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_BINDIR}")
add_dependencies(fezbeky fezbeky-player)
add_custom_target(fezbeky_build_info BYPRODUCTS "${PROJECT_BINARY_DIR}/generated/ui/BuildInfo.hpp"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/ui/BuildInfo.hpp.in"
            "-DOUTPUT=${PROJECT_BINARY_DIR}/generated/ui/BuildInfo.hpp"
            -P "${PROJECT_SOURCE_DIR}/cmake/BuildInfo.cmake" VERBATIM)
add_dependencies(fezbeky fezbeky_build_info)
file(RELATIVE_PATH PLAYER_PATH "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_LIBEXECDIR}/${PROJECT_NAME}/fezbeky-player")
file(RELATIVE_PATH WORKER_PATH "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_LIBEXECDIR}/${PROJECT_NAME}/fezbeky-worker")
target_compile_definitions(fezbeky PRIVATE PLAYER_PATH="${PLAYER_PATH}" WORKER_PATH="${WORKER_PATH}")
add_dependencies(fezbeky fezbeky-worker)
target_link_libraries(fezbeky PRIVATE fezbeky_ui fezbeky_uiplugin)

install(TARGETS fezbeky RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(TARGETS fezbeky-worker RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
install(TARGETS fezbeky-player RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
