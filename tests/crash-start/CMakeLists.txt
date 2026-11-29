#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# CrashStartTests: the crash-safe start's decision (interface/src/ui/CrashStartDecision.h, header only) and its flags
# taken from the client's own option parser (interface/src/ClientOptions.cpp, compiled into the test: QtCore only).
# No window, no GPU.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src/ClientOptions.cpp")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
