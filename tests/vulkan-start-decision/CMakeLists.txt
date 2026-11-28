#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# VulkanStartDecisionTests: the rules of a start that may try Vulkan (interface/src/graphics/
# VulkanStartDecision.cpp), compiled into the test alone: the decision's whole table with the settings' readers as
# stand-ins that count their calls, the ordered steps before the view with a stand-in probe that sees what the
# mark's writer did, what follows a view or a panel that cannot start, and the watch that says when the start mark
# may be cleared (five seconds of finished frames, the arrival gate's single shot, the limit, a clean quit). No
# window, no GPU, no settings file, no timer: every row is plain calls. The marker of a silent end
# (VulkanSilentEnd.cpp, compiled in too) is the one thing here that touches files: its rows write, read and remove
# small files in a temporary folder of the test's own.
macro (setup_testcase_dependencies)
  target_sources(${TARGET_NAME} PRIVATE
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanStartDecision.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanStartDecision.h"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanLossReport.h"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSilentEnd.cpp"
    "${CMAKE_SOURCE_DIR}/interface/src/graphics/VulkanSilentEnd.h")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SETTING=1)
  link_hifi_libraries(shared)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
