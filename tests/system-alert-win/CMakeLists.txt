#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# SystemAlertWinTests: the Windows closing box's rules (interface/src/ui/SystemAlertWin.cpp), compiled into the test.
# What is shown and what its answer means, with a stand-in for the system's message box: nothing appears on a screen.
# On other platforms the file is empty and each row says so.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SystemAlertWin.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SystemAlertWin.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
