#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
mkdir -p build
cd build

build_type=${BUILD_TYPE:-Release}
conan profile detect --exist-ok
conan install .. --output-folder=build --build=missing \
    --settings=build_type="$build_type" --settings=compiler.cppstd=gnu20

cmake -S .. -B . -DCMAKE_TOOLCHAIN_FILE=build/conan_toolchain.cmake \
    -DCMAKE_BUILD_TYPE="$build_type"
cmake --build . --config "$build_type"
