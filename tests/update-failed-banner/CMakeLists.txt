#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# UpdateFailedBannerTests: the corner banner for an update that didn't install (interface/src/ui/UpdateFailedBanner.h,
# its words, header only): mary's words with and without a version, and the same words as Settings' InstallFailed line
# (read from SoftwareUpdateSection.qml in the source tree). QtCore only: no window, no GPU, no network.
macro (setup_testcase_dependencies)
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE
    SOFTWARE_UPDATE_SECTION_QML="${CMAKE_SOURCE_DIR}/interface/resources/qml/darkride/SoftwareUpdateSection.qml")
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
