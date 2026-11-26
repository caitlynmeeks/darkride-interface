#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# MenuCutTests: the menus after a lost graphics device (interface/src/ui/MenuCut.cpp) compiled into the test: every
# item under a menu bar is disabled except Quit, also items added or enabled again later. A menu bar that is never
# shown: no window opens, nothing is drawn, no GPU.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/MenuCut.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/MenuCut.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Widgets)
