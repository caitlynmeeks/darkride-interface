# Darkride's own Vulkan backend for the gpu library. Compiled into the client; nothing in it runs unless Vulkan is
# chosen at start-up (interface/src/graphics/GraphicsBackendChoice.cpp), and it links no Vulkan library (see vk).
set(TARGET_NAME gpu-vk)
setup_hifi_library()
link_hifi_libraries(shared ktx shaders gpu vk)
target_vulkan()
if (APPLE AND QT_VERSION_MAJOR EQUAL 6)
  # a panel's shared surface taken in as a Vulkan image (src/gpu/vk/VKExternalTexture.cpp, empty with Qt 5): its size
  # and identity (IOSurface), this library's own retain of it (CoreFoundation)
  target_link_libraries(${TARGET_NAME} "-framework IOSurface" "-framework CoreFoundation")
endif()
