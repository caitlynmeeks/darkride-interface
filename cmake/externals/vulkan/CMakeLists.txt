#
#  CMakeLists.txt
#  cmake/externals/vulkan
#
#  Created by release on 2026-11-17.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# The Vulkan sources the client compiles against (libraries/vk, libraries/gpu-vk and the client's backend choice,
# through cmake/macros/TargetVulkan.cmake): Khronos' Vulkan-Headers, the volk loader (volk.h, and volk.c, which
# libraries/vk compiles) and the memory allocator's one header (vk_mem_alloc.h). Each comes from one pinned commit,
# checked by the archive's SHA-256, the same on every platform. Headers and one C source only: no library, no binary,
# and no Vulkan library is linked (every Vulkan function is one of volk's pointers, filled at run time from the
# library the client's own call opens, and only when Vulkan is chosen). The three pinned vcpkgs are not involved.
#
# Fetched while configuring, because libraries/vk names volk.c as a source and it has to exist by then. The archives
# are kept in the download folder shared by every build tree on the machine (DARKRIDE_DOWNLOAD_CACHE, as for
# cmake/externals/spirv-tools-host), so a tree that finds them there configures without a network. Only the files
# named below are unpacked, into this folder's build directory, once per archive hash.
#
# Sets (cache, internal):
#   VULKAN_PINNED_INCLUDE_DIRS   Vulkan-Headers' include folder, volk's folder, the allocator's folder
#   VOLK_PINNED_DIR              volk's folder (volk.h, volk.c)
#   VULKAN_PINNED_VERSION        the three tags, for the log

if (CMAKE_VERSION VERSION_LESS 3.18)
  message(FATAL_ERROR "The Vulkan sources need CMake 3.18 or newer to unpack (this is ${CMAKE_VERSION}).")
endif ()

# Vulkan-Headers at the Vulkan SDK 1.4.363 tag (VK_HEADER_VERSION 363; vulkan_beta.h holds the portability subset)
set(VULKAN_HEADERS_PINNED_TAG "vulkan-sdk-1.4.363.0")
set(VULKAN_HEADERS_PINNED_COMMIT "6802bb4733b63ed5efd3adb308a6c885ef180ea1")
set(VULKAN_HEADERS_PINNED_SHA256 "9044fbb356160e43201dc2094acb44c8a906722a63a35f48fc0f051579db9bb6")
# volk at the matching tag (VOLK_HEADER_VERSION 363)
set(VOLK_PINNED_TAG "vulkan-sdk-1.4.363.0")
set(VOLK_PINNED_COMMIT "54fc0d7a72887cbfc5b030d26897b2b40ac53fb8")
set(VOLK_PINNED_SHA256 "4944450dc3943871a28ce993eaf995309eb29e7000e091309968dba4cd321648")
# the memory allocator 2.3.0, the tag the Mac's pinned vcpkg builds its vulkan-memory-allocator port from: the same
# vk_mem_alloc.h byte for byte (SHA-256 9dde1f49f15ec009d34dcab6c23bcd0556f22dea79af4fd2ddb43b9a3dcdb6b3)
set(VMA_PINNED_TAG "v2.3.0+vs2017")
set(VMA_PINNED_COMMIT "98e8cebec97df8168c5f4019ae504ea536387a81")
set(VMA_PINNED_SHA256 "eef952736444702a3b30fe6443cd2590bb754672cc239c39e8986867a42ad5cb")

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

# Unpacks MEMBERS (paths inside the archive, top folder included) of the archive at URL into DESTINATION, once per
# hash: from DARKRIDE_DOWNLOAD_CACHE when the archive there has the pinned SHA-256, else downloaded into it first.
function(_vulkan_pinned_unpack URL ARCHIVE_NAME SHA256 DESTINATION)
  set(_STAMP "${DESTINATION}.sha256")
  if (EXISTS "${_STAMP}" AND IS_DIRECTORY "${DESTINATION}")
    file(READ "${_STAMP}" _UNPACKED)
    if ("${_UNPACKED}" STREQUAL "${SHA256}")
      return()
    endif ()
  endif ()

  set(_ARCHIVE "${DARKRIDE_DOWNLOAD_CACHE}/${ARCHIVE_NAME}")
  set(_HAVE FALSE)
  if (EXISTS "${_ARCHIVE}")
    file(SHA256 "${_ARCHIVE}" _FOUND_SHA256)
    if ("${_FOUND_SHA256}" STREQUAL "${SHA256}")
      set(_HAVE TRUE)
    else ()
      message(WARNING "${_ARCHIVE} is not the pinned archive (its SHA-256 differs): downloading it again")
      file(REMOVE "${_ARCHIVE}")
    endif ()
  endif ()
  if (NOT _HAVE)
    message(STATUS "Vulkan sources: downloading ${URL}")
    file(MAKE_DIRECTORY "${DARKRIDE_DOWNLOAD_CACHE}")
    file(DOWNLOAD "${URL}" "${_ARCHIVE}.part" TLS_VERIFY ON STATUS _STATUS)
    list(GET _STATUS 0 _STATUS_CODE)
    if (_STATUS_CODE EQUAL 0)
      file(SHA256 "${_ARCHIVE}.part" _FOUND_SHA256)
      if (NOT "${_FOUND_SHA256}" STREQUAL "${SHA256}")
        set(_STATUS "its SHA-256 is ${_FOUND_SHA256}, not the pinned ${SHA256}")
        set(_STATUS_CODE 1)
      endif ()
    endif ()
    if (NOT _STATUS_CODE EQUAL 0)
      file(REMOVE "${_ARCHIVE}.part")
      message(FATAL_ERROR "The Vulkan sources could not be fetched: ${URL} (${_STATUS}). Put ${ARCHIVE_NAME} in "
        "${DARKRIDE_DOWNLOAD_CACHE} (DARKRIDE_DOWNLOAD_CACHE) and configure again.")
    endif ()
    file(RENAME "${_ARCHIVE}.part" "${_ARCHIVE}")
  endif ()

  file(REMOVE_RECURSE "${DESTINATION}")
  file(REMOVE "${_STAMP}")
  file(ARCHIVE_EXTRACT INPUT "${_ARCHIVE}" DESTINATION "${DESTINATION}" PATTERNS ${ARGN})
  file(WRITE "${_STAMP}" "${SHA256}")
endfunction()

set(_DIR "${CMAKE_CURRENT_BINARY_DIR}")

set(_HEADERS_TOP "Vulkan-Headers-${VULKAN_HEADERS_PINNED_COMMIT}")
_vulkan_pinned_unpack(
  "https://github.com/KhronosGroup/Vulkan-Headers/archive/${VULKAN_HEADERS_PINNED_COMMIT}.tar.gz"
  "${_HEADERS_TOP}.tar.gz" "${VULKAN_HEADERS_PINNED_SHA256}" "${_DIR}/headers"
  "${_HEADERS_TOP}/include" "${_HEADERS_TOP}/LICENSE.md")

set(_VOLK_TOP "volk-${VOLK_PINNED_COMMIT}")
_vulkan_pinned_unpack(
  "https://github.com/zeux/volk/archive/${VOLK_PINNED_COMMIT}.tar.gz"
  "${_VOLK_TOP}.tar.gz" "${VOLK_PINNED_SHA256}" "${_DIR}/volk"
  "${_VOLK_TOP}/volk.h" "${_VOLK_TOP}/volk.c" "${_VOLK_TOP}/LICENSE.md")

set(_VMA_TOP "VulkanMemoryAllocator-${VMA_PINNED_COMMIT}")
_vulkan_pinned_unpack(
  "https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/${VMA_PINNED_COMMIT}.tar.gz"
  "${_VMA_TOP}.tar.gz" "${VMA_PINNED_SHA256}" "${_DIR}/vma"
  "${_VMA_TOP}/src/vk_mem_alloc.h" "${_VMA_TOP}/LICENSE.txt")

foreach (_FILE "${_DIR}/headers/${_HEADERS_TOP}/include/vulkan/vulkan.h" "${_DIR}/volk/${_VOLK_TOP}/volk.c"
               "${_DIR}/vma/${_VMA_TOP}/src/vk_mem_alloc.h")
  if (NOT EXISTS "${_FILE}")
    message(FATAL_ERROR "The Vulkan sources are unpacked but ${_FILE} is missing: remove ${_DIR} and configure again.")
  endif ()
endforeach ()

set(VOLK_PINNED_DIR "${_DIR}/volk/${_VOLK_TOP}" CACHE INTERNAL "")
set(VULKAN_PINNED_INCLUDE_DIRS
  "${_DIR}/headers/${_HEADERS_TOP}/include"
  "${VOLK_PINNED_DIR}"
  "${_DIR}/vma/${_VMA_TOP}/src"
  CACHE INTERNAL "")
set(VULKAN_PINNED_VERSION
  "Vulkan-Headers/${VULKAN_HEADERS_PINNED_TAG} volk/${VOLK_PINNED_TAG} VulkanMemoryAllocator/${VMA_PINNED_TAG}"
  CACHE INTERNAL "")
message(STATUS "Vulkan sources (headers and volk.c only, nothing linked): ${VULKAN_PINNED_VERSION}")
