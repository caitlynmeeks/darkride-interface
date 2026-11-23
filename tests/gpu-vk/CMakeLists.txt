#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
if (NOT DARKRIDE_VULKAN_BACKEND)
  return()
endif()

# Tests of Darkride's Vulkan backend (libraries/gpu-vk). Built only where that library is built
# (DARKRIDE_VULKAN_BACKEND=ON): a build that cannot run Vulkan, the servers and CI see nothing of this folder.
# They call plain functions only: no Vulkan library is loaded, no device is made.
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared ktx shaders gpu vk gpu-vk)
  package_libraries_for_deployment()
  target_vulkan()
endmacro ()

setup_hifi_testcase()
