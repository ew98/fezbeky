vcpkg_download_distfile(ARCHIVE URLS "https://gitlab.freedesktop.org/emersion/libdisplay-info/-/archive/${VERSION}/libdisplay-info-${VERSION}.tar.gz"
    FILENAME "libdisplay-info-${VERSION}.tar.gz"
    SHA512 fa023df810d9354135c3a8576233b1a4bab29d943e9ec61ba30cfe512001e4aa56ffc10e1af42ec4d1caa5c10d8e34e3bdbe51d1858d3db580b03a3fa266ee66)
vcpkg_extract_source_archive(SOURCE_PATH ARCHIVE "${ARCHIVE}")
# The build reads the monitor vendor list from Ubuntu's hwdata package (dual licensed; used under the X11 terms).
vcpkg_configure_meson(SOURCE_PATH "${SOURCE_PATH}")
vcpkg_install_meson()
vcpkg_fixup_pkgconfig()
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
