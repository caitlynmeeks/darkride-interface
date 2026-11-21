# The desktop display path of a run whose 3D view is drawn by Darkride's own Vulkan backend: the view's surface and
# swapchain, the present thread and the display plugin. Named only inside interface's DARKRIDE_VULKAN_BACKEND block:
# a build with the option OFF never configures this folder. Nothing in it runs unless Vulkan was chosen at start-up
# (interface/src/graphics/GraphicsBackendChoice.cpp).
#
# No raw OpenGL call belongs in this folder (release's merge rule). libraries/gl is linked for three helpers only:
# the view-change lock (gl::globalLock / globalRelease / globalLockWanted), gl::isPresentationPaused and
# gl::AutoreleasePool.
set(TARGET_NAME display-plugins-vk)
setup_hifi_library(Gui Widgets)
link_hifi_libraries(shared shaders plugins ui-plugins gl gpu vk gpu-vk display-plugins)
# what display-plugins' own headers name (CompositorHelper.h and the plugin base)
include_hifi_library_headers(ui)
include_hifi_library_headers(render-utils)
include_hifi_library_headers(material-networking)
include_hifi_library_headers(model-networking)
include_hifi_library_headers(networking)
include_hifi_library_headers(graphics)
include_hifi_library_headers(hfm)
include_hifi_library_headers(fbx)
include_hifi_library_headers(image)
include_hifi_library_headers(ktx)
include_hifi_library_headers(render)
include_hifi_library_headers(procedural)
target_vulkan()

GroupSources("src/display-plugins-vk")
