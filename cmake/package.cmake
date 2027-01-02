if(NOT LOOPER_DOWNLOAD_ASSETS)
    message(FATAL_ERROR "Portable packages require LOOPER_DOWNLOAD_ASSETS=ON")
endif()

install(TARGETS Editor Looper RUNTIME DESTINATION .)
install(DIRECTORY "${SHADERS_OUTPUT_PATH}/" DESTINATION shaders FILES_MATCHING PATTERN "*.spv")
install(FILES "${ASSETS_PATH}/config.json" "${ASSETS_PATH}/manifest.json" DESTINATION assets)
install(DIRECTORY "${ASSETS_PATH}/audio" "${ASSETS_PATH}/fonts" "${ASSETS_PATH}/images"
                  "${ASSETS_PATH}/levels"
        DESTINATION assets
        PATTERN "Relay/Animation/Frames" EXCLUDE
        PATTERN "Relay/Environment/Tiles" EXCLUDE)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_FILE_NAME "Looper-${CMAKE_SYSTEM_NAME}")
include(CPack)
