# SPDX-License-Identifier: MIT
function(fezbeky_test NAME)
    add_executable(${NAME} ${NAME}.cpp)
    target_link_libraries(${NAME} PRIVATE fezbeky_core Qt6::Test Qt6::Network ${ARGN})
    add_test(NAME ${NAME} COMMAND ${NAME})
    set_tests_properties(${NAME} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

find_package(WebP CONFIG REQUIRED)

fezbeky_test(TestNetworkGuard)
fezbeky_test(TestAppPaths)
fezbeky_test(TestMessageChannel)
fezbeky_test(TestQuitSignals)
fezbeky_test(TestAppLog)
fezbeky_test(TestPlaybackStats)
fezbeky_test(TestPlayerProcess fezbeky_player_client)
target_compile_definitions(TestPlayerProcess PRIVATE PLAYER_PROGRAM="$<TARGET_FILE:fezbeky-player>")
add_dependencies(TestPlayerProcess fezbeky-player)

add_test(NAME LicenceCheck COMMAND python3 "${PROJECT_SOURCE_DIR}/tools/check_licences.py"
         "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
# Also what the app shows under Settings > About > Licences in a build that isn't packaged.
add_test(NAME ThirdPartyNotices COMMAND python3 "${PROJECT_SOURCE_DIR}/tools/third_party.py" notices
         "${PROJECT_BINARY_DIR}/share/licenses/fezbeky/THIRD-PARTY-NOTICES.txt")
add_test(NAME SourceLint COMMAND python3 "${PROJECT_SOURCE_DIR}/tools/lint_sources.py")

fezbeky_test(TestLibraryStore fezbeky_library)
fezbeky_test(TestFolderScanner fezbeky_library)
fezbeky_test(TestVolumeResolver fezbeky_library)
fezbeky_test(TestLibraryWriter fezbeky_worker_client)
fezbeky_test(TestWorker fezbeky_worker_client)
target_compile_definitions(TestWorker PRIVATE WORKER_PROGRAM="$<TARGET_FILE:fezbeky-worker>")
add_dependencies(TestWorker fezbeky-worker)
fezbeky_test(TestLibraryModel fezbeky_worker_client Qt6::Qml)
target_sources(TestLibraryModel PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/LibraryModel.cpp")
fezbeky_test(TestPlayerController fezbeky_player_client Qt6::Qml)
target_sources(TestPlayerController PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/PlayerController.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp")
target_compile_definitions(TestPlayerController PRIVATE PLAYER_PROGRAM="$<TARGET_FILE:fezbeky-player>")
add_dependencies(TestPlayerController fezbeky-player)
fezbeky_test(TestLibraryService fezbeky_worker_client Qt6::Quick Qt6::QuickControls2 WebP::webp)
target_sources(TestLibraryService PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/LibraryService.cpp" "${PROJECT_SOURCE_DIR}/src/ui/LibraryModel.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp" "${PROJECT_SOURCE_DIR}/src/ui/PosterProvider.cpp")
target_compile_definitions(TestLibraryService PRIVATE WORKER_PROGRAM="$<TARGET_FILE:fezbeky-worker>"
                           QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml")
add_dependencies(TestLibraryService fezbeky-worker)
fezbeky_test(TestBackup fezbeky_library)
target_compile_definitions(TestBackup PRIVATE FEZBEKY_PROGRAM="$<TARGET_FILE:fezbeky>")
add_dependencies(TestBackup fezbeky)
fezbeky_test(TestLibraryView fezbeky_worker_client Qt6::Quick Qt6::QuickControls2 WebP::webp)
target_sources(TestLibraryView PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/LibraryModel.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/LibraryService.cpp" "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/PosterProvider.cpp")
target_compile_definitions(TestLibraryView PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml")
fezbeky_test(TestVideoTrash fezbeky_worker_client Qt6::Quick Qt6::QuickControls2 WebP::webp)
target_sources(TestVideoTrash PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/VideoTrash.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/FileTrash.cpp" "${PROJECT_SOURCE_DIR}/src/ui/LibraryModel.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/LibraryService.cpp" "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp")
target_compile_definitions(TestVideoTrash PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml"
                           WORKER_PROGRAM="$<TARGET_FILE:fezbeky-worker>")
add_dependencies(TestVideoTrash fezbeky-worker)
fezbeky_test(TestDuplicates fezbeky_worker_client Qt6::Quick Qt6::QuickControls2 WebP::webp)
target_sources(TestDuplicates PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/DuplicateFinder.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/FileTrash.cpp" "${PROJECT_SOURCE_DIR}/src/ui/StripComparer.cpp" "${PROJECT_SOURCE_DIR}/src/ui/LibraryService.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp")
target_compile_definitions(TestDuplicates PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml"
                           WORKER_PROGRAM="$<TARGET_FILE:fezbeky-worker>")
add_dependencies(TestDuplicates fezbeky-worker)
fezbeky_test(TestFolderPicker fezbeky_library Qt6::Quick Qt6::QuickControls2)
target_sources(TestFolderPicker PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/PathCompleter.cpp")
fezbeky_test(TestPathCompleter fezbeky_library Qt6::Qml)
target_sources(TestPathCompleter PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/PathCompleter.cpp")
target_compile_definitions(TestFolderPicker PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml")
fezbeky_test(TestSettingsView fezbeky_worker_client Qt6::Quick Qt6::QuickControls2)
target_sources(TestSettingsView PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/LibraryService.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp" "${PROJECT_SOURCE_DIR}/src/ui/LogFolder.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/LicenceNotices.cpp" "${PROJECT_SOURCE_DIR}/src/ui/PathCompleter.cpp")
target_compile_definitions(TestSettingsView PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml")
fezbeky_test(TestPlayerView fezbeky_player_client Qt6::Quick Qt6::QuickControls2 PkgConfig::EGL PkgConfig::GLES
             WebP::webp)
target_sources(TestPlayerView PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/PlayerController.cpp"
               "${PROJECT_SOURCE_DIR}/src/ui/VideoItem.cpp" "${PROJECT_SOURCE_DIR}/src/ui/PosterProvider.cpp" "${PROJECT_SOURCE_DIR}/src/ui/AppSettings.cpp")
target_compile_definitions(TestPlayerView PRIVATE QML_FOLDER="${PROJECT_SOURCE_DIR}/src/ui/qml"
                           PLAYER_PROGRAM="$<TARGET_FILE:fezbeky-player>")
add_dependencies(TestPlayerView fezbeky-player)
fezbeky_test(TestStripComparer fezbeky_decoder WebP::webp)
target_sources(TestStripComparer PRIVATE "${PROJECT_SOURCE_DIR}/src/ui/StripComparer.cpp")
fezbeky_test(TestVideoReader fezbeky_decoder)
# Qt's crash reporter can hang on a damaged heap, so a crash would only show as a timeout.
set_tests_properties(TestVideoReader PROPERTIES TIMEOUT 180)
# glibc's heap checker, where it is available, catches writes past the end of a buffer.
find_library(MALLOC_DEBUG NAMES libc_malloc_debug.so.0)
if(MALLOC_DEBUG)
    set_tests_properties(TestVideoReader PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;LD_PRELOAD=${MALLOC_DEBUG};GLIBC_TUNABLES=glibc.malloc.check=3;QTEST_DISABLE_STACK_DUMP=1")
endif()
# The app reports the version in the VERSION file, with the commit it was built from if there is one.
add_test(NAME Version COMMAND fezbeky --version)
string(REPLACE "." "\\." VERSION_PATTERN "${PROJECT_VERSION}")
set_tests_properties(Version PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    PASS_REGULAR_EXPRESSION "fezbeky ${VERSION_PATTERN}( \\([0-9a-f]+(, modified)?\\))?\n")
