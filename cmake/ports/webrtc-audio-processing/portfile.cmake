#
#  portfile.cmake (webrtc-audio-processing)
#
#  Created by audio on 2026-12-10.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
#  freedesktop.org's webrtc-audio-processing 1.1, built from source for Apple-chip Macs only (team/audio/ECHO-PLAN.md).
#  1.1 because 1.2 and later need meson 0.63, newer than the pinned vcpkg's. Its abseil comes from our abseil port by
#  pkg-config; the source's own subprojects folder is removed and meson runs with --wrap-mode=nodownload, so nothing is
#  fetched at build time. Static, release only (the triplet's VCPKG_BUILD_TYPE).
#

vcpkg_download_distfile(WAP_ARCHIVE
    URLS https://freedesktop.org/software/pulseaudio/webrtc-audio-processing/webrtc-audio-processing-1.1.tar.gz
    FILENAME webrtc-audio-processing-1.1.tar.gz
    SHA512 03fb08fa6e4c158fd8eb8780e7e63d8d6dc713f9831a2ae9f45d3e68dfb47f7af49f1d5a501f3a2becbf45cd2e6643ef0fa78088172389669b44a50f3f9e7e7e
)

vcpkg_extract_source_archive_ex(
    OUT_SOURCE_PATH SOURCE_PATH
    ARCHIVE ${WAP_ARCHIVE}
)

# no fallback to a downloaded abseil: our port's, or the build stops
file(REMOVE_RECURSE ${SOURCE_PATH}/subprojects)

# Reproducible builds, no build-Mac paths in the app: __FILE__
# in the library's checks (RTC_CHECK) starts at webrtc-audio-processing/ instead of this port's build tree, and in
# abseil's headers (included from the installed tree) at vcpkg-installed/. Only __FILE__ changes: the compiled code is
# the same. vcpkg's meson helper takes these through the toolchain's detected flags.
string(APPEND VCPKG_C_FLAGS " -fmacro-prefix-map=${CURRENT_BUILDTREES_DIR}=webrtc-audio-processing")
string(APPEND VCPKG_CXX_FLAGS " -fmacro-prefix-map=${CURRENT_BUILDTREES_DIR}=webrtc-audio-processing")
string(APPEND VCPKG_C_FLAGS " -fmacro-prefix-map=${CURRENT_INSTALLED_DIR}=vcpkg-installed")
string(APPEND VCPKG_CXX_FLAGS " -fmacro-prefix-map=${CURRENT_INSTALLED_DIR}=vcpkg-installed")

vcpkg_configure_meson(
    SOURCE_PATH ${SOURCE_PATH}
    OPTIONS
        --wrap-mode=nodownload
        -Dneon=auto
)

vcpkg_install_meson()
vcpkg_fixup_pkgconfig(SKIP_CHECK)

file(REMOVE_RECURSE ${CURRENT_PACKAGES_DIR}/debug/include ${CURRENT_PACKAGES_DIR}/debug/share)
file(INSTALL ${SOURCE_PATH}/COPYING DESTINATION ${CURRENT_PACKAGES_DIR}/share/${PORT} RENAME copyright)
