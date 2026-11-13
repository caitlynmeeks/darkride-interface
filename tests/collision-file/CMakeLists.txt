
# Declare dependencies
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils shaders gpu graphics fbx networking hfm animation model-baker model-networking)
  include_hifi_library_headers(image)
  include_hifi_library_headers(ktx)
  include_hifi_library_headers(material-networking)
  include_hifi_library_headers(procedural)
  include_hifi_library_headers(task)
  package_libraries_for_deployment()
endmacro ()

# CollisionFileTests: the collision file's reader and writer (hfm/CollisionFile.h), one test for every refusal.
# CollisionBakeTests: a model's collision mesh (model-networking/CollisionBake.h); run with
#   --bake <model file> <folder>   it writes that model's collision file into the folder and prints its name.
setup_hifi_testcase(Network)
