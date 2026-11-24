# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils networking gpu shaders graphics material-networking ktx image hfm procedural)
  # ProceduralBuiltTextTests reads the repo's two shader material texts (the Lightling's)
  target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  package_libraries_for_deployment()
endmacro ()

# ProceduralBuiltTextTests: on graphics that can't build a shader material's text, a material whose text the app was
# built with (the Lightling's two) draws the app's own build of it; any other text takes the template
# ProceduralTemplateTests: a Procedural keeps the ids of the built-in shader templates and reads them from the app's
# table only where it builds a program; a builder's text never reaches the table
setup_hifi_testcase()
