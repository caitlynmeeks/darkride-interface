#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# TabletButtonOriginTests: who added a tablet button (libraries/ui/src/ui/TabletButtonOrigin.cpp, compiled into the
# test: it needs QtCore only), for the VR screen's Home (#334): the app or which of the visitor's scripts, the group
# key and the plain-text heading the app writes; read on the calling thread. Two rows read TabletScriptingInterface's
# source: a world's addButton is refused before the hop to the main thread (the second lock; the API guard's own row
# is tests/script-api-guard, VerifiedSandboxTests' TabletProxy rows), and no script can read the record. No window,
# no QML, no script engine is made.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/libraries/ui/src/ui/TabletButtonOrigin.cpp")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/libraries/ui/src/ui")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
