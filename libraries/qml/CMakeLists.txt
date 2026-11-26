set(TARGET_NAME qml)
setup_hifi_library(Multimedia Network Qml Quick WebChannel WebSockets ${PLATFORM_QT_COMPONENTS})
link_hifi_libraries(shared networking gl)

# Required for some low level GL interaction in the OffscreenQMLSurface
target_opengl()

if (QT_VERSION_MAJOR EQUAL 6)
  # the QML surface's render interface (QRhi, entry 23 Amendment A): Qt keeps the rhi headers in Gui's private include
  # set, its own package beside Gui
  find_package(Qt6 COMPONENTS GuiPrivate REQUIRED)
  target_link_libraries(${TARGET_NAME} Qt6::GuiPrivate)
endif()

if (APPLE AND QT_VERSION_MAJOR EQUAL 6)
  # The Mac's panels when the 3D view is drawn with Vulkan (master plan entry 61): Qt Quick draws a panel with Metal
  # into shared surfaces (IOSurfaces). Objective-C++ with automatic reference counting, for this one file only.
  target_sources(${TARGET_NAME} PRIVATE src/qml/impl/MetalSurfaces.mm)
  set_source_files_properties(src/qml/impl/MetalSurfaces.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(${TARGET_NAME} "-framework Metal" "-framework IOSurface" "-framework Foundation")
endif()
