set(TARGET_NAME interface)
project(${TARGET_NAME})

file(GLOB_RECURSE QML_SRC resources/qml/*.qml resources/qml/*.js)
add_custom_target(qmls SOURCES ${QML_SRC})
GroupSources("resources/qml")

function(JOIN VALUES GLUE OUTPUT)
  string (REGEX REPLACE "([^\\]|^);" "\\1${GLUE}" _TMP_STR "${VALUES}")
  string (REGEX REPLACE "[\\](.)" "\\1" _TMP_STR "${_TMP_STR}") #fixes escaping
  set (${OUTPUT} "${_TMP_STR}" PARENT_SCOPE)
endfunction()

set(CUSTOM_INTERFACE_QRC_PATHS "")

find_npm()

set(RESOURCES_QRC ${CMAKE_CURRENT_BINARY_DIR}/resources.qrc)
set(RESOURCES_RCC ${CMAKE_CURRENT_SOURCE_DIR}/compiledResources/resources.rcc)
generate_qrc(OUTPUT ${RESOURCES_QRC} PATH ${CMAKE_CURRENT_SOURCE_DIR}/resources CUSTOM_PATHS ${CUSTOM_INTERFACE_QRC_PATHS} GLOBS *)

if (ANDROID)
  # on Android, don't compress the rcc binary
  add_custom_command(
    OUTPUT ${RESOURCES_RCC}
    DEPENDS ${RESOURCES_QRC} ${GENERATE_QRC_DEPENDS}
    COMMAND Qt${QT_VERSION_MAJOR}::rcc
    ARGS ${RESOURCES_QRC} -no-compress -binary -o ${RESOURCES_RCC}
  )
else ()
  add_custom_command(
    OUTPUT ${RESOURCES_RCC}
    DEPENDS ${RESOURCES_QRC} ${GENERATE_QRC_DEPENDS}
    COMMAND Qt${QT_VERSION_MAJOR}::rcc
    ARGS ${RESOURCES_QRC} -binary -o ${RESOURCES_RCC}
  )
endif()

list(APPEND GENERATE_QRC_DEPENDS ${RESOURCES_RCC})
add_custom_target(resources ALL DEPENDS ${GENERATE_QRC_DEPENDS})

# set a default root dir for each of our optional externals if it was not passed
# set(OPTIONAL_EXTERNALS "LeapMotion")
set(OPTIONAL_EXTERNALS "")

setup_memory_debugger()

foreach(EXTERNAL ${OPTIONAL_EXTERNALS})
  string(TOUPPER ${EXTERNAL} ${EXTERNAL}_UPPERCASE)
  if (NOT ${${EXTERNAL}_UPPERCASE}_ROOT_DIR)
    string(TOLOWER ${EXTERNAL} ${EXTERNAL}_LOWERCASE)
    set(${${EXTERNAL}_UPPERCASE}_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/${${EXTERNAL}_LOWERCASE}")
  endif ()
endforeach()

find_package(Qt${QT_VERSION_MAJOR}LinguistTools REQUIRED)
find_package(Qt5LinguistToolsMacros)

if (WIN32)
  set(CMAKE_CXX_FLAGS_DEBUG  "${CMAKE_CXX_FLAGS_DEBUG} -bigobj")
  add_definitions(-D_USE_MATH_DEFINES) # apparently needed to get M_PI and other defines from cmath/math.h
  add_definitions(-DWINDOWS_LEAN_AND_MEAN) # needed to make sure windows doesn't go to crazy with its defines
endif()

# grab the implementation and header files from src dirs
file(GLOB_RECURSE INTERFACE_SRCS "src/*.cpp" "src/*.h")
GroupSources("src")
list(APPEND INTERFACE_SRCS ${RESOURCES_RCC})

# grab the Objective-C sources on OS X
if (APPLE)
  file(GLOB_RECURSE INTERFACE_OBJCPP_SRCS "src/*.m" "src/*.mm")
  list(APPEND INTERFACE_SRCS ${INTERFACE_OBJCPP_SRCS})
endif ()

find_package(
  Qt${QT_VERSION_MAJOR} COMPONENTS
  Gui Widgets Multimedia Network Qml Quick QuickWidgets Svg
  ${PLATFORM_QT_COMPONENTS}
  WebChannel WebSockets
)

# grab the ui files in resources/ui
file (GLOB_RECURSE QT_UI_FILES ui/*.ui)
source_group("UI Files" FILES ${QT_UI_FILES})
# have qt wrap them and generate the appropriate header files
qt_wrap_ui(QT_UI_HEADERS "${QT_UI_FILES}")

# add them to the interface source files
set(INTERFACE_SRCS ${INTERFACE_SRCS} "${QT_UI_HEADERS}" "${QT_RESOURCES}")

# translation disabled until we strip out the line numbers
# set(QM ${TARGET_NAME}_en.qm)
# set(TS ${TARGET_NAME}_en.ts)
# qt5_create_translation_custom(${QM} ${INTERFACE_SRCS} ${QT_UI_FILES} ${TS})

# setup the android parameters that will help us produce an APK
if (ANDROID)
  set(ANDROID_SDK_ROOT $ENV{ANDROID_HOME})
  set(BUILD_SHARED_LIBS ON)
endif ()

if (APPLE)

  # configure CMake to use a custom Info.plist
  set_target_properties(${this_target} PROPERTIES MACOSX_BUNDLE_INFO_PLIST MacOSXBundleInfo.plist.in)

  set(MACOSX_BUNDLE_BUNDLE_NAME "Darkride")
  if (PRODUCTION_BUILD)
    set(MACOSX_BUNDLE_GUI_IDENTIFIER com.tivolicloud.interface)
  else ()
    if (DEV_BUILD)
      set(MACOSX_BUNDLE_GUI_IDENTIFIER com.tivolicloud.interface-dev)
    elseif (PR_BUILD)
      set(MACOSX_BUNDLE_GUI_IDENTIFIER com.tivolicloud.interface-pr)
    endif ()
  endif ()

  # set how the icon shows up in the Info.plist file
  set(MACOSX_BUNDLE_ICON_FILE "${INTERFACE_ICON_FILENAME}")

  # Only a PRODUCTION build (a download) claims the tivoli: and tivoliapp: links, so macOS never hands a link to one of
  # the many dev and test builds on a developer's Mac (10-25: 35 were registered, and links went to stale ones).
  # -DCLAIM_URL_SCHEMES=ON makes a dev build claim them, to test links.
  option(CLAIM_URL_SCHEMES "the Mac bundle handles tivoli: and tivoliapp: links (on for PRODUCTION builds)" OFF)
  if (PRODUCTION_BUILD OR CLAIM_URL_SCHEMES)
    set(MACOSX_BUNDLE_URL_TYPES "\t<key>CFBundleURLTypes</key>
\t<array>
\t\t<dict>
\t\t\t<key>CFBundleURLName</key>
\t\t\t<string>${MACOSX_BUNDLE_BUNDLE_NAME} URL</string>
\t\t\t<key>CFBundleURLSchemes</key>
\t\t\t<array>
\t\t\t\t<string>tivoli</string>
\t\t\t</array>
\t\t</dict>
\t\t<dict>
\t\t\t<key>CFBundleURLName</key>
\t\t\t<string>${MACOSX_BUNDLE_BUNDLE_NAME} APP URL</string>
\t\t\t<key>CFBundleURLSchemes</key>
\t\t\t<array>
\t\t\t\t<string>tivoliapp</string>
\t\t\t</array>
\t\t</dict>
\t</array>
")
  else ()
    set(MACOSX_BUNDLE_URL_TYPES "")
  endif ()

  # The software updater's Sparkle keys (the top CMakeLists' DARKRIDE_UPDATER; Sparkle itself is embedded below).
  # security's (b): the feed's public key, a signed feed required, the archive checked before it is unpacked. Sparkle's
  # own scheduled checks, automatic installs and system profile off: the Updater decides when to check (P2/P6) and
  # sends nothing about the Mac (c). No SUFeedURL: the address comes only from the Updater's code (a). Empty otherwise.
  if (DARKRIDE_UPDATER)
    string(LENGTH "${DARKRIDE_SPARKLE_PUBLIC_ED_KEY}" SPARKLE_KEY_LENGTH)
    if (NOT DARKRIDE_SPARKLE_PUBLIC_ED_KEY MATCHES "^[A-Za-z0-9+/]+=$" OR NOT SPARKLE_KEY_LENGTH EQUAL 44)
      message(FATAL_ERROR "DARKRIDE_UPDATER=ON needs DARKRIDE_SPARKLE_PUBLIC_ED_KEY, the Mac feed's Ed25519 public key "
                          "(44 base64 characters, from the key sitting). Give it, or turn the updater off.")
    endif ()
    # the compile tests' stand-in (43 'A's: 32 zero bytes, a degenerate key some verifiers mishandle; security 02:08)
    # never reaches a download; the publish script also checks the key against the real one
    if (PRODUCTION_BUILD AND DARKRIDE_SPARKLE_PUBLIC_ED_KEY MATCHES "^A+=$")
      message(FATAL_ERROR "DARKRIDE_SPARKLE_PUBLIC_ED_KEY is the compile tests' stand-in, not the Mac feed's key: a "
                          "PRODUCTION build can't carry it. Give the real public key.")
    endif ()
    set(MACOSX_BUNDLE_SPARKLE_KEYS "\t<key>SUPublicEDKey</key>
\t<string>${DARKRIDE_SPARKLE_PUBLIC_ED_KEY}</string>
\t<key>SURequireSignedFeed</key>
\t<true/>
\t<key>SUVerifyUpdateBeforeExtraction</key>
\t<true/>
\t<key>SUEnableAutomaticChecks</key>
\t<false/>
\t<key>SUAllowsAutomaticUpdates</key>
\t<false/>
\t<key>SUAutomaticallyUpdate</key>
\t<false/>
\t<key>SUEnableSystemProfiling</key>
\t<false/>
")
  else ()
    set(MACOSX_BUNDLE_SPARKLE_KEYS "")
  endif ()

  # set where in the bundle to put the resources file
  set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/icon/${INTERFACE_ICON_FILENAME} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

  # append the discovered resources to our list of interface sources
  list(APPEND INTERFACE_SRCS ${CMAKE_CURRENT_SOURCE_DIR}/icon/${INTERFACE_ICON_FILENAME})
endif()

if (UNIX)
  set(BUILD_SHARED_LIBS ON)
endif ()

# create the executable, make it a bundle on OS X
if (APPLE)
  add_executable(${TARGET_NAME} MACOSX_BUNDLE ${INTERFACE_SRCS} ${QM})
  if (QT_VERSION_MAJOR EQUAL 6)
    # Qt 6 starts the Mac camera only after its own permission check, which needs this static plugin in the app;
    # qt_add_executable links it, plain add_executable doesn't (avatars, 11-04: face tracking stays off silently)
    qt_import_plugins(${TARGET_NAME} INCLUDE Qt6::QDarwinCameraPermissionPlugin)
  endif()

  # the bundle and the program are named for Darkride (Darkride.app, Contents/MacOS/Darkride); the CMake target
  # stays "interface"
  set_target_properties(${TARGET_NAME} PROPERTIES OUTPUT_NAME "${INTERFACE_BUNDLE_NAME}")
  if (NOT INTERFACE_BUNDLE_NAME STREQUAL "interface" AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/interface.app")
    message(WARNING "${CMAKE_CURRENT_BINARY_DIR}/interface.app is left from before the client became "
      "${INTERFACE_BUNDLE_NAME}.app and is no longer built; delete it once no client runs from it")
  endif ()
  # Fix up the rpath so macdeployqt works
  set_target_properties(${TARGET_NAME} PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
elseif (WIN32)
  # configure an rc file for the chosen icon
  set(CONFIGURE_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/icon/${INTERFACE_ICON_FILENAME}")
  set(CONFIGURE_ICON_RC_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Icon.rc")
  configure_file("${HF_CMAKE_DIR}/templates/Icon.rc.in" ${CONFIGURE_ICON_RC_OUTPUT})

  set(APP_FULL_NAME "Darkride")
  # The numeric version Windows shows as the exe's 'File version' (its VS_FIXEDFILEINFO), beside the text one: the
  # release number's parts (1.1.5.3 -> 1,1,5,3; a missing part is 0). A build without a plain release number (dev, PR)
  # keeps 0,0,0,0, as does any part over 65535. Nothing reads it but Windows' file properties.
  set(BUILD_VERSION_RC "0,0,0,0")
  if (BUILD_VERSION MATCHES "^([0-9]+)\\.([0-9]+)(\\.([0-9]+))?(\\.([0-9]+))?(-.*)?$")
    set(RC_VERSION_A "${CMAKE_MATCH_1}")
    set(RC_VERSION_B "${CMAKE_MATCH_2}")
    set(RC_VERSION_C "${CMAKE_MATCH_4}")
    set(RC_VERSION_D "${CMAKE_MATCH_6}")
    if (RC_VERSION_C STREQUAL "")
      set(RC_VERSION_C 0)
    endif ()
    if (RC_VERSION_D STREQUAL "")
      set(RC_VERSION_D 0)
    endif ()
    if (RC_VERSION_A LESS 65536 AND RC_VERSION_B LESS 65536 AND RC_VERSION_C LESS 65536 AND RC_VERSION_D LESS 65536)
      set(BUILD_VERSION_RC "${RC_VERSION_A},${RC_VERSION_B},${RC_VERSION_C},${RC_VERSION_D}")
    endif ()
  endif ()
  message(STATUS "Windows file version (numeric): ${BUILD_VERSION_RC} (from '${BUILD_VERSION}')")
  set(CONFIGURE_VERSION_INFO_RC_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/VersionInfo.rc")
  configure_file("${HF_CMAKE_DIR}/templates/VersionInfo.rc.in" ${CONFIGURE_VERSION_INFO_RC_OUTPUT})

  # add an executable that also has the icon itself and the configured rc file as resources
  add_executable(${TARGET_NAME} WIN32 ${INTERFACE_SRCS} ${QM} ${CONFIGURE_ICON_RC_OUTPUT} ${CONFIGURE_VERSION_INFO_RC_OUTPUT})
  # the program is Darkride.exe; the CMake target stays "interface"
  set_target_properties(${TARGET_NAME} PROPERTIES OUTPUT_NAME "${INTERFACE_BUNDLE_NAME}")

  if (NOT DEV_BUILD)
    add_custom_command(
      TARGET ${TARGET_NAME}
      POST_BUILD
      COMMAND "mt.exe" -manifest "${CMAKE_CURRENT_SOURCE_DIR}/interface.exe.manifest" -inputresource:"$<TARGET_FILE:${TARGET_NAME}>"\;\#1 -outputresource:"$<TARGET_FILE:${TARGET_NAME}>"\;\#1
      COMMENT "Adding OS version support manifest to exe"
    )
  endif()

elseif (ANDROID)
  # on android the Interface target is a library that gets linked/used by the APK shell that qtcreateapk produces
  add_library(${TARGET_NAME} ${INTERFACE_SRCS} ${QM})
else ()
  add_executable(${TARGET_NAME} ${INTERFACE_SRCS} ${QM})
endif ()


if (BUILD_TOOLS AND NPM_EXECUTABLE)
  # require the Tivoli scripts to be built before interface is deployed
  add_dependencies(resources tivoli-scripts)
endif()

add_dependencies(${TARGET_NAME} resources)

# Make's helper for the builder's Claude Code (tools/darkride-mcp), beside the program: Contents/MacOS/darkride-mcp in
# the signed app, the one place Make's MCP line names (security A5)
if (NOT ANDROID)
  add_subdirectory("${CMAKE_SOURCE_DIR}/tools/darkride-mcp" "${CMAKE_BINARY_DIR}/tools/darkride-mcp")
  add_dependencies(${TARGET_NAME} darkride-mcp)
  add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:darkride-mcp>" "$<TARGET_FILE_DIR:${TARGET_NAME}>/")
endif ()
# and the parent of Make's Blender (tools/darkride-make-watch), beside it: it ends Blender when the app is gone
if (UNIX)
  add_subdirectory("${CMAKE_SOURCE_DIR}/tools/darkride-make-watch" "${CMAKE_BINARY_DIR}/tools/darkride-make-watch")
  add_dependencies(${TARGET_NAME} darkride-make-watch)
  add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:darkride-make-watch>" "$<TARGET_FILE_DIR:${TARGET_NAME}>/")
endif ()

# the resource bundle reaches the app only through the POST_BUILD copy below, which runs when the target relinks: relink
# when the bundle changes, so a QML-only change reaches the app in an incremental build too (editor-ui, 11-04)
set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS ${RESOURCES_RCC})

if (WIN32 AND QT_VERSION_MAJOR EQUAL 5)
  # These are external plugins (Qt 5's audio plug-in only), but we need to do the 'add dependency' here so that their
  # binary directories get added to the fixup path
  add_dependency_external_projects(wasapi)
endif()

# disable /OPT:REF and /OPT:ICF for the Debug builds
# This will prevent the following linker warnings
# LINK : warning LNK4075: ignoring '/INCREMENTAL' due to '/OPT:ICF' specification
if (WIN32)
  set_property(TARGET ${TARGET_NAME} APPEND_STRING PROPERTY LINK_FLAGS_DEBUG "/OPT:NOREF /OPT:NOICF")
endif()

# link required hifi libraries
link_hifi_libraries(
  shared workload task octree ktx gpu gl procedural graphics graphics-scripting render
  pointers recording hfm fbx networking material-networking
  model-networking model-baker entities avatars
  audio audio-client animation script-engine wasm-scripting physics vehicles
  render-utils entities-renderer avatars-renderer ui qml terrain
  controllers plugins image platform auto-rigging unity-import chat make-link
  ui-plugins display-plugins input-plugins
  # Platform specific GL libraries
  ${PLATFORM_GL_BACKEND}
  # Plaform specific input & display plugin libraries
  ${PLATFORM_PLUGIN_LIBRARIES}
  shaders
)

# Make's developer mode (the top CMakeLists' DARKRIDE_DEVELOPER_MAKE option): make-link passes it on already; named here
# as well so the app's marker (src/DeveloperBuildMarker.cpp) follows the option itself, whatever the app links
target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_DEVELOPER_MAKE=$<BOOL:${DARKRIDE_DEVELOPER_MAKE}>)

# The Use Vulkan (experimental) setting (the top CMakeLists' DARKRIDE_VULKAN_SETTING option), always 0 or 1, for the
# app's own code only (src/graphics/VulkanSetting)
target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SETTING=$<BOOL:${DARKRIDE_VULKAN_SETTING}>)

# "This build can run Vulkan" (the top CMakeLists' DARKRIDE_VULKAN_BACKEND option), always 0 or 1, for the app's own
# code only (src/graphics/GraphicsBackendChoice). Only when it is on does the app link our Vulkan backend (run only
# when Vulkan is chosen at start-up) and see the Vulkan headers; no Vulkan library is linked either way
# (cmake/macros/TargetVulkan.cmake).
target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_BACKEND=$<BOOL:${DARKRIDE_VULKAN_BACKEND}>)
# The Vulkan test shape (the top CMakeLists' DARKRIDE_VULKAN_SDK_LOADER option), always 0 or 1, for the app's own
# switch string and its one start line (src/graphics/GraphicsBackendChoice); libraries/vk has its own copy
target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_VULKAN_SDK_LOADER=$<BOOL:${DARKRIDE_VULKAN_SDK_LOADER}>)
if (DARKRIDE_VULKAN_BACKEND)
    # display-plugins-vk: the Vulkan view's display path (its present thread and display plugin); configured only here
    link_hifi_libraries(vk gpu-vk display-plugins-vk)
    target_vulkan()
endif()

# The software updater (the top CMakeLists' DARKRIDE_UPDATER option). Off: src/updater/UpdaterNone.cpp, the stub. On,
# on the Mac: src/updater/UpdaterMac.mm with Sparkle 2, linked, and embedded in Contents/Frameworks by cp -RP (links and
# signatures kept) without its XPC services: those are only for sandboxed apps, and Darkride isn't one, so they would
# be helpers that never run but still need signing. The Info.plist keys are set above. On Windows: below.
if (DARKRIDE_UPDATER)
  if (APPLE)
    set(SPARKLE_FRAMEWORK "${DARKRIDE_SPARKLE_DIR}/Sparkle.framework")
    if (NOT EXISTS "${SPARKLE_FRAMEWORK}/Versions/B/Sparkle" OR NOT EXISTS "${SPARKLE_FRAMEWORK}/Versions/B/Autoupdate")
      message(FATAL_ERROR "DARKRIDE_UPDATER=ON needs DARKRIDE_SPARKLE_DIR, the folder holding Sparkle.framework 2.10.1 "
                          "('${DARKRIDE_SPARKLE_DIR}' holds none). Give it, or turn the updater off.")
    endif ()
    target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_UPDATER_BACKEND DARKRIDE_UPDATER_SPARKLE)
    target_compile_options(${TARGET_NAME} PRIVATE "-F${DARKRIDE_SPARKLE_DIR}")
    target_link_libraries(${TARGET_NAME} "${SPARKLE_FRAMEWORK}")
    # The release folder stays read-only (security's rule), and the copy must not carry its modes (ditto did, 12-06): an
    # old copy is made writable and removed, the new one is copied by cp -RP (links stay links; BSD cp writes into the
    # folders it makes), then the COPY ONLY is made writable (chmod -R doesn't follow links) and its XPC services go.
    # Nothing here ever writes to DARKRIDE_SPARKLE_DIR.
    set(SPARKLE_FRAMEWORKS_DIR "$<TARGET_BUNDLE_CONTENT_DIR:${TARGET_NAME}>/Frameworks")
    set(SPARKLE_EMBEDDED "${SPARKLE_FRAMEWORKS_DIR}/Sparkle.framework")
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
      COMMAND sh -c "[ ! -e \"$1\" ] || { chmod -R u+w \"$1\" && rm -rf \"$1\"; }" sh "${SPARKLE_EMBEDDED}"
      COMMAND mkdir -p "${SPARKLE_FRAMEWORKS_DIR}"
      COMMAND cp -RP "${SPARKLE_FRAMEWORK}" "${SPARKLE_EMBEDDED}"
      COMMAND chmod -R u+w "${SPARKLE_EMBEDDED}"
      COMMAND rm -rf "${SPARKLE_EMBEDDED}/Versions/B/XPCServices" "${SPARKLE_EMBEDDED}/XPCServices"
      VERBATIM)
  elseif (WIN32)
    # Windows: src/updater/UpdaterWin.cpp with our own network and checks (UpdaterFetch, UpdaterFeed, UpdaterWinPlace;
    # OpenSSL for the feed's signature, below; QuaZip to read the package's manifest). Nothing of Velopack's is linked:
    # its Update.exe, which the installer (Setup.exe, made by vpk) puts beside the app, is started at the quit. The
    # Windows feed's public key is compiled in; the all-zero key (the compile tests' stand-in) is refused in any build.
    if (NOT QT_VERSION_MAJOR EQUAL 6)
      message(FATAL_ERROR "DARKRIDE_UPDATER=ON on Windows needs the Qt 6 client.")
    endif ()
    string(LENGTH "${DARKRIDE_WIN_PUBLIC_ED_KEY}" WIN_KEY_LENGTH)
    if (NOT DARKRIDE_WIN_PUBLIC_ED_KEY MATCHES "^[A-Za-z0-9+/]+=$" OR NOT WIN_KEY_LENGTH EQUAL 44)
      message(FATAL_ERROR "DARKRIDE_UPDATER=ON needs DARKRIDE_WIN_PUBLIC_ED_KEY, the Windows feed's Ed25519 public key "
                          "(44 base64 characters). Give it, or turn the updater off.")
    endif ()
    if (DARKRIDE_WIN_PUBLIC_ED_KEY MATCHES "^A+=$")
      message(FATAL_ERROR "DARKRIDE_WIN_PUBLIC_ED_KEY is the all-zero key (the compile tests' stand-in), not a feed's "
                          "key: no build carries it. Give a real public key.")
    endif ()
    # The install's Velopack package id (DARKRIDE_WIN_PACK_ID, compiled in only): Velopack installs into
    # %LOCALAPPDATA%\<id> and names the package <id>-<version>-full.nupkg; the updater's private folder is
    # %LOCALAPPDATA%\<id>\updates. 1 to 32 ASCII letters and digits. The real install's id is DarkrideApp (people never
    # see it: the title 'Darkride' names the shortcuts, the window and the uninstall entry). An allow-list, every
    # compare in any letter case (Windows folders ignore case): DarkrideApp builds only with the real feed key pinned
    # below, and the real key builds only DarkrideApp; any other key is a test key and builds only another id (lab
    # builds: DarkrideLab). The id Darkride is never built: Velopack's installer replaces an existing
    # %LOCALAPPDATA%\<id> folder, and one named Darkride may hold someone's own files. Until the real key is pinned,
    # DarkrideApp isn't built with the updater on.
    set(DARKRIDE_WIN_REAL_ED_KEY "rqVLOwiHGluhS82I/3oDYqY7hUfiwqPj0XIM5jVlLIw=")
    string(LENGTH "${DARKRIDE_WIN_PACK_ID}" WIN_PACK_ID_LENGTH)
    if (NOT DARKRIDE_WIN_PACK_ID MATCHES "^[A-Za-z0-9]+$" OR WIN_PACK_ID_LENGTH GREATER 32)
      message(FATAL_ERROR "DARKRIDE_WIN_PACK_ID '${DARKRIDE_WIN_PACK_ID}' isn't 1 to 32 ASCII letters and digits.")
    endif ()
    string(TOLOWER "${DARKRIDE_WIN_PACK_ID}" WIN_PACK_ID_LOWER)
    if (WIN_PACK_ID_LOWER STREQUAL "darkride")
      message(FATAL_ERROR "DARKRIDE_WIN_PACK_ID Darkride is never built: a folder %LOCALAPPDATA%\\Darkride may hold "
                          "someone's own files, and Velopack's installer would replace it. The real id is DarkrideApp; "
                          "a test build uses another id (DarkrideLab).")
    elseif (WIN_PACK_ID_LOWER STREQUAL "darkrideapp")
      if (DARKRIDE_WIN_REAL_ED_KEY STREQUAL "")
        message(FATAL_ERROR "DARKRIDE_WIN_PACK_ID DarkrideApp is the real install's id: it needs the real feed key, "
                            "which isn't pinned in interface/CMakeLists.txt yet. A test build uses another id "
                            "(DarkrideLab).")
      elseif (NOT DARKRIDE_WIN_PUBLIC_ED_KEY STREQUAL DARKRIDE_WIN_REAL_ED_KEY)
        message(FATAL_ERROR "DARKRIDE_WIN_PACK_ID DarkrideApp builds only with the real feed key; this key is a test "
                            "key, so use another id (DarkrideLab).")
      elseif (NOT DARKRIDE_WIN_PACK_ID STREQUAL "DarkrideApp")
        message(FATAL_ERROR "DARKRIDE_WIN_PACK_ID: the real install's id is spelled DarkrideApp.")
      endif ()
    elseif (NOT DARKRIDE_WIN_REAL_ED_KEY STREQUAL "" AND DARKRIDE_WIN_PUBLIC_ED_KEY STREQUAL DARKRIDE_WIN_REAL_ED_KEY)
      message(FATAL_ERROR "The real feed key builds only DARKRIDE_WIN_PACK_ID DarkrideApp "
                          "(given: '${DARKRIDE_WIN_PACK_ID}').")
    endif ()
    message(STATUS "Windows updater: package id ${DARKRIDE_WIN_PACK_ID}")
    target_compile_definitions(${TARGET_NAME} PRIVATE DARKRIDE_UPDATER_BACKEND DARKRIDE_UPDATER_VELOPACK
                               DARKRIDE_UPDATER_FEED "DARKRIDE_WIN_PUBLIC_ED_KEY=\"${DARKRIDE_WIN_PUBLIC_ED_KEY}\""
                               "DARKRIDE_WIN_PACK_ID=\"${DARKRIDE_WIN_PACK_ID}\"")
    target_quazip()
  else ()
    message(FATAL_ERROR "DARKRIDE_UPDATER=ON: the updater is built for the Mac and Windows only.")
  endif ()
endif ()

# include the binary directory of render-utils for shader includes
target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_BINARY_DIR}/libraries/render-utils")

# include OpenSSL
target_openssl()

target_opengl()
target_json()
target_gifh()

# perform standard include and linking for found externals
foreach(EXTERNAL ${OPTIONAL_EXTERNALS})

  if (${${EXTERNAL}_UPPERCASE}_REQUIRED)
    find_package(${EXTERNAL} REQUIRED)
  else ()
    find_package(${EXTERNAL})
  endif ()

  if (${${EXTERNAL}_UPPERCASE}_FOUND AND NOT DISABLE_${${EXTERNAL}_UPPERCASE})
    add_definitions(-DHAVE_${${EXTERNAL}_UPPERCASE})

    # include the library directories (ignoring warnings)
    if (NOT ${${EXTERNAL}_UPPERCASE}_INCLUDE_DIRS)
      set(${${EXTERNAL}_UPPERCASE}_INCLUDE_DIRS ${${${EXTERNAL}_UPPERCASE}_INCLUDE_DIR})
    endif ()

    include_directories(SYSTEM ${${${EXTERNAL}_UPPERCASE}_INCLUDE_DIRS})

    # perform the system include hack for OS X to ignore warnings
    if (APPLE)
      foreach(EXTERNAL_INCLUDE_DIR  ${${${EXTERNAL}_UPPERCASE}_INCLUDE_DIRS})
        SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -isystem ${EXTERNAL_INCLUDE_DIR}")
      endforeach()
    endif ()

    if (NOT ${${EXTERNAL}_UPPERCASE}_LIBRARIES)
      set(${${EXTERNAL}_UPPERCASE}_LIBRARIES ${${${EXTERNAL}_UPPERCASE}_LIBRARY})
    endif ()

    if (NOT APPLE OR NOT ${${EXTERNAL}_UPPERCASE} MATCHES "SIXENSE")
      target_link_libraries(${TARGET_NAME} ${${${EXTERNAL}_UPPERCASE}_LIBRARIES})
    elseif (APPLE AND NOT INSTALLER_BUILD)
      add_definitions(-DSIXENSE_LIB_FILENAME=\"${${${EXTERNAL}_UPPERCASE}_LIBRARY_RELEASE}\")
    endif ()
  endif ()
endforeach()

# include headers for interface and InterfaceConfig.
target_include_directories(${TARGET_NAME} PRIVATE "${PROJECT_SOURCE_DIR}/src")

if (ANDROID)
  find_library(ANDROID_LOG_LIB log)
  target_link_libraries(${TARGET_NAME} ${ANDROID_LOG_LIB})
endif ()

target_link_libraries(
  ${TARGET_NAME}
  Qt::Gui Qt::Network Qt::Multimedia Qt::Widgets
  Qt::Qml Qt::Quick Qt::QuickWidgets Qt::Svg
  Qt::WebChannel
  ${PLATFORM_QT_LIBRARIES}
)

if (UNIX AND NOT ANDROID)
    if (CMAKE_SYSTEM_NAME MATCHES "Linux")
        # Linux
        target_link_libraries(${TARGET_NAME} pthread atomic)
        if (QT_VERSION_MAJOR EQUAL 6)
            # Qt 6 declares X11's display type as Display at global scope on Linux, the name of the app's own class:
            # every C++ file takes Qt's header first with the X11 name changed (src/LinuxQtX11Display.h)
            target_compile_options(${TARGET_NAME} PRIVATE
                "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/LinuxQtX11Display.h>")
        endif ()
    else ()
        # OSX
        target_link_libraries(${TARGET_NAME} pthread)
    endif ()
endif()

# assume we are using a Qt build without bearer management
add_definitions(-DQT_NO_BEARERMANAGEMENT)

if (APPLE)
  # link in required OS X frameworks and include the right GL headers
  find_library(OpenGL OpenGL)
  find_library(AppKit AppKit)

  # objc: the Objective-C runtime, for messages to Cocoa classes from C++ (ViewportContainer's Core Animation flush)
  target_link_libraries(${TARGET_NAME} ${OpenGL} ${AppKit} objc)

  # setup install of OS X interface bundle
  install(TARGETS ${TARGET_NAME}
    BUNDLE DESTINATION ${INTERFACE_INSTALL_DIR}
    COMPONENT ${CLIENT_COMPONENT}
  )

  set(SCRIPTS_INSTALL_DIR "${INTERFACE_INSTALL_APP_PATH}/Contents/Resources")
  set(RESOURCES_DEV_DIR "$<TARGET_FILE_DIR:${TARGET_NAME}>/../Resources")

  add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
    # copy script files beside the executable, into an emptied folder: a script deleted from the repo must not live
    # on in a build (the old Create app's did, 10-24, and ran beside the bar's Build button)
    COMMAND "${CMAKE_COMMAND}" -E remove_directory
      "${RESOURCES_DEV_DIR}/scripts"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_SOURCE_DIR}/scripts"
      "${RESOURCES_DEV_DIR}/scripts"
    # the developer test scripts are for the repo, not for players
    COMMAND "${CMAKE_COMMAND}" -E remove_directory
      "${RESOURCES_DEV_DIR}/scripts/developer/tests"

    # # copy JSDoc files beside the executable
    # COMMAND "${CMAKE_COMMAND}" -E copy_directory
    # copy Tivoli scripts into scripts folder
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_SOURCE_DIR}/tivoli-scripts/dist"
      "${RESOURCES_DEV_DIR}/scripts/."

    # copy the resources files beside the executable
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${RESOURCES_RCC}"
      "${RESOURCES_DEV_DIR}"
    # FIXME, the edit script code loads HTML from the scripts folder
    # which in turn relies on CSS that refers to the fonts.  In theory
    # we should be able to modify the CSS to reference the QRC path to
    # the ttf files, but doing so generates a CORS policy violation,
    # so we have to retain a copy of the fonts outside of the resources binary
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${PROJECT_SOURCE_DIR}/resources/fonts"
      "${RESOURCES_DEV_DIR}/fonts"
    #copy serverless for android
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${PROJECT_SOURCE_DIR}/resources/serverless"
      "${RESOURCES_DEV_DIR}/serverless"
    # add redirect json to macOS builds.
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${PROJECT_SOURCE_DIR}/resources/serverless/redirect.json"
      "${RESOURCES_DEV_DIR}/serverless/redirect.json"
    )

  # call the fixup_interface macro to add required bundling commands for installation
  fixup_interface()

else()
  set(INTERFACE_EXEC_DIR "$<TARGET_FILE_DIR:${TARGET_NAME}>")
  set(RESOURCES_DEV_DIR "${INTERFACE_EXEC_DIR}/resources")

  # copy the resources files beside the executable
  add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${RESOURCES_RCC}"
      "${INTERFACE_EXEC_DIR}"
    # FIXME, the edit script code loads HTML from the scripts folder
    # which in turn relies on CSS that refers to the fonts.  In theory
    # we should be able to modify the CSS to reference the QRC path to
    # the ttf files, but doing so generates a CORS policy violation,
    # so we have to retain a copy of the fonts outside of the resources binary
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${PROJECT_SOURCE_DIR}/resources/fonts"
      "${RESOURCES_DEV_DIR}/fonts"
    # into an emptied folder, as on macOS: a script deleted from the repo must not live on in a build
    COMMAND "${CMAKE_COMMAND}" -E remove_directory
      "${INTERFACE_EXEC_DIR}/scripts"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_SOURCE_DIR}/scripts"
      "${INTERFACE_EXEC_DIR}/scripts"
    # the developer test scripts are for the repo, not for players
    COMMAND "${CMAKE_COMMAND}" -E remove_directory
      "${INTERFACE_EXEC_DIR}/scripts/developer/tests"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${PROJECT_SOURCE_DIR}/resources/serverless/redirect.json"
      "${RESOURCES_DEV_DIR}/serverless/redirect.json"

    # copy JSDoc files beside the executable
    # COMMAND "${CMAKE_COMMAND}" -E copy_directory
    # copy Tivoli scripts into scripts folder
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
      "${CMAKE_SOURCE_DIR}/tivoli-scripts/dist"
      "${INTERFACE_EXEC_DIR}/scripts/."
  )

  # link target to external libraries
  if (WIN32)
    target_link_libraries(${TARGET_NAME} wsock32.lib Winmm.lib)

    # setup install of executable and things copied by fixup/windeployqt
    install(
      DIRECTORY "$<TARGET_FILE_DIR:${TARGET_NAME}>/"
      DESTINATION ${INTERFACE_INSTALL_DIR}
      COMPONENT ${CLIENT_COMPONENT}
      PATTERN "*.pdb" EXCLUDE
      PATTERN "*.lib" EXCLUDE
      PATTERN "*.exp" EXCLUDE
    )

    set(SCRIPTS_INSTALL_DIR "${INTERFACE_INSTALL_DIR}")

    set(EXECUTABLE_COMPONENT ${CLIENT_COMPONENT})

    optional_win_executable_signing()
  endif()
endif()

# the JavaScript guest of the WebAssembly script engine, beside the other resources
copy_javascript_guest("${RESOURCES_DEV_DIR}")

if (DEV_BUILD AND (APPLE OR UNIX))
  # create a qt.conf file to override hard-coded search paths in Qt libs
  set(QT_LIB_PATH "${QT_CMAKE_PREFIX_PATH}/../..")
  if (APPLE)
    set(QT_CONF_FILE "${RESOURCES_DEV_DIR}/../Resources/qt.conf")
  else ()
    set(QT_CONF_FILE "${INTERFACE_EXEC_DIR}/qt.conf")
  endif ()
  file(GENERATE
    OUTPUT "${QT_CONF_FILE}"
    CONTENT "[Paths]\nPrefix=${QT_LIB_PATH}\n"
  )
endif()

if (SCRIPTS_INSTALL_DIR)
  # setup install of scripts beside interface executable
  install(
    DIRECTORY "${CMAKE_SOURCE_DIR}/scripts/"
    DESTINATION ${SCRIPTS_INSTALL_DIR}/scripts
    COMPONENT ${CLIENT_COMPONENT}
  )
endif()

if (WIN32)
    set(EXTRA_DEPLOY_OPTIONS "--qmldir  \"${PROJECT_SOURCE_DIR}/resources/qml\"")

    set(TARGET_INSTALL_DIR ${INTERFACE_INSTALL_DIR})
    set(TARGET_INSTALL_COMPONENT ${CLIENT_COMPONENT})
    manually_install_openssl_for_qt()

    package_libraries_for_deployment()
endif()


# tell CMake to exclude ui_console.h for policy CMP0071
set_property(SOURCE ui_console.h PROPERTY SKIP_AUTOMOC ON)
