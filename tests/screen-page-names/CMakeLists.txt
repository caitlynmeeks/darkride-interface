#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# ScreenPageNamesTests: what the VR screen's slots say is in front of them, for the keyboard panel's "Typing in ..."
# line (interface/src/ui/ScreenPageNames.h, a header of decisions alone: QtCore only): a world's dialog over the
# middle and a world's page in the tablet's tab are said as the world's, and a page name is only ever one of the app's
# own. Two rows read Panels.cpp and ScreenSlot.qml: the slot's properties are set from these decisions. No window, no
# QML, no script engine is made.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ui")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
