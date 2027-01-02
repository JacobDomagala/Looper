cmake_minimum_required(VERSION 3.22)

project(Looper)

option(LOOPER_PORTABLE "Build a ZIP to run from its extracted directory" OFF)
if(LOOPER_PORTABLE)
    set(OUTPUT_PATH "${CMAKE_CURRENT_BINARY_DIR}")
else()
    set(OUTPUT_PATH ${CMAKE_CURRENT_SOURCE_DIR}/build)
endif()
set(DEPENDENCIES_PATH ${CMAKE_CURRENT_SOURCE_DIR}/dependencies)
set(CMAKE_DIR_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${OUTPUT_PATH})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${OUTPUT_PATH})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${OUTPUT_PATH})

set(ASSETS_PATH ${CMAKE_CURRENT_SOURCE_DIR}/assets)
set(SHADERS_PATH ${ASSETS_PATH}/shaders)

option(LOOPER_DOWNLOAD_ASSETS "Install Relay images for the game, editor and tests" ON)
if(LOOPER_DOWNLOAD_ASSETS)
    include(cmake/relay_assets.cmake)
    looper_install_assets()
endif()

if(LOOPER_PORTABLE)
    add_compile_definitions(CMAKE_ROOT_DIR=".")
else()
    add_compile_definitions(CMAKE_ROOT_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Link this 'library' to use the warnings specified in CompilerWarnings.cmake
add_library(project_warnings INTERFACE)

include(cmake/compile_warnings.cmake)
set_target_warnings(project_warnings)

# allow for static analysis options
include(cmake/static_analysis.cmake)

# Link this 'library' to use the static analysis tools and build options
add_library(project_options INTERFACE)

# sanitizer options if supported by compiler
include(cmake/sanitizer.cmake)
enable_sanitizers(project_options)

# Generate compile_commands.json to make it easier to work with clang based tools
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/util_functions.cmake)

add_subdirectory(engine)
add_subdirectory(looper cmake_looper)
add_subdirectory(editor cmake_editor)

find_package(Vulkan REQUIRED COMPONENTS glslc)

# Set the SDK ICD and layer paths before either application starts any threads.
if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin") AND NOT LOOPER_PORTABLE)
    get_filename_component(vulkan_bin "${Vulkan_GLSLC_EXECUTABLE}" DIRECTORY)
    get_filename_component(vulkan_layers_dir "${vulkan_bin}/../share/vulkan/explicit_layer.d" ABSOLUTE)
    get_filename_component(vulkan_icd_dir "${vulkan_bin}/../share/vulkan/icd.d" ABSOLUTE)
    set(vulkan_layers "")
    set(vulkan_icd "")
    if(EXISTS "${vulkan_layers_dir}/VkLayer_khronos_validation.json")
        string(REPLACE "'" "'\\''" vulkan_layers "${vulkan_layers_dir}")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND IS_DIRECTORY "${vulkan_icd_dir}")
        string(REPLACE "'" "'\\''" vulkan_icd "${vulkan_icd_dir}")
    endif()
    if(vulkan_layers OR vulkan_icd)
        configure_file(scripts/vulkan-launcher.sh.in vulkan-launcher.sh @ONLY)
        foreach(app IN ITEMS Editor Looper)
            set_target_properties(${app} PROPERTIES SUFFIX ".bin")
            file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${app}>/${app}"
                 INPUT "${CMAKE_CURRENT_BINARY_DIR}/vulkan-launcher.sh")
        endforeach()
    endif()
endif()

set(SHADERS_OUTPUT_PATH "${CMAKE_CURRENT_BINARY_DIR}/shaders")
if(LOOPER_PORTABLE)
    target_compile_definitions(Engine PUBLIC LOOPER_SHADER_DIR="shaders")
    include(cmake/package.cmake)
else()
    target_compile_definitions(Engine PUBLIC LOOPER_SHADER_DIR="${SHADERS_OUTPUT_PATH}")
endif()
include(cmake/compile_shaders.cmake)
compile_shader(SOURCE_FILE "${SHADERS_PATH}/default.vert"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/vert.spv")
compile_shader(SOURCE_FILE "${SHADERS_PATH}/default.frag"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/frag.spv")
compile_shader(SOURCE_FILE "${SHADERS_PATH}/ui.vert"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/ui.vert.spv")
compile_shader(SOURCE_FILE "${SHADERS_PATH}/ui.frag"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/ui.frag.spv")
compile_shader(SOURCE_FILE "${SHADERS_PATH}/line.vert"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/line.vert.spv")
compile_shader(SOURCE_FILE "${SHADERS_PATH}/line.frag"  OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/line.frag.spv")

foreach(shader radiance_scene.vert radiance_scene.frag radiance_distance.comp radiance_sdf.comp radiance_cascade.comp radiance_resolve.comp radiance_direct.comp fog_occluder.vert fog_occluder.frag fog_polar.comp fog_of_war.comp fog_explore.comp)
    compile_shader(SOURCE_FILE "${SHADERS_PATH}/${shader}"
                   OUTPUT_FILE_NAME "${SHADERS_OUTPUT_PATH}/${shader}.spv"
                   DEPENDS "${SHADERS_PATH}/radiance_common.glsl")
endforeach()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
