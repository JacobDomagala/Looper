set(MODULE_NAME Engine)
project(${MODULE_NAME})

file(GLOB_RECURSE HEADERS "*.hpp")
file(GLOB_RECURSE SOURCES "*.cpp")

add_library(${MODULE_NAME} STATIC ${SOURCES} ${HEADERS})
target_include_directories(${MODULE_NAME} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/audio"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/common"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/core" "${CMAKE_CURRENT_SOURCE_DIR}/game"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/input" "${CMAKE_CURRENT_SOURCE_DIR}/logger"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/renderer"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/scene" "${CMAKE_CURRENT_SOURCE_DIR}/utils"
                                          "${CMAKE_CURRENT_SOURCE_DIR}/time" "${CMAKE_CURRENT_SOURCE_DIR}/window")



# Load all TPLs
# Prefer the installed Vulkan SDK headers over Conan's transitive VulkanHeaders package
# so modern Vulkan 1.3/1.4 APIs from the SDK are always visible.
if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/include/vulkan/vulkan.h")
    set(Vulkan_INCLUDE_DIR "$ENV{VULKAN_SDK}/include" CACHE PATH "Vulkan SDK include directory" FORCE)
endif()
find_package(Vulkan REQUIRED)
# fmt 11.1 fixes C++20 consteval compilation with Clang 20.
find_package(fmt 11.1.4 REQUIRED)
find_package(glfw3 REQUIRED)
find_package(imgui REQUIRED)
find_package(miniaudio REQUIRED)
find_package(glm REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(stb REQUIRED)
find_package(VulkanMemoryAllocator REQUIRED)

if(Vulkan_INCLUDE_DIR)
    target_include_directories(${MODULE_NAME} SYSTEM BEFORE PUBLIC "${Vulkan_INCLUDE_DIR}")
endif()
target_link_libraries(${MODULE_NAME} PUBLIC project_warnings project_options Vulkan::Vulkan)
target_link_libraries_system(${MODULE_NAME} PUBLIC stb::stb fmt::fmt glfw imgui::imgui miniaudio::miniaudio glm::glm nlohmann_json::nlohmann_json GPUOpen::VulkanMemoryAllocator)
target_compile_features(${MODULE_NAME} PRIVATE cxx_std_20)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/audio/miniaudio_impl.cpp")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/audio/miniaudio_impl.cpp" PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    if(MSVC)
        set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/audio/miniaudio_impl.cpp" PROPERTIES COMPILE_OPTIONS "/W0")
    else()
        set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/audio/miniaudio_impl.cpp" PROPERTIES COMPILE_OPTIONS "-w")
    endif()
endif()

if(WIN32)
    target_compile_options(${MODULE_NAME} INTERFACE -DVK_USE_PLATFORM_WIN32_KHR)
elseif(APPLE)
    if(Vulkan_LIBRARIES)
        get_filename_component(vulkan_lib_dir "${Vulkan_LIBRARIES}" DIRECTORY)
        if(EXISTS "${vulkan_lib_dir}")
            target_link_options(${MODULE_NAME} PUBLIC "-Wl,-rpath,${vulkan_lib_dir}")
        endif()
    endif()
    if(DEFINED ENV{VULKAN_SDK})
        foreach(vulkan_rpath_dir "$ENV{VULKAN_SDK}/lib" "$ENV{VULKAN_SDK}/Frameworks")
            if(EXISTS "${vulkan_rpath_dir}")
                target_link_options(${MODULE_NAME} PUBLIC "-Wl,-rpath,${vulkan_rpath_dir}")
            endif()
        endforeach()
    endif()
endif()

option(UNITY_BUILD "Build with CMake Unity build" OFF)
if(UNITY_BUILD)
    message(STATUS "Building using CMake's Unity build")
    set_target_properties(${MODULE_NAME} PROPERTIES UNITY_BUILD ON)
endif()
