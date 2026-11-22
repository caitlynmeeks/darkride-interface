#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils shaders plugins ui-plugins gl ui render-utils ${PLATFORM_GL_BACKEND} display-plugins)
  if (MSVC)
    # the test reaches the refresh signal's data members through a redefined keyword in its own file
    target_compile_definitions(${TARGET_NAME} PRIVATE _ALLOW_KEYWORD_MACROS)
  endif()
  package_libraries_for_deployment()
endmacro ()

# PresentPacingSleepTests: the present pacer's sleep stays bounded whatever the display's refresh signal hands it
# PluginIndexTests: an index from outside the app's own code reads a plugin list without leaving it
# LoadedDisplayPluginsLeftOutTests, LoadedDisplayPluginsListedTests: the plugin manager's one question about the
#   loaded libraries' display plugins (asked once, after the provider), one program per answer
setup_hifi_testcase()
