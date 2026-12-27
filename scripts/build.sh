#!/usr/bin/env bash
set -eo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."

if [[ -z ${VULKAN_SDK:-} && -f .vulkan-sdk/setup-env.sh ]]; then
    source .vulkan-sdk/setup-env.sh
fi
# LunarG's setup script reads optional shell variables and arguments.
set -u

if [[ -z ${VULKAN_SDK:-} ]] && ! command -v glslc >/dev/null; then
    echo "Missing glslc. Source the Vulkan SDK's setup-env.sh or link its directory to .vulkan-sdk in the repository root." >&2
    exit 1
fi

mkdir -p build
cd build

build_type=${BUILD_TYPE:-Release}
cppstd="gnu20"
if [[ $(uname -s) == "Darwin" ]]; then
    cppstd="20"
fi
conan profile detect --exist-ok
conan install .. --output-folder=build --build=missing \
    --settings=build_type="$build_type" --settings=compiler.cppstd="$cppstd"

cmake -S .. -B . -DCMAKE_TOOLCHAIN_FILE=build/conan_toolchain.cmake \
    -DCMAKE_BUILD_TYPE="$build_type"
cmake --build . --config "$build_type" --parallel
