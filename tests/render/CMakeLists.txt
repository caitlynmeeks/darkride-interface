
# Declare dependencies
macro (setup_testcase_dependencies)
  # ViewRangeTests reads one header of the app (interface/src/graphics/ForwardOnlyView.h: the applied render
  # method's rule, inline, needing only the gpu library); no source of the app is compiled into the tests
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/interface/src")
  link_hifi_libraries(shared test-utils gpu shaders graphics render render-utils)
  package_libraries_for_deployment()
endmacro ()

# ViewRangeTests: the desktop view's field of view, near clip and far clip are held to the Settings panel's ranges
# where the stored values are loaded and where they are set (render/ViewRange.h)
# ShapePlumberTests: a shape key's pipeline, looked up the first time it's drawn, is the one the old expansion gave it
setup_hifi_testcase()
