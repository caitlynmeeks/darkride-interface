#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# SystemAlertTests: the macOS system alert's rules (interface/src/ui/SystemAlertMac.cpp), compiled into the test.
# What is shown and what its answer means, with a stand-in for the system's alert: nothing appears on a screen.
# On other platforms the file is empty and the test has one row that says so.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SystemAlertMac.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/SystemAlertMac.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  if (APPLE)
    find_library(CoreFoundation CoreFoundation)
    target_link_libraries(${TARGET_NAME} ${CoreFoundation})
  endif ()
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
