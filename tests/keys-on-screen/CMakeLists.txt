#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# KeysOnScreenTests: View > Show Keys on Screen's row (interface/src/ui/KeysOnScreenRow.cpp) compiled into the test and
# fed keys, clicks and the wheel at exact times: typed text never drawn (security's K3 rows), the controls still drawn,
# the labels' words, counts and fades. No window, no GPU.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/KeysOnScreenRow.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/KeysOnScreenRow.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
