# Darkride's own Vulkan backend for the gpu library. Compiled into the client; nothing in it runs unless Vulkan is
# chosen at start-up (interface/src/graphics/GraphicsBackendChoice.cpp), and it links no Vulkan library (see vk).
set(TARGET_NAME gpu-vk)
setup_hifi_library()
link_hifi_libraries(shared ktx shaders gpu vk)
target_vulkan()
