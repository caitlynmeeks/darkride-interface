#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#
# TextureKeysTests: the key a fetched KTX file is held under in the texture cache's tables (TextureKeys.h), and that
# every path of TextureCache.cpp that takes such a file in asks that one function (read from the source).
macro (setup_testcase_dependencies)
  link_hifi_libraries(shared test-utils networking gpu shaders graphics material-networking ktx image)
  package_libraries_for_deployment()
endmacro ()

setup_hifi_testcase()
