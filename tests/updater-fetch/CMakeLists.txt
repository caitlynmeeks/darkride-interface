#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# UpdaterFetchTests: the Windows updater's network half (interface/src/updater/UpdaterFetch.cpp, with UpdaterFeed.cpp
# and UpdaterCommon.cpp, built here with DARKRIDE_UPDATER_FEED and OpenSSL as on Windows) against a TLS server the test
# runs itself on 127.0.0.1, with a CA and certificates each run makes and never saves. DARKRIDE_UPDATER_FETCH_TEST
# gives the fetcher its test host and that CA; the app never sets it (UpdaterFetch.h stops such a build). No outside
# network, no window, no GPU. The pause rows take about 70 s together (one of them pauses for 60 s by design).
# UpdaterWinPlaceTests: the Windows updater's file side that isn't Windows API (UpdaterWinPlace.cpp): the install
# place, Velopack's release list, the staging checks (with zips made by QuaZip in the test), clearing the folder.
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterCommon.h"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFeed.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFeed.h"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFetch.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterFetch.h"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterWinPlace.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/updater/UpdaterWinPlace.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_UPDATER_FEED DARKRIDE_UPDATER_FETCH_TEST)
  target_openssl()
  target_quazip()
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Network)
