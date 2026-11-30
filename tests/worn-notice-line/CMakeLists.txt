#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# WornNoticeLineTests: what the wearer reads when one of their own worn items didn't go on
# (interface/src/editor/WornNoticeLine.cpp, compiled into the test; the limits and the notice's enums from
# libraries/entities' headers). No window.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/editor/WornNoticeLine.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/editor/WornNoticeLine.h")
  target_include_directories(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src"
    "${CMAKE_SOURCE_DIR}/libraries/entities/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
