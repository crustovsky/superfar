#!/bin/sh
# clang-tidy over the sources with the checks in .clang-tidy; any
# finding fails. It needs a compile database made by clang (GCC's has a
# flag clang does not know) and the generated headers, so it keeps a
# build folder of its own, build-tidy.
set -eu
cd "$(dirname "$0")/.."
CXX=clang++ cmake -S . -B build-tidy -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON > /dev/null
cmake --build build-tidy --target superfar_core_autogen superfar_app_autogen superfar_autogen > /dev/null
exec run-clang-tidy -p build-tidy -quiet "^$PWD/src/.*\.cpp$"
