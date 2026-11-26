#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# WebPanelFailedStartTests: what a Web entity's renderer remembers about a panel that could not start, and the one
# session-wide back-off for its retries (libraries/entities-renderer/src/WebPanelFailedStart.h, a header with no surface
# and no GPU object in it). No window, no web view, no clock: the tests pass the time in.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/libraries/entities-renderer/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
