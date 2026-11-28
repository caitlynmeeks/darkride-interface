#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# ScreenKeysLineTests: what the VR screen's keyboard panel says about where the typing goes, and whether it offers
# words (interface/src/ui/ScreenKeysLine.h, a header of decisions alone: QtCore only): a field's hints, a box in the
# overlay never said as ours, a world's prompt over the middle, a world's page, a script's page, our own panels' names,
# every field counting in the compare. Item trees made in C++ and in QML; rows read VrScreen.cpp, ScreenSlot.qml and
# ScreenKeys.qml for the properties these decisions read and set. No window opens (the offscreen platform) and nothing
# is drawn: no GPU.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ui")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Qml Quick)
