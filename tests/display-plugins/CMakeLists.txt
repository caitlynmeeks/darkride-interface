
# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils shaders plugins ui-plugins gl ui render-utils ${PLATFORM_GL_BACKEND} display-plugins)
  package_libraries_for_deployment()
endmacro ()

# PresentPacingSleepTests: the present pacer's sleep stays bounded whatever the display's refresh signal hands it
setup_hifi_testcase()
