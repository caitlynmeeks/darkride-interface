#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT (APPLE AND QT_VERSION_MAJOR EQUAL 6))
  return()
endif()

# MetalSurfacesLastReleaseTests: the REAL pool of a panel's three shared pictures on the Mac
# (libraries/qml/src/qml/impl/MetalSurfaces.h) when its last reference is dropped after its panel has gone, as at quit.
# Built only where that class is built (the Mac with Qt 6). No window and no panel, but NOT a no-GPU test: it asks
# macOS for the default Metal device and makes three 64x64 textures on it, so it is run only where a Metal device may
# be touched. The bookkeeping alone, with no GPU, is tests/surface-mailbox.
# OPT-IN: built with the other suites, but every row is skipped unless the environment variable
# DARKRIDE_TEST_METAL_DEVICE is exactly "1" (the check is each row's first statement, before any Metal call), so a
# check that runs every built suite by name does not touch a Metal device. A run with it set is its own ask.
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared networking gl qml)
  package_libraries_for_deployment()
  target_link_libraries(${TARGET_NAME} "-framework Metal" "-framework IOSurface" "-framework Foundation")
endmacro ()

setup_hifi_testcase(Gui Qml Quick)

# the test makes its own Metal device and command queue: Objective-C++ with automatic reference counting, this file only
set_source_files_properties(src/MetalSurfacesLastReleaseTests.cpp PROPERTIES COMPILE_OPTIONS "-xobjective-c++;-fobjc-arc")
