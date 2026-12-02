#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# PageLinksTests: what the app takes from a web page's address (libraries/ui/src/ui/PageLinks.h, header only): world
# addresses and files that ask first, nothing else. No window, no network.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/libraries/ui/src"
                             "${CMAKE_SOURCE_DIR}/libraries/networking/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
