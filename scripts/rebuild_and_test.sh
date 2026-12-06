#!/usr/bin/env bash
# Rebuild complet + ctest (MINGW64 / Git Bash)
set -e
echo "== git pull master =="
git checkout master
git pull origin master
git log --oneline -2

echo ""
echo "== clean build =="
rm -rf build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j4

echo ""
echo "== ctest =="
ctest --test-dir build --output-on-failure
