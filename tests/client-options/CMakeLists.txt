#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# ClientOptionsTests: the client's own option parser (interface/src/ClientOptions.cpp, compiled into the test: it
# needs QtCore only): a link handed by the system's handler line starts the client with the link only, and a link
# can never carry --graphics-backend into the parser.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ClientOptions.cpp")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
