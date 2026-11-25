#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT QT_VERSION_MAJOR EQUAL 6)
  return()   # the client is Qt 6 only
endif()

# LossInputCutTests: the app-wide input cut after a lost graphics device (interface/src/graphics/LossInputCut.cpp)
# compiled into the test as it is: from the install on, input of every kind to every receiver is taken, except what
# goes to the closing dialog handed over. Widgets and windows that are never shown: nothing is drawn, no GPU. Two
# rows read the app's source (the install's place, the hand-off's guard).
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/LossInputCut.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/LossInputCut.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Gui Widgets)
