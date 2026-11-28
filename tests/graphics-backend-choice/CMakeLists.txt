#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# GraphicsBackendChoiceTests: the app's backend choice (interface/src/graphics/GraphicsBackendChoice.cpp) compiled
# into the test as a build that CANNOT run Vulkan (DARKRIDE_VULKAN_BACKEND=0), whatever the app's own option says:
# asking for Vulkan is refused with the one fixed sentence, the start-up line names OpenGL, and the file needs
# neither Vulkan library of ours to link.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/GraphicsBackendChoice.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/GraphicsBackendChoice.h"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/QtCardVariable.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/QtCardVariable.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_BACKEND=0 DARKRIDE_VULKAN_SDK_LOADER=0)
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
