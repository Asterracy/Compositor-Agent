#!/bin/bash
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
out="$(cd "$2" && pwd)"
cd "$1"
test "$(git rev-parse HEAD)" = 554104cf1c2de844c1acbd60b4f7b422bd6ce7bd
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
git archive HEAD | tar -x -C "$tmp"
cd "$tmp"
mkdir Agent
# Keep the shared view extensions without the window that references Sparkle.
sed -i '' '4,395d' Compositor/ContentView.swift
cp "$here/Stock.swift" Agent/
cp "$here/../build.sh" Agent/
Agent/build.sh
cp bin/*.bin "$out"
cp bin/engine "$out/stock"
