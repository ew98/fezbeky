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
    core/AppPaths.cpp core/AppPaths.h
    core/AppLog.cpp core/AppLog.h
    core/CrashHandler.cpp core/CrashHandler.h
    core/SessionMark.h
    core/AppLock.cpp core/AppLock.h
    core/LowPriority.h
    core/NaturalOrder.cpp core/NaturalOrder.h
    core/NetworkGuard.cpp core/NetworkGuard.h
    core/PictureStrip.cpp core/PictureStrip.h
    core/QuitSignals.cpp core/QuitSignals.h
    ipc/MessageChannel.cpp ipc/MessageChannel.h ipc/UniqueFd.h)
target_include_directories(fezbeky_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(fezbeky_core PUBLIC Qt6::Core)

# User data, derived data and the read-only view of video folders.
add_library(fezbeky_library STATIC
    db/Database.cpp db/Database.h
    db/LibraryStore.cpp db/LibraryStore.h
    db/DerivedStore.cpp db/DerivedStore.h
    db/ComparisonStore.cpp db/ComparisonStore.h
    db/UserDataBackup.cpp db/UserDataBackup.h
    library/SourceFile.cpp library/SourceFile.h
    library/DuplicateChecker.cpp library/DuplicateChecker.h
    library/FileIdentifier.cpp library/FileIdentifier.h
    library/FolderScanner.cpp library/FolderScanner.h
    library/VolumeResolver.cpp library/VolumeResolver.h
    library/DriveMonitor.cpp library/DriveMonitor.h
    media/MediaProbe.h)
target_link_libraries(fezbeky_library PUBLIC fezbeky_core Qt6::DBus unofficial::sqlite3::sqlite3)

# Code that decodes untrusted video files. Only the worker links it.
add_library(fezbeky_media STATIC media/MediaProbe.cpp media/MediaProbe.h
    media/FfmpegLog.cpp media/FfmpegLog.h)
target_link_libraries(fezbeky_media PUBLIC fezbeky_library PkgConfig::FFMPEG WebP::webp)

add_library(fezbeky_worker_tasks STATIC
    worker/ScanTask.cpp worker/ScanTask.h
    worker/IndexTask.cpp worker/IndexTask.h
    worker/LookTask.cpp worker/LookTask.h
    worker/WorkerHost.cpp worker/WorkerHost.h)
target_link_libraries(fezbeky_worker_tasks PUBLIC fezbeky_media efsw::efsw)

add_executable(fezbeky-worker worker/main.cpp)
target_link_libraries(fezbeky-worker PRIVATE fezbeky_worker_tasks)
set_target_properties(fezbeky-worker PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")

add_library(fezbeky_worker_client STATIC index/WorkerSupervisor.cpp index/WorkerSupervisor.h
    index/WorkerProtocol.h ui/LibraryWriter.cpp ui/LibraryWriter.h)
target_link_libraries(fezbeky_worker_client PUBLIC fezbeky_library)

# The UI's side of the player. It must not link libmpv.
add_library(fezbeky_player_client STATIC
    player/PlayerSupervisor.cpp player/PlayerSupervisor.h player/VideoBuffer.h)
target_link_libraries(fezbeky_player_client PUBLIC fezbeky_core)

add_executable(fezbeky-player
    player/main.cpp player/PlayerHost.cpp player/PlayerHost.h player/PlaybackStats.h player/DrawingPace.h
    player/FrameRenderer.h player/GpuFrameRenderer.cpp player/SharedFrameRenderer.cpp)
target_link_libraries(fezbeky-player PRIVATE fezbeky_core PkgConfig::MPV PkgConfig::EGL PkgConfig::GLES PkgConfig::GBM)

set_target_properties(fezbeky-player PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")

qt_add_executable(fezbeky ui/main.cpp)
set_target_properties(fezbeky PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/${CMAKE_INSTALL_BINDIR}")
add_dependencies(fezbeky fezbeky-player)
set_source_files_properties(ui/qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(fezbeky URI Fezbeky VERSION 1.0 RESOURCE_PREFIX /qt/qml
    QML_FILES ui/qml/Main.qml ui/qml/Theme.qml ui/qml/LibraryView.qml ui/qml/Tile.qml
        ui/qml/Sidebar.qml ui/qml/LabelEditor.qml ui/qml/SettingsView.qml ui/qml/PlayerView.qml
        ui/qml/FolderPicker.qml ui/qml/DuplicatesView.qml ui/qml/WheelScroll.qml ui/qml/PathField.qml
    RESOURCES ui/qml/icons/settings.svg ui/qml/icons/back.svg ui/qml/icons/play.svg
        ui/qml/icons/playw.svg ui/qml/icons/replay.svg ui/qml/icons/pause.svg ui/qml/icons/volume.svg ui/qml/icons/muted.svg
        ui/qml/icons/fullscreen.svg ui/qml/icons/help.svg ui/qml/icons/eye.svg ui/qml/icons/eyeoff.svg
        ui/qml/icons/strip.svg ui/qml/icons/category.svg ui/qml/icons/tag.svg
    SOURCES ui/PlayerController.cpp ui/PlayerController.h ui/VideoItem.cpp ui/VideoItem.h
        ui/AppSettings.cpp ui/AppSettings.h ui/LibraryService.cpp ui/LibraryService.h
        ui/LibraryModel.cpp ui/LibraryModel.h ui/PosterProvider.cpp ui/PosterProvider.h
        ui/StripComparer.cpp ui/StripComparer.h
        ui/WindowEdges.cpp ui/WindowEdges.h ui/CursorTheme.cpp ui/CursorTheme.h
        ui/DuplicateFinder.cpp ui/DuplicateFinder.h ui/FileTrash.cpp ui/FileTrash.h ui/VideoTrash.cpp ui/VideoTrash.h
        ui/CommandLine.cpp ui/CommandLine.h ui/LogFolder.cpp ui/LogFolder.h
        ui/LicenceNotices.cpp ui/LicenceNotices.h ui/PathCompleter.cpp ui/PathCompleter.h)
target_include_directories(fezbeky PRIVATE ui)
add_custom_target(fezbeky_build_info BYPRODUCTS "${PROJECT_BINARY_DIR}/generated/ui/BuildInfo.h"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/ui/BuildInfo.h.in"
            "-DOUTPUT=${PROJECT_BINARY_DIR}/generated/ui/BuildInfo.h"
            -P "${PROJECT_SOURCE_DIR}/cmake/BuildInfo.cmake" VERBATIM)
add_dependencies(fezbeky fezbeky_build_info)
file(RELATIVE_PATH PLAYER_PATH "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_LIBEXECDIR}/${PROJECT_NAME}/fezbeky-player")
file(RELATIVE_PATH WORKER_PATH "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_LIBEXECDIR}/${PROJECT_NAME}/fezbeky-worker")
target_compile_definitions(fezbeky PRIVATE PLAYER_PATH="${PLAYER_PATH}" WORKER_PATH="${WORKER_PATH}")
add_dependencies(fezbeky fezbeky-worker)
target_link_libraries(fezbeky PRIVATE fezbeky_player_client fezbeky_worker_client
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 PkgConfig::EGL PkgConfig::GLES WebP::webp)

install(TARGETS fezbeky RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(TARGETS fezbeky-worker RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
install(TARGETS fezbeky-player RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
