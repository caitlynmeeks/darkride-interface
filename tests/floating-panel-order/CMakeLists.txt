#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# FloatingPanelOrderTests: which floating panel is in front (interface/src/ui/FloatingPanelOrder.cpp), so a bar
# button's second click closes its panel. A main window and floating panels of the test's own on Qt's offscreen
# platform (set by the test itself: no window on the screen), made active as the bar's click and the person's clicks
# would. No GPU, no app.
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/FloatingPanelOrder.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/FloatingPanelOrder.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Widgets)
