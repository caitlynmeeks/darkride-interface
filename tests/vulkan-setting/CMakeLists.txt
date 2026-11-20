#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# VulkanSettingTests: the "Use Vulkan (experimental)" setting's interface (interface/src/graphics/VulkanSetting.cpp)
# with the setting compiled IN, whatever the app's own option says, and the script-facing Settings object
# (interface/src/scripting/SettingsScriptingInterface.cpp), both compiled into the test: the stored tick, a tick from
# another version, and a script's write to the tick's key refused in three spellings. Its settings live in a
# temporary folder of its own.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSetting.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSetting.h"
    "${CMAKE_SOURCE_DIR}/interface/src/scripting/SettingsScriptingInterface.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/scripting/SettingsScriptingInterface.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SETTING=1)
  # SettingsScriptingInterface.h names QVariant without including it (the app's own build gets it from elsewhere):
  # moc puts the include at the top of what it generates for this target
  set_target_properties(${TARGET_NAME} PROPERTIES AUTOMOC_MOC_OPTIONS "-bQtCore/QVariant")
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
