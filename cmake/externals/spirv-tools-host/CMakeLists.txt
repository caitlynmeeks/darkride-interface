#
#  CMakeLists.txt
#  cmake/externals/spirv-tools-host
#
#  Created by release on 2026-11-14.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# The shader build's optimizer and validator: SPIRV-Tools at one pinned release, built from source for the machine that
# runs the build (a host tool, like scribe), so every platform optimizes and checks its stored shader modules with the
# same version. Only spirv-opt and spirv-val are built: no libraries, no headers, nothing installed beside the build.
# The vcpkg tools stay as they are (glslang, spirv-cross and scribe still come from there).
#
# Pinned by tag, commit and archive hash. The archives are kept in a download folder shared by every build tree on
# the machine (DARKRIDE_DOWNLOAD_CACHE), so a tree that finds them there builds without a network.
#
# Sets, for the shader build (cmake/macros/AutoScribeShader.cmake):
#   SPIRV_TOOLS_HOST_OPT, SPIRV_TOOLS_HOST_VAL   the two executables
#   SPIRV_TOOLS_HOST_VERSION                     "SPIRV-Tools/<tag>/<commit>", printed by the shader build and part of
#                                                its tools stamp

include(ExternalProject)

set(SPIRV_TOOLS_HOST_TAG "v2026.4")
set(SPIRV_TOOLS_HOST_COMMIT "ef96ed763b43b59b33b31b362f09a02b729fa1c9")
set(SPIRV_TOOLS_HOST_SHA256 "82c62146083fd558735a3171cf97cfc47903ca7d368482e87f94bd44883c0f00")
# SPIRV-Headers at the commit SPIRV-Tools v2026.4 names in its DEPS file
set(SPIRV_HEADERS_HOST_COMMIT "496543121ce6419f23d6fa5d7194ba66c36212d2")
set(SPIRV_HEADERS_HOST_SHA256 "a9bb9c48713245eacf97cc539b6f1d45405a92d8813f8b82e635f0a085ee9898")

if (NOT DARKRIDE_DOWNLOAD_CACHE)
  if (DEFINED ENV{DARKRIDE_DOWNLOAD_CACHE})
    set(_CACHE_DEFAULT "$ENV{DARKRIDE_DOWNLOAD_CACHE}")
  elseif (WIN32)
    set(_CACHE_DEFAULT "$ENV{LOCALAPPDATA}/darkride/downloads")
  else ()
    set(_CACHE_DEFAULT "$ENV{HOME}/.cache/darkride/downloads")
  endif ()
  file(TO_CMAKE_PATH "${_CACHE_DEFAULT}" _CACHE_DEFAULT)
  set(DARKRIDE_DOWNLOAD_CACHE "${_CACHE_DEFAULT}" CACHE PATH "Downloaded build sources shared by every build tree on this machine")
endif ()

set(_HOST_DIR "${CMAKE_CURRENT_BINARY_DIR}")
set(_HOST_BIN "${_HOST_DIR}/bin")
set(SPIRV_TOOLS_HOST_OPT "${_HOST_BIN}/spirv-opt${CMAKE_EXECUTABLE_SUFFIX}" CACHE INTERNAL "")
set(SPIRV_TOOLS_HOST_VAL "${_HOST_BIN}/spirv-val${CMAKE_EXECUTABLE_SUFFIX}" CACHE INTERNAL "")
set(SPIRV_TOOLS_HOST_VERSION "SPIRV-Tools/${SPIRV_TOOLS_HOST_TAG}/${SPIRV_TOOLS_HOST_COMMIT}" CACHE INTERNAL "")

ExternalProject_Add(spirv-headers-host
  URL "https://github.com/KhronosGroup/SPIRV-Headers/archive/${SPIRV_HEADERS_HOST_COMMIT}.tar.gz"
  URL_HASH SHA256=${SPIRV_HEADERS_HOST_SHA256}
  DOWNLOAD_DIR "${DARKRIDE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME "SPIRV-Headers-${SPIRV_HEADERS_HOST_COMMIT}.tar.gz"
  PREFIX "${_HOST_DIR}/headers"
  CONFIGURE_COMMAND ""
  BUILD_COMMAND ""
  INSTALL_COMMAND ""
  LOG_DOWNLOAD 1
)
ExternalProject_Get_Property(spirv-headers-host SOURCE_DIR)
set(_HEADERS_SOURCE "${SOURCE_DIR}")

set(_HOST_ARGS
  -DCMAKE_BUILD_TYPE=Release
  -DSPIRV-Headers_SOURCE_DIR=${_HEADERS_SOURCE}
  -DSPIRV_SKIP_TESTS=ON
  -DSPIRV_SKIP_EXECUTABLES=OFF
  -DSPIRV_WERROR=OFF
  -DSPIRV_BUILD_FUZZER=OFF
  -DSPIRV_TOOLS_BUILD_STATIC=ON
  -DSPIRV_TOOLS_USE_MIMALLOC=OFF
  -DENABLE_SPIRV_TOOLS_INSTALL=OFF
  # the two executables land in bin/ whatever the generator (multi-configuration ones add Release/ otherwise)
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${_HOST_BIN}
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=${_HOST_BIN}
)
if (HIFI_PYTHON_EXEC)
  list(APPEND _HOST_ARGS -DPython3_EXECUTABLE=${HIFI_PYTHON_EXEC})
endif ()
find_program(CCACHE_PROGRAM ccache)
if (CCACHE_PROGRAM AND NOT MSVC)
  list(APPEND _HOST_ARGS -DCMAKE_C_COMPILER_LAUNCHER=${CCACHE_PROGRAM} -DCMAKE_CXX_COMPILER_LAUNCHER=${CCACHE_PROGRAM})
endif ()

ExternalProject_Add(spirv-tools-host
  DEPENDS spirv-headers-host
  URL "https://github.com/KhronosGroup/SPIRV-Tools/archive/${SPIRV_TOOLS_HOST_COMMIT}.tar.gz"
  URL_HASH SHA256=${SPIRV_TOOLS_HOST_SHA256}
  DOWNLOAD_DIR "${DARKRIDE_DOWNLOAD_CACHE}"
  DOWNLOAD_NAME "SPIRV-Tools-${SPIRV_TOOLS_HOST_COMMIT}.tar.gz"
  PREFIX "${_HOST_DIR}/tools"
  CMAKE_ARGS ${_HOST_ARGS}
  BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --target spirv-opt spirv-val
  INSTALL_COMMAND ""
  BUILD_BYPRODUCTS "${SPIRV_TOOLS_HOST_OPT}" "${SPIRV_TOOLS_HOST_VAL}"
  LOG_DOWNLOAD 1
  LOG_CONFIGURE 1
  LOG_BUILD 1
  LOG_OUTPUT_ON_FAILURE 1
)

set_target_properties(spirv-headers-host spirv-tools-host PROPERTIES FOLDER "hidden/externals")
