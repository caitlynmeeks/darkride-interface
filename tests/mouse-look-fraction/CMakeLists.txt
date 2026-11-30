#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# MouseLookFractionTests: the keyboard and mouse device (libraries/input-plugins KeyboardMouseDevice) hands on the
# mouse's moves with the fraction of a point the platform reports. Mouse events are made in the test; no window is
# shown, nothing is drawn, no GPU.
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared plugins ui-plugins controllers ui input-plugins)
  if (WIN32)
    # ui brings in the audio client and webrtc, which call winmm (waveOutGetDevCaps, timeGetTime); the app links it
    # in interface/CMakeLists.txt, a test program has to link it itself
    target_link_libraries(${TARGET_NAME} Winmm.lib)
  endif()
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui)
