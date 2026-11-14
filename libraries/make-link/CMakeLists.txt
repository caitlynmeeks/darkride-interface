#
#  make-link: Make's link to the builder's own Claude Code (the MCP server on a user-only socket, the tool list and
#  its checks) and the Blender sandbox. The app sets the tools' handlers.
#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#

set(TARGET_NAME make-link)
setup_hifi_library(Network Gui)
# sanitizeText (MakeText::plain), the one rule for showing another computer's text
link_hifi_libraries(shared)
# Make's developer mode (the top CMakeLists' DARKRIDE_DEVELOPER_MAKE option): always defined, 0 or 1, for make-link and
# everything that links it (the app, the tests), so `#if DARKRIDE_DEVELOPER_MAKE` never meets an undefined name
target_compile_definitions(${TARGET_NAME} PUBLIC DARKRIDE_DEVELOPER_MAKE=$<BOOL:${DARKRIDE_DEVELOPER_MAKE}>)

if (APPLE)
  # MakeKey: the builder's key in the login keychain; MakeBlender: the memory check (libproc is in libSystem)
  target_link_libraries(${TARGET_NAME} "-framework Security" "-framework CoreFoundation")
endif ()
if (WIN32)
  # MakeFirewall: the read of the installer's rules for Blender's box (INetFwPolicy2, COM) and the box's SID;
  # MakeKey: the builder's key in Credential Manager; MakeBox: the AppContainer profile and its grants (userenv,
  # advapi32), the self-test's control connection (ws2_32), Blender's version and product name from its file
  # (version), its signature and signer (wintrust, crypt32) and the person's known folders (shell32, uuid)
  target_link_libraries(${TARGET_NAME} ole32 oleaut32 userenv advapi32 ws2_32 version wintrust crypt32 shell32 uuid)
endif ()
