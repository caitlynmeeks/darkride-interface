#
#  Copyright 2026 Darkride.
#
#  Distributed under the MIT License.
#  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
#

# Webcam face and hand tracking (src/FaceTrackingPlugin.h): MediaPipe's face and hand landmarkers on TensorFlow Lite
# (release's port, cmake/macros/TargetTflite.cmake), the camera through QtMultimedia. Mac and Windows
# (plugins/CMakeLists.txt).

set(TARGET_NAME face-tracking-plugin)

# The models: MediaPipe's face_landmarker.task, hand_landmarker.task and pose_landmarker_lite.task (float16, version 1;
# Apache-2.0, Google), each
# checked against its hash and embedded uncompressed in this plugin, read only while tracking is on. Each is downloaded
# once into a folder outside the build trees, or a local copy given with -D<NAME>_TASK=<file> (offline builds). A
# download or hash that fails stops the configure, so no build ships tracking without its models.
function(mediapipe_task NAME URL SHA256 OUT)
  string(TOUPPER "${NAME}" VARIABLE)
  set(${VARIABLE}_TASK "" CACHE FILEPATH
      "A local copy of MediaPipe's ${NAME}.task (float16, version 1), used instead of downloading it")
  if (${VARIABLE}_TASK)
    set(TASK_FILE "${${VARIABLE}_TASK}")
  else()
    # the downloads folder beside the source, as the other downloaded parts' (TargetJolt.cmake and friends), or
    # TIVOLI_DOWNLOADS
    if (DEFINED ENV{TIVOLI_DOWNLOADS})
      set(TASK_CACHE "$ENV{TIVOLI_DOWNLOADS}")
    else()
      set(TASK_CACHE "${CMAKE_SOURCE_DIR}/../downloads")
    endif()
    set(TASK_FILE "${TASK_CACHE}/${NAME}-float16-1.task")
    if (EXISTS "${TASK_FILE}")
      file(SHA256 "${TASK_FILE}" FOUND_SHA256)
    endif()
    if (NOT FOUND_SHA256 STREQUAL SHA256)
      message(STATUS "Downloading MediaPipe's ${NAME} model into ${TASK_CACHE}")
      file(DOWNLOAD "${URL}" "${TASK_FILE}.part" STATUS DOWNLOAD_STATUS TLS_VERIFY ON)
      list(GET DOWNLOAD_STATUS 0 DOWNLOAD_ERROR)
      if (NOT DOWNLOAD_ERROR EQUAL 0)
        list(GET DOWNLOAD_STATUS 1 DOWNLOAD_MESSAGE)
        file(REMOVE "${TASK_FILE}.part")
        message(FATAL_ERROR "Couldn't download MediaPipe's ${NAME} model from ${URL}: ${DOWNLOAD_MESSAGE}. "
                            "Download it another way and configure with -D${VARIABLE}_TASK=<the file>.")
      endif()
      file(RENAME "${TASK_FILE}.part" "${TASK_FILE}")
    endif()
  endif()
  file(SHA256 "${TASK_FILE}" FOUND_SHA256)
  if (NOT FOUND_SHA256 STREQUAL SHA256)
    message(FATAL_ERROR "${TASK_FILE} isn't MediaPipe's ${NAME}.task, float16 version 1 "
                        "(sha256 ${FOUND_SHA256}, wanted ${SHA256})")
  endif()
  set(${OUT} "${TASK_FILE}" PARENT_SCOPE)
endfunction()

mediapipe_task(face_landmarker
  "https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task"
  "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff" FACE_LANDMARKER_FILE)
mediapipe_task(hand_landmarker
  "https://storage.googleapis.com/mediapipe-models/hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task"
  "fbc2a30080c3c557093b5ddfc334698132eb341044ccee322ccf8bcf3607cde1" HAND_LANDMARKER_FILE)
mediapipe_task(pose_landmarker_lite
  "https://storage.googleapis.com/mediapipe-models/pose_landmarker/pose_landmarker_lite/float16/1/pose_landmarker_lite.task"
  "59929e1d1ee95287735ddd833b19cf4ac46d29bc7afddbbf6753c459690d574a" POSE_LANDMARKER_FILE)

set(MODELS_QRC "${CMAKE_CURRENT_BINARY_DIR}/face-tracking.qrc")
file(WRITE "${MODELS_QRC}"
     "<!DOCTYPE RCC><RCC version=\"1.0\"><qresource prefix=\"/face-tracking\">"
     "<file alias=\"face_landmarker.task\">${FACE_LANDMARKER_FILE}</file>"
     "<file alias=\"hand_landmarker.task\">${HAND_LANDMARKER_FILE}</file>"
     "<file alias=\"pose_landmarker_lite.task\">${POSE_LANDMARKER_FILE}</file></qresource></RCC>\n")

setup_hifi_plugin(Multimedia Qml)
link_hifi_libraries(shared controllers ui plugins ui-plugins input-plugins script-engine)
include_hifi_library_headers(gpu)  # DisplayPlugin.h, for whether a headset is in use
target_tflite()

# setup_hifi_plugin builds src/'s .h, .cpp and .qrc; the models' resource and the Mac's own file are added here
qt_add_big_resources(MODELS_RESOURCE "${MODELS_QRC}" OPTIONS -no-compress)
target_sources(${TARGET_NAME} PRIVATE ${MODELS_RESOURCE})
if (APPLE)
  # the camera permission, from AVFoundation, and Low Power Mode, from Foundation (CameraPermission.cpp and
  # LowPowerMode.cpp are the other systems')
  target_sources(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/CameraPermission_mac.mm"
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/LowPowerMode_mac.mm")
  find_library(AVFoundation AVFoundation)
  find_library(Foundation Foundation)
  target_link_libraries(${TARGET_NAME} ${AVFoundation} ${Foundation})
endif()
