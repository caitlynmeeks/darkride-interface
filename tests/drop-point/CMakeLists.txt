#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# DropPointTests: where a drop the main window took is in the view (interface/src/editor/DropPoint.h), with a window
# laid out as Build mode's (a bar above, a panel on the left, the view in a container), at 100, 125 and 200 % display
# scale, each in its own run of the test (Qt reads the scale once, at start). Offscreen windows, nothing on the screen.
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/editor/DropPoint.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Widgets)
