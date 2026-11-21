#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# SnapshotFramesTests: which captured frames an animated Snap writes (interface/src/ui/SnapshotFrames.cpp) and what a
# failed snapshot says (interface/src/ui/SnapshotWords.cpp), both compiled into the test. No window.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SnapshotFrames.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SnapshotFrames.h"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SnapshotWords.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SnapshotWords.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui)
