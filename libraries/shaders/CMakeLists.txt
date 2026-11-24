set(TARGET_NAME shaders)
# Shader material texts compiled when the app is built (AutoScribeShader.cmake: name|template|file|material version).
# The Lightling's two: where the graphics cannot compile a text at run time (Vulkan), a material carrying exactly
# these bytes draws with the shaders made here. tests/shaders' BuiltTextTests holds the two digests as literals.
set(AUTOSCRIBE_BUILT_TEXTS_render-utils
    "lightling|simple_procedural|interface/resources/meshes/lightling/lightling.fs|3"
    "lightling_hair|simple_procedural|interface/resources/meshes/lightling/lightling-hair.fs|3")
autoscribe_shader_libs(gpu graphics display-plugins procedural render render-utils entities-renderer)
setup_hifi_library(Gui)
add_dependencies(${TARGET_NAME} scribed_shaders spirv_shaders reflected_shaders)

link_hifi_libraries(shared gl)
target_json()
