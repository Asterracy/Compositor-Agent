#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
find Compositor -name '*.swift' | grep -vE '/(UpdateDriver|CompositorApplicationDelegate|CompositorApp|ProjectTabs)\.swift$' | sort > "$tmp/list"
printf "%s\n" Agent/*.swift >> "$tmp/list"
sdk="${COMPOSITOR_SDK:-/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk}"
if [[ ! -d "$sdk" ]]; then sdk="$(xcrun --sdk macosx --show-sdk-path)"; fi
flags=(-sdk "$sdk" -D COMPOSITOR_AGENT -swift-version 5 -default-isolation MainActor -enable-upcoming-feature NonisolatedNonsendingByDefault -enable-upcoming-feature InferIsolatedConformances -enable-upcoming-feature MemberImportVisibility -import-objc-header Agent/Bridge.h -module-name Compositor -parse-as-library -target "$(uname -m)-apple-macos26.0")
if [[ ${1:-} == check ]]; then
 swiftc "${flags[@]}" -typecheck -whole-module-optimization @"$tmp/list"
 exit
fi
for file in Compositor/Rendering/*.c; do
 clang -O3 -mmacosx-version-min=26.0 -c "$file" -o "$tmp/$(basename "$file").o"
done
for file in Agent/Photo/*.cpp; do
 clang++ -std=c++17 -Oz -mmacosx-version-min=26.0 -c "$file" -o "$tmp/$(basename "$file").o"
done
swiftc "${flags[@]}" -lc++ -lz -framework Accelerate -Osize -whole-module-optimization -num-threads 6 @"$tmp/list" "$tmp"/*.o -Xlinker -dead_strip -Xlinker -x -o "$tmp/engine"
mkdir -p bin
cp Compositor/Resources/*.bin Agent/Profiles/* bin/
mv "$tmp/engine" bin/engine
