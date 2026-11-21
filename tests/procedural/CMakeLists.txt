# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils networking gpu shaders graphics material-networking ktx image hfm procedural)
  package_libraries_for_deployment()
endmacro ()

# ProceduralTemplateTests: a Procedural keeps the ids of the built-in shader templates and reads them from the app's
# table only where it builds a program; a builder's text never reaches the table
setup_hifi_testcase()
