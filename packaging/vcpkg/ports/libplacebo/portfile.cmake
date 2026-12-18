vcpkg_from_github(OUT_SOURCE_PATH SOURCE_PATH REPO haasn/libplacebo REF "v${VERSION}" HEAD_REF master
    SHA512 a0c2b20f3656f94226beb12f7555f114974e89e73923f17b76866ab4a1e5bc34af8edf601ba7efc983e67127b79c409143f9d0292f6264ba7a4dd5008a20e0f4)

# Upstream uses git submodules for these. jinja and markupsafe are build-time only.
macro(fezbeky_submodule NAME REPO REF HASH)
    vcpkg_from_github(OUT_SOURCE_PATH SUB REPO ${REPO} REF ${REF} SHA512 ${HASH})
    file(REMOVE_RECURSE "${SOURCE_PATH}/3rdparty/${NAME}")
    file(COPY "${SUB}/" DESTINATION "${SOURCE_PATH}/3rdparty/${NAME}")
endmacro()
fezbeky_submodule(Vulkan-Headers KhronosGroup/Vulkan-Headers 74d8a6cb930c68ef617b202c3ff3c59d919e086b 09ad8f7fbc288957c93cfa1376f7ff3a8cc881995b6d5daf888995cb306023bc0f443a342281d054669ddf29c75f0960129195aee3d58c6e8e317998a970b623)
fezbeky_submodule(fast_float fastfloat/fast_float 97b54ca9e75f5303507699d27c6b4f4efe4641a1 9b9bc2434b2569bb049e209980b7cbedfb00b90b8579859581db9271385f965e6225dc5dc6359665ef95b0463924f8fe0e5c96c68a364e5d696d1687633971cd)
fezbeky_submodule(jinja pallets/jinja 15206881c006c79667fe5154fe80c01c65410679 e1082222a4660e60f05e970e7c5b6f2fab377ba01c273bcb6fe0ead457ea5d4764c1d95fb3264b6bc371e122d574517ac35b6ae3858b50bc4918acd08a3f75de)
fezbeky_submodule(markupsafe pallets/markupsafe 297fc8e356e6836a62087949245d09a28e9f1b13 8e16146b42de9f0939b706c1652d4c5fe8e67e1f7e0c5a0e37d698d9ab10dcadf3e26b12e4be2b37209c33703996351b02c54af7ceb2d9eaf24aede7cecdf648)

vcpkg_configure_meson(SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS -Dauto_features=disabled -Dvulkan=disabled -Dopengl=disabled -Ddemos=false -Dtests=false)
vcpkg_install_meson()
vcpkg_fixup_pkgconfig()
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
