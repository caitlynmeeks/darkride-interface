set(TARGET_NAME audio-client)
if (ANDROID)
  set(PLATFORM_QT_COMPONENTS AndroidExtras)
endif ()
setup_hifi_library(Network Multimedia ${PLATFORM_QT_COMPONENTS})
link_hifi_libraries(audio plugins)
include_hifi_library_headers(shared)
include_hifi_library_headers(networking)

if (ANDROID)
else ()
  # The prebuilt WebRTC audio-processing library only exists for x86_64 (see shared/WebRTC.h).
  if (NOT CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    target_webrtc()
  elseif (APPLE)
    # Apple chips: the newer library, kept private to AudioClient.cpp and EchoCanceller.cpp (shared/WebRTC.h and
    # AudioClient.h stay as they are; physics' frozen answer 22:08 12-10, team/audio/ECHO-PLAN.md)
    target_webrtc()
    if (WEBRTC_AUDIO_PROCESSING_FOUND)
      set_property(SOURCE src/AudioClient.cpp APPEND PROPERTY COMPILE_DEFINITIONS DARKRIDE_ECHO_CANCELLER=1)
      # the library's .pc Cflags (WEBRTC_LIBRARY_IMPL, WEBRTC_POSIX); none of the headers EchoCanceller.cpp reaches
      # reads WEBRTC_MAC
      set_property(SOURCE src/EchoCanceller.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        DARKRIDE_ECHO_CANCELLER=1 WEBRTC_LIBRARY_IMPL WEBRTC_POSIX)
    endif ()
  endif ()
endif ()

# append audio includes to our list of includes to bubble
target_include_directories(${TARGET_NAME} PUBLIC "${HIFI_LIBRARY_DIR}/audio/src")

# have CMake grab externals for us
if (APPLE)
  find_library(CoreAudio CoreAudio)
  find_library(CoreFoundation CoreFoundation)
  target_link_libraries(${TARGET_NAME} ${CoreAudio} ${CoreFoundation})
endif ()

if (WIN32)
  # the audio client (waveOutGetDevCaps, waveInGetDevCaps) and WebRTC (timeGetTime) call winmm; linked here so every
  # program that uses this static library gets it, test programs included
  target_link_libraries(${TARGET_NAME} Winmm.lib)
endif ()
