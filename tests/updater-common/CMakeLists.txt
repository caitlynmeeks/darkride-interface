#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# UpdaterCommonTests: the parts of the software updater (1.1.5.3) both platforms share
# (interface/src/updater/UpdaterCommon.cpp, compiled into the test: QtCore only): the notes link filter (security's
# MUST (e) and n1), versions and their order, and the package number both platforms compare (D6). No window, no GPU,
# no network.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
