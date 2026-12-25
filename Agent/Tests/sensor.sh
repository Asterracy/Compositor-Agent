#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
output=build/photo-sensor.so
flags=(-shared -fPIC)
if [[ $(uname -s) == Darwin ]]; then
    output=build/photo-sensor.dylib
    flags=(-dynamiclib)
fi
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror "${flags[@]}" Agent/Photo/{Denoise,Mosaic,Optics,Profile,Grade}.cpp -o "$output"
"${PYTHON:-python3}" Agent/Tests/sensor.py "$output" "$@"
