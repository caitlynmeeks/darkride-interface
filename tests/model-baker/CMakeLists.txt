#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared ktx shaders task gpu graphics hfm procedural model-baker)
  include_hifi_library_headers(image)
  include_hifi_library_headers(material-networking)
  include_hifi_library_headers(networking)
  package_libraries_for_deployment()
endmacro ()

# MeshVertexLayoutTests: the one vertex-format function gives the format a built mesh has
setup_hifi_testcase()
