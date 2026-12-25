#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
libs=(-lz)
if [[ $(uname -s) == Darwin ]]; then libs+=(-framework Accelerate); else libs+=(-lcrypto); fi
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror "$@" Agent/Photo/*.cpp Agent/Tests/Photo.cpp "${libs[@]}" -o build/photo-tests
build/photo-tests
