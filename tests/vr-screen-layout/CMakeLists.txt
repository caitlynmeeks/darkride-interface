#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# VrScreenLayoutTests: where the VR screen's pieces go (interface/src/ui/VrScreenLayout.h, arithmetic only, header
# only): the middle panel straight ahead, each side panel hinged on its edge with the gap between, facing the head
# from its own middle, nothing overlapping, the tops lined up, at any distance and for narrow and wide panels. No
# headset, no window.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ui")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
