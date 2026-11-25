#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# LiveWebViewsTests: the app's count of live web views (interface/src/LiveWebViews.cpp, the number in the quit's log
# line) compiled into the test. No web engine is linked or started: the views are stand-in items of the same class
# name. No window opens (the offscreen platform) and nothing is drawn: no GPU.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/LiveWebViews.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/LiveWebViews.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Qml Quick)
