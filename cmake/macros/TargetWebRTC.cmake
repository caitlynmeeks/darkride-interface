#
#  Copyright 2019 High Fidelity, Inc.
#
#  Distributed under the Apache License, Version 2.0.
#  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
#
macro(TARGET_WEBRTC)
    if (ANDROID)
        # I don't yet have working libwebrtc for android
        # include(SelectLibraryConfigurations)
        # set(INSTALL_DIR ${HIFI_ANDROID_PRECOMPILED}/webrtc/webrtc)
        # set(WEBRTC_INCLUDE_DIRS "${INSTALL_DIR}/include/webrtc")
        # set(WEBRTC_LIBRARY_DEBUG ${INSTALL_DIR}/debug/lib/libwebrtc.a)
        # set(WEBRTC_LIBRARY_RELEASE ${INSTALL_DIR}/lib/libwebrtc.a)
        # select_library_configurations(WEBRTC)
    elseif (APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        # Apple chips (audio, 2026-12-10): freedesktop's webrtc-audio-processing 1.1 and its abseil
        # (cmake/ports/webrtc-audio-processing, cmake/ports/abseil), used only by audio-client's private
        # EchoCanceller.cpp. Sets WEBRTC_AUDIO_PROCESSING_FOUND; without the library the app builds without echo
        # cancelling on these Macs, as before.
        set(WEBRTC_AUDIO_PROCESSING_FOUND FALSE)
        find_library(WEBRTC_AUDIO_PROCESSING_LIBRARY webrtc-audio-processing-1 PATHS ${VCPKG_INSTALL_ROOT}/lib NO_DEFAULT_PATH)
        find_package(absl CONFIG QUIET PATHS ${VCPKG_INSTALL_ROOT}/share/absl NO_DEFAULT_PATH)
        find_library(WEBRTC_FOUNDATION_FRAMEWORK Foundation)
        if (WEBRTC_AUDIO_PROCESSING_LIBRARY AND absl_FOUND)
            set(WEBRTC_AUDIO_PROCESSING_FOUND TRUE)
            target_include_directories(${TARGET_NAME} SYSTEM PRIVATE "${VCPKG_INSTALL_ROOT}/include/webrtc-audio-processing-1")
            # the library's webrtc-audio-processing-1.pc (release's proof d2, 12-10): Libs -lwebrtc-audio-processing-1
            # -framework Foundation; Requires absl_base, absl_flags, absl_strings, absl_synchronization (their own
            # dependencies come through absl's CMake config). The absl:: names are imported in this directory only;
            # programs in other directories that link this library still find them through its link list (checked
            # with CMake 4.2.1, 12-10).
            target_link_libraries(${TARGET_NAME} ${WEBRTC_AUDIO_PROCESSING_LIBRARY} ${WEBRTC_FOUNDATION_FRAMEWORK}
                absl::base absl::flags absl::strings absl::synchronization)
        else()
            message(STATUS "webrtc-audio-processing not found in ${VCPKG_INSTALL_ROOT}: no echo cancelling on Apple-chip Macs")
        endif()
    else()
        set(WEBRTC_INCLUDE_DIRS "${VCPKG_INSTALL_ROOT}/include/webrtc")
        target_include_directories(${TARGET_NAME} SYSTEM PUBLIC ${WEBRTC_INCLUDE_DIRS})
        find_library(WEBRTC_LIBRARY_RELEASE webrtc PATHS ${VCPKG_INSTALL_ROOT}/lib NO_DEFAULT_PATH)
        find_library(WEBRTC_LIBRARY_DEBUG webrtc PATHS ${VCPKG_INSTALL_ROOT}/debug/lib NO_DEFAULT_PATH)
        select_library_configurations(WEBRTC)
        target_link_libraries(${TARGET_NAME} ${WEBRTC_LIBRARIES})
    endif()


endmacro()
