#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# WebEntityLockTests: the Web entity renderer's lock and its page surface (libraries/entities-renderer,
# RenderableWebEntityItem.cpp). One row shows the lock's own rule with libraries/shared's ReadWriteLockable (a thread
# that holds it for writing cannot take it for reading); three rows read the renderer's source: the surface is resized
# with the lock let go, the event handler is answered on the main thread without the lock, and the calls into the
# surface made under the write lock are the listed ones. No window, no GPU, no entity is made.
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
