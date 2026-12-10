#
#  portfile.cmake (abseil)
#
#  Created by audio on 2026-12-10.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
#  Abseil 20230125.1, the version webrtc-audio-processing 1.1 names in its own wrap file (its sha256 there,
#  81311c17599b3712069ded20cca09a62ab0bf2a89dfa16993786c8782b7ed145, matches this archive). Built only for Apple-chip
#  Macs, as the echo canceller's dependency (team/audio/ECHO-PLAN.md). Static, C++17, nothing fetched at build time.
#

vcpkg_download_distfile(ABSEIL_ARCHIVE
    URLS https://github.com/abseil/abseil-cpp/archive/20230125.1.tar.gz
    FILENAME abseil-cpp-20230125.1.tar.gz
    SHA512 160764e2d10f1a5970b6ea7323868d231070c57b48fcc92e3614bca9d0e9ee0a571b66dfdc560934883de542f32dfbb1ba7b03c11bda8f03e63a5f31e273be6a
)

vcpkg_extract_source_archive_ex(
    OUT_SOURCE_PATH SOURCE_PATH
    ARCHIVE ${ABSEIL_ARCHIVE}
)

# This release's Apple branch adds -Xarch_x86_64 -msse4.1 to its random-number code even for an arm64-only build,
# and Xcode 26's clang rejects that (release's proof d1, 12-10). Later abseil releases fixed it; this port is
# Apple-chip only, so only the arm64 flags are kept.
vcpkg_replace_string("${SOURCE_PATH}/absl/copts/AbseilConfigureCopts.cmake"
    [[foreach(_arch IN ITEMS "x86_64" "arm64")]]
    [[foreach(_arch IN ITEMS "arm64")]]
)

# Reproducible builds, no build-Mac paths in the app: __FILE__
# in abseil's raw logging and checks starts at abseil/ instead of this port's build tree. Only __FILE__ changes: the
# compiled code is the same.
string(APPEND VCPKG_C_FLAGS " -fmacro-prefix-map=${CURRENT_BUILDTREES_DIR}=abseil")
string(APPEND VCPKG_CXX_FLAGS " -fmacro-prefix-map=${CURRENT_BUILDTREES_DIR}=abseil")

vcpkg_configure_cmake(
    SOURCE_PATH ${SOURCE_PATH}
    PREFER_NINJA
    OPTIONS
        -DCMAKE_CXX_STANDARD=17
        -DABSL_PROPAGATE_CXX_STD=ON
        -DABSL_ENABLE_INSTALL=ON
        -DBUILD_TESTING=OFF
        -DABSL_BUILD_TESTING=OFF
)

vcpkg_install_cmake()
vcpkg_fixup_cmake_targets(CONFIG_PATH lib/cmake/absl TARGET_PATH share/absl)
vcpkg_fixup_pkgconfig(SKIP_CHECK)

file(REMOVE_RECURSE ${CURRENT_PACKAGES_DIR}/debug/include ${CURRENT_PACKAGES_DIR}/debug/share)
file(INSTALL ${SOURCE_PATH}/LICENSE DESTINATION ${CURRENT_PACKAGES_DIR}/share/${PORT} RENAME copyright)
