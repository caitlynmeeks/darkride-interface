#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# MouseLookFractionTests: the keyboard and mouse device (libraries/input-plugins KeyboardMouseDevice) hands on the
# mouse's moves with the fraction of a point the platform reports. Mouse events are made in the test; no window is
# shown, nothing is drawn, no GPU.
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared plugins ui-plugins controllers ui input-plugins)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui)
