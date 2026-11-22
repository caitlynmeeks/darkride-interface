#
#  TargetMoltenVK.cmake
#  cmake/macros
#
#  Created by release on 2026-11-21.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# The Mac app's one Vulkan driver: MoltenVK, copied into Darkride.app/Contents/Frameworks/libMoltenVK.dylib. The app
# opens that one file by absolute path when Vulkan is chosen (libraries/vk/src/vk/Loader.cpp), with no Vulkan loader
# in between, so no driver file and no layer is ever searched for. Only in a build that can run Vulkan
# (DARKRIDE_VULKAN_BACKEND=ON): a build without it holds no code that opens a Vulkan library and ships no MoltenVK.
# Changed by release on 2026-11-22: a build without it also removes a libMoltenVK.dylib left in the app's Frameworks
# by an earlier build of the same folder with the option on (nothing else removed it, and the package step refuses
# an app without Vulkan that holds one); that one file, in this app's own Frameworks folder only, and its licences
# folder Contents/Resources/licenses/MoltenVK, so the app lists licences only for what it ships.
#
# The file is the Vulkan SDK 1.4.363.1's libMoltenVK.dylib (MoltenVK 1.4.2, built from MoltenVK
# db66022459ffb663aa2b50f6b018bc2e124f5edf), checked by its SHA-256 while configuring. After the app links, the copy
# is thinned to arm64 (the one Mac architecture the client builds for) and checked again, byte for byte, against the
# thinned file's SHA-256; a different file fails the build and is removed. Its licence and the licences of what is
# built into it (SPIRV-Cross, SPIRV-Tools, SPIRV-Headers, Vulkan-Headers, cereal) go into
# Contents/Resources/licenses/MoltenVK (cmake/externals/moltenvk/licenses, README.md there).
#
# Called from fixup_interface (cmake/macros/FixupInterface.cmake) before macdeployqt is added, so the file is in the
# app before anything signs it. After Developer ID signing the bytes change (our signature): the hash pin holds at
# the copy only; the package step checks the file's presence, architecture and version.
#
#   MOLTENVK_DYLIB (cache, FILEPATH)   the SDK's universal libMoltenVK.dylib; default: the SDK's own path in ~/VulkanSDK

# this file's folder, for the files beside it in cmake/externals/moltenvk (a macro's own CMAKE_CURRENT_LIST_DIR is its
# caller's)
set(_MOLTENVK_MACRO_DIR "${CMAKE_CURRENT_LIST_DIR}")

macro(TARGET_MOLTENVK)
    if (APPLE AND DARKRIDE_VULKAN_BACKEND)
        set(MOLTENVK_PINNED_VERSION "1.4.2")
        set(MOLTENVK_UNIVERSAL_SHA256 "13f4411183d002a11c4dd4420163afbf28b604d42c71e0b29e62cf0f2a2c6ba3")
        set(MOLTENVK_ARM64_SHA256 "3d2d0283baad3fa91fddb5c2c5d3c8e61536bd4886d69034f46a6eca3f2806a3")
        set(MOLTENVK_DYLIB "$ENV{HOME}/VulkanSDK/1.4.363.1/macOS/lib/libMoltenVK.dylib" CACHE FILEPATH
            "The Vulkan SDK 1.4.363.1's universal libMoltenVK.dylib, copied into the app (checked by its SHA-256)")

        # the architecture this build makes: the one asked for, or (none asked) the machine's own
        if (CMAKE_OSX_ARCHITECTURES)
            set(_MOLTENVK_BUILD_ARCH "${CMAKE_OSX_ARCHITECTURES}")
        else ()
            set(_MOLTENVK_BUILD_ARCH "${CMAKE_HOST_SYSTEM_PROCESSOR}")
        endif ()
        if (NOT _MOLTENVK_BUILD_ARCH STREQUAL "arm64")
            message(FATAL_ERROR "A Mac build that can run Vulkan is arm64 only (MoltenVK's pin is its arm64 slice); "
                                "this build makes '${_MOLTENVK_BUILD_ARCH}'. Build for arm64, or turn "
                                "DARKRIDE_VULKAN_BACKEND off.")
        endif ()
        if (NOT EXISTS "${MOLTENVK_DYLIB}")
            message(FATAL_ERROR "A Mac build that can run Vulkan needs MoltenVK ${MOLTENVK_PINNED_VERSION} from the "
                                "Vulkan SDK 1.4.363.1, and there is none at ${MOLTENVK_DYLIB}. Install that SDK, or "
                                "point MOLTENVK_DYLIB at its macOS/lib/libMoltenVK.dylib.")
        endif ()
        file(SHA256 "${MOLTENVK_DYLIB}" _MOLTENVK_FOUND_SHA256)
        if (NOT _MOLTENVK_FOUND_SHA256 STREQUAL MOLTENVK_UNIVERSAL_SHA256)
            message(FATAL_ERROR "${MOLTENVK_DYLIB} isn't the pinned MoltenVK ${MOLTENVK_PINNED_VERSION} (the Vulkan "
                                "SDK 1.4.363.1's file): its SHA-256 is ${_MOLTENVK_FOUND_SHA256}, the pin is "
                                "${MOLTENVK_UNIVERSAL_SHA256}. Use that SDK's file; a new MoltenVK is a new pin.")
        endif ()
        find_program(LIPO_COMMAND lipo REQUIRED)

        set(_MOLTENVK_FRAMEWORKS "$<TARGET_FILE_DIR:${TARGET_NAME}>/../Frameworks")
        set(_MOLTENVK_LICENSES "$<TARGET_FILE_DIR:${TARGET_NAME}>/../Resources/licenses/MoltenVK")
        set(_MOLTENVK_LICENSE_FILES
            "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/licenses/README.md"
            "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/licenses/LICENSE-Apache-2.0.txt"
            "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/licenses/LICENSE-SPIRV-Headers.txt"
            "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/licenses/LICENSE-Vulkan-Headers.md"
            "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/licenses/LICENSE-cereal.txt")
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_MOLTENVK_FRAMEWORKS}" "${_MOLTENVK_LICENSES}"
            COMMAND "${LIPO_COMMAND}" "${MOLTENVK_DYLIB}" -thin arm64 -output "${_MOLTENVK_FRAMEWORKS}/libMoltenVK.dylib"
            COMMAND "${CMAKE_COMMAND}" "-DFILE=${_MOLTENVK_FRAMEWORKS}/libMoltenVK.dylib" "-DSHA256=${MOLTENVK_ARM64_SHA256}"
                    -P "${_MOLTENVK_MACRO_DIR}/../externals/moltenvk/CheckFileSha256.cmake"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_MOLTENVK_LICENSE_FILES} "${_MOLTENVK_LICENSES}"
            COMMENT "MoltenVK ${MOLTENVK_PINNED_VERSION} (arm64) into the app's Frameworks, its licences into Resources"
            VERBATIM)
    elseif (APPLE)
        # a build that can't run Vulkan ships no MoltenVK: one left by an earlier build of this folder with the
        # option on goes (this app's own Frameworks folder, that one name), and with it its licences folder (that one
        # fixed folder), before macdeployqt and any signing
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E rm -f "$<TARGET_FILE_DIR:${TARGET_NAME}>/../Frameworks/libMoltenVK.dylib"
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE_DIR:${TARGET_NAME}>/../Resources/licenses/MoltenVK"
            COMMENT "No MoltenVK in an app that can't run Vulkan"
            VERBATIM)
    endif ()
endmacro()
