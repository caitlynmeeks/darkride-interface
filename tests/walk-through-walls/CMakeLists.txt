#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# WalkThroughWallsTests: Navigate > Walk Through Walls (interface/src/ui/WalkThroughWallsItem.cpp) made in a menu of
# the test's own and saved and loaded the way the app's menus are: its tick is never kept for the next start, a tick
# that follows the avatar writes nothing, and a tick an older version saved is not loaded. A plain checkable item in
# the same menu is the control that saving and loading ran. Settings in a temporary folder; no window, no GPU.
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/WalkThroughWallsItem.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/WalkThroughWallsItem.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared plugins ui-plugins controllers ui input-plugins)
  if (WIN32)
    # ui brings in the audio client and webrtc, which call winmm; the app links it in interface/CMakeLists.txt, a test
    # program has to link it itself (as tests/mouse-look-fraction does)
    target_link_libraries(${TARGET_NAME} Winmm.lib)
  endif()
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Widgets)
