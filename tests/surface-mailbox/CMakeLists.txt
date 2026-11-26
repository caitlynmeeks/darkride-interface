#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# SurfaceMailboxTests: the bookkeeping of a panel's three shared pictures between the panel's thread, the 3D view's
# thread and the main thread (libraries/qml/src/qml/impl/SurfaceMailbox.h, a header with no Metal, no Qt Quick and no
# clock in it). No window, no GPU: the tests give it a counting stand-in for a surface and pass the time in.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/libraries/qml/src/qml/impl")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
