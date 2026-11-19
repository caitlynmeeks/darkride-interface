#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# LocationUpdateTests: the body of the app's location update to the metaverse (interface/src/LocationUpdate.cpp,
# compiled into the test: it needs QtCore and shared only): every key of it, discoverable and not.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/LocationUpdate.cpp")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
