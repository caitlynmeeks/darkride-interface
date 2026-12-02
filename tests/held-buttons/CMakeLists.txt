#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# HeldButtonsTests: when the app loses the front or comes back to it, the camera's device lets go of every mouse
# button it holds (interface/src/ui/HeldButtons.h, header only), with a stand-in for the device. No window, no GPU.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ui/HeldButtons.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
