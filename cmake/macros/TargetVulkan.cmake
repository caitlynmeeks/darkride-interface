#
#  Created by Bradley Austin Davis on 2016/02/16
#  Changed by release (Darkride) on 2026-11-17: headers only, from the pinned sources of cmake/externals/vulkan; no
#  Vulkan library is looked for or linked.
#
#  Distributed under the Apache License, Version 2.0.
#  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
#
# For a target that compiles against Vulkan (libraries/vk, libraries/gpu-vk, the client's backend choice): the include
# folders of the pinned Vulkan-Headers, volk and the memory allocator, ahead of every other include folder (a vcpkg
# that ships its own copy never wins), and VK_NO_PROTOTYPES, so every Vulkan function is one of volk's pointers. Links
# nothing. Also sets VOLK_INCLUDE_DIRS, volk's folder (libraries/vk compiles its volk.c), in the caller's scope.
macro(TARGET_VULKAN)
    get_property(_VULKAN_PINNED_ADDED GLOBAL PROPERTY DARKRIDE_VULKAN_PINNED_ADDED)
    if (NOT _VULKAN_PINNED_ADDED)
        add_subdirectory("${EXTERNAL_PROJECT_DIR}/vulkan" "${EXTERNALS_BINARY_DIR}/vulkan")
        set_property(GLOBAL PROPERTY DARKRIDE_VULKAN_PINNED_ADDED TRUE)
    endif ()
    target_include_directories(${TARGET_NAME} BEFORE PRIVATE ${VULKAN_PINNED_INCLUDE_DIRS})
    target_compile_definitions(${TARGET_NAME} PRIVATE VK_NO_PROTOTYPES)
    set(VOLK_INCLUDE_DIRS "${VOLK_PINNED_DIR}")
endmacro()
