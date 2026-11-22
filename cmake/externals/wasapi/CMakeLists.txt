# Qt 5's Windows audio plug-in only: Qt 6 has no audio plug-in folder, so a Qt 6 build neither fetches nor ships it
if (WIN32 AND QT_VERSION_MAJOR EQUAL 5)

  set(EXTERNAL_NAME wasapi)
  string(TOUPPER ${EXTERNAL_NAME} EXTERNAL_NAME_UPPER)
    
  include(ExternalProject)
  ExternalProject_Add(
    ${EXTERNAL_NAME}
    # Tivoli's CDN is gone; Overte hosts the same file (its MD5 checked against this one on 2026-10-14)
    # The download is pinned by its SHA256 (2026-11-20).
    URL https://build-deps.overte.org/dependencies/qtaudio_wasapi13.zip
    URL_HASH SHA256=161473d5b52b6e39a966f4031d9198b524931d181438257693b14d4a395678da
    CONFIGURE_COMMAND ""
    BUILD_COMMAND ""
    INSTALL_COMMAND ""
    LOG_DOWNLOAD 1
  )
    
  # Hide this external target (for ide users)
  set_target_properties(${EXTERNAL_NAME} PROPERTIES FOLDER "hidden/externals")
    
  ExternalProject_Get_Property(${EXTERNAL_NAME} SOURCE_DIR)
    
  set(${EXTERNAL_NAME_UPPER}_DLL_PATH ${SOURCE_DIR} CACHE FILEPATH "Location of wasapi DLL")

endif()
