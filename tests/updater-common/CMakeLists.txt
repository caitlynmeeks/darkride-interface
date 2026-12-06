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
# UpdaterFeedTests: the signed Windows feed (interface/src/updater/UpdaterFeed.cpp, built here with
# DARKRIDE_UPDATER_FEED and OpenSSL as on Windows): every refusal and quiet row of the feed's spec, with a key each run
# makes for itself and never saves.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.h"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFeed.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFeed.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_UPDATER_FEED)
  target_openssl()
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
