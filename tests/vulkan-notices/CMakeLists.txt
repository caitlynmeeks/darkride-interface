#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# VulkanNoticeTests: the words and rules of the "Use Vulkan (experimental)" notices (interface/src/ui/
# VulkanNoticeText.cpp) with the setting compiled IN, whatever the app's own option says, against rendering's notices
# class (interface/src/graphics/VulkanSetting.cpp), both compiled into the test. No window, no settings written.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/ui/VulkanNoticeText.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/VulkanNoticeText.h"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/ShownName.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/ui/ShownName.h"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSetting.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSetting.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SETTING=1)
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
