# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.28)

# The name and app ID are defined here only. Everything else is generated from them.
set(FEZBEKY_DISPLAY_NAME "Fezbeky")
set(FEZBEKY_APP_ID "io.github.ew98.Fezbeky")
set(FEZBEKY_COPYRIGHT "Copyright (c) 2026 Ed Waldner")
set(FEZBEKY_URL "https://github.com/ew98/fezbeky")

# The version is in the VERSION file only.
file(STRINGS VERSION FEZBEKY_VERSION LIMIT_COUNT 1)
if(NOT FEZBEKY_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "The VERSION file must hold a version such as 1.2.3, not \"${FEZBEKY_VERSION}\"")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)

include(cmake/BuildPhases.cmake)
fezbeky_begin_phase("Libraries and compiler check") # project() has vcpkg build what is missing
project(fezbeky VERSION ${FEZBEKY_VERSION} LANGUAGES C CXX)
fezbeky_begin_phase("Configure")
cmake_language(DEFER CALL fezbeky_begin_phase "Generate the build files")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
add_compile_options(-Wall -Wextra -Wpedantic)

include(GNUInstallDirs)
include(CTest)
set(CMAKE_INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 DBus Network Test)
qt_standard_project_setup(REQUIRES 6.10)

string(TIMESTAMP FEZBEKY_BUILD_DATE "%Y-%m-%d")
configure_file(src/core/AppInfo.hpp.in generated/core/AppInfo.hpp @ONLY)
configure_file(packaging/linux/app.desktop.in "${FEZBEKY_APP_ID}.desktop" @ONLY)
configure_file(packaging/linux/app.metainfo.xml.in "${FEZBEKY_APP_ID}.metainfo.xml" @ONLY)
configure_file(packaging/flatpak/manifest.yml.in "${FEZBEKY_APP_ID}.yml" @ONLY)

add_subdirectory(src)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

install(FILES "${CMAKE_BINARY_DIR}/${FEZBEKY_APP_ID}.desktop" DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${CMAKE_BINARY_DIR}/${FEZBEKY_APP_ID}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES packaging/linux/app.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME "${FEZBEKY_APP_ID}.svg")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}")
