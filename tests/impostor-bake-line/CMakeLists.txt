#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# ImpostorBakeLineTests: what Build mode says when impostor bakes end (interface/src/editor/ImpostorBakeLine.cpp,
# compiled into the test). No window.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/editor/ImpostorBakeLine.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/editor/ImpostorBakeLine.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
