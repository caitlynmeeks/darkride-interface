#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# WornItemsPassTests: other avatars' worn items, built a few each frame (interface/src/avatar/OtherAvatarWornItems.cpp,
# compiled into the test as it is, beside a stand-in for the app's OtherAvatar and for the entity renderer's tree; the
# entity tree, the avatar data and the stacking rule are the libraries' own). What each pass takes, and what the pass
# and the intake cost, printed. No window, no GPU.
macro (setup_testcase_dependencies)
  # one .cpp in src/ per test: the code under test is added here
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/OtherAvatarWornItemsAsIs.cpp")
  target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/interface/src")
  target_compile_definitions(${TARGET_NAME} PRIVATE
    WORN_ITEMS_SOURCE="${CMAKE_SOURCE_DIR}/interface/src/avatar/OtherAvatarWornItems.cpp")
  link_hifi_libraries(shared test-utils shaders octree gpu graphics fbx networking entities avatars audio animation model-networking wasm-scripting script-engine)
  # found, not read: the stand-ins take the renderer's place (OtherAvatarStandIn.h)
  include_hifi_library_headers(entities-renderer)
  include_hifi_library_headers(hfm)
  include_hifi_library_headers(image)
  include_hifi_library_headers(ktx)
  include_hifi_library_headers(material-networking)
  include_hifi_library_headers(procedural)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase(Network)
