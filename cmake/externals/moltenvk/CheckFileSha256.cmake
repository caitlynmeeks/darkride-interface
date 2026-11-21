#
#  CheckFileSha256.cmake
#  cmake/externals/moltenvk
#
#  Created by release on 2026-11-21.
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#
# cmake -DFILE=<path> -DSHA256=<64 hex> -P CheckFileSha256.cmake: fails (and removes FILE) unless FILE's SHA-256 is
# SHA256. The build step after MoltenVK's copy into the app (cmake/macros/TargetMoltenVK.cmake): an app never keeps
# a driver file that isn't the pinned one, and the next build copies it again.

if (NOT DEFINED FILE OR NOT DEFINED SHA256)
    message(FATAL_ERROR "CheckFileSha256.cmake needs -DFILE=<path> and -DSHA256=<64 hex>")
endif ()
if (NOT EXISTS "${FILE}")
    message(FATAL_ERROR "No file at ${FILE}: the copy before this check made none")
endif ()
file(SHA256 "${FILE}" _FOUND)
if (NOT _FOUND STREQUAL SHA256)
    file(REMOVE "${FILE}")
    message(FATAL_ERROR "${FILE} isn't the pinned file (SHA-256 ${_FOUND}, the pin is ${SHA256}); removed, so the "
                        "app holds none. A new file is a new pin in cmake/macros/TargetMoltenVK.cmake.")
endif ()
