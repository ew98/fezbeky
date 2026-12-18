vcpkg_from_github(OUT_SOURCE_PATH SOURCE_PATH REPO mpv-player/mpv REF "v${VERSION}" HEAD_REF master
    SHA512 2ab6c7aae6e5e6352b67f7fda2cd62abe2ff29b08a4c6840dce5e3566db753cc8e90d5a17810ab7b57f685f4d476ca6820bf53cb387dd182bdb3fa41ed9c551e)

# gpl=false is a licence requirement. Scripting and network backends are left out on purpose.
vcpkg_configure_meson(SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -Dauto_features=disabled
        -Dgpl=false
        -Dlibmpv=true
        -Dcplayer=false
        -Dbuild-date=false
        -Dlua=disabled
        -Dlibcurl=disabled
        -Dgl=enabled
        -Dplain-gl=enabled
        -Degl=enabled
        -Dgbm=enabled
        -Ddrm=enabled
        -Degl-drm=enabled
        -Dvaapi=enabled
        -Dvaapi-drm=enabled
        -Dalsa=enabled
        -Dpulse=enabled
        -Dpipewire=enabled
        -Dvector=enabled
        -Dzlib=enabled
        -Diconv=enabled)
vcpkg_install_meson()
vcpkg_fixup_pkgconfig()
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/etc" "${CURRENT_PACKAGES_DIR}/debug/etc")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/Copyright" "${SOURCE_PATH}/LICENSE.LGPL")
