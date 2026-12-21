cmake_minimum_required(VERSION 3.22)
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/relay_assets.cmake")

# Exercise the installer without GitHub or the developer's image directory.
set(root "${CMAKE_CURRENT_BINARY_DIR}/relay-fixture")
set(ASSETS_PATH "${root}/installed")
set(cache_dir "${root}/cache")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${cache_dir}" "${root}/source/images")
file(WRITE "${root}/source/images/example.png" "original")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${cache_dir}/test.zip" --format=zip images/example.png
                WORKING_DIRECTORY "${root}/source" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${cache_dir}/test.zip" hash)
set(image "${ASSETS_PATH}/images/example.png")

function(check_install expected)
    looper_install_pack("file:///${root}/offline" test.zip "${hash}")
    file(READ "${image}" contents)
    if(NOT contents STREQUAL expected)
        message(FATAL_ERROR "Expected '${expected}', got '${contents}'")
    endif()
endfunction()

check_install("original")
file(WRITE "${image}" "local edit")
check_install("local edit")
file(REMOVE "${image}")
check_install("original")
