# Darkride's own small Vulkan helper: the run-time loader (Loader.h), the instance, a device chosen on purpose, a
# swapchain, the memory allocator, and the platforms' window surfaces. Compiled into the client; nothing in it runs
# unless Vulkan is chosen at start-up, and no Vulkan library is linked: the functions are pointers (volk's table,
# VK_NO_PROTOTYPES from target_vulkan), filled from the library our own call opens.
set(TARGET_NAME vk)
setup_hifi_library()
# target_vulkan (release's): the include folders of Khronos' Vulkan-Headers, the memory allocator's header and volk,
# each fetched at a pinned tag, and VK_NO_PROTOTYPES. It names volk's folder in VOLK_INCLUDE_DIRS.
target_vulkan()
# volk's one source, compiled into this library (no target of its own). The platform's surface define is given to
# the whole library, volk.c included, so the table holds that platform's surface function.
target_sources(${TARGET_NAME} PRIVATE "${VOLK_INCLUDE_DIRS}/volk.c")
# volk.c hides its function pointers unless told otherwise. Where our libraries are separate shared libraries (Mac,
# Linux) the backend library (gpu-vk) calls through them, so they are exported from this one. Only volk.c reads the
# define; a static build (Windows) is unchanged by it.
target_compile_definitions(${TARGET_NAME} PRIVATE VOLK_DEFAULT_VISIBILITY)
# The test shape (the top CMakeLists' DARKRIDE_VULKAN_SDK_LOADER option), always 0 or 1: which library the Mac opens
# and whether the VK_ and MVK_ variables are removed at start (src/vk/Loader.cpp, src/vk/Environment.cpp)
target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SDK_LOADER=$<BOOL:${DARKRIDE_VULKAN_SDK_LOADER}>)
if (WIN32)
  target_compile_definitions(${TARGET_NAME} PRIVATE VK_USE_PLATFORM_WIN32_KHR)
elseif (APPLE)
  target_compile_definitions(${TARGET_NAME} PRIVATE VK_USE_PLATFORM_METAL_EXT)
  # the Mac's surface is Objective-C++ (a Metal layer over the window's view); the library macro collects .cpp only
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/vk/MetalSurface.mm")
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/vk/MetalSurface.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(${TARGET_NAME} "-framework AppKit" "-framework QuartzCore")
else ()
  target_link_libraries(${TARGET_NAME} ${CMAKE_DL_LIBS})
endif()
