#!/bin/bash
# Builds QuickJS-ng into vendor/ (include/quickjs.h, lib/libqjs.so + libqjs.so.0 as regular files).
# Blood's package loader does not follow symlinks, so both copies are real files.
set -euo pipefail
cd "$(dirname "$0")"
tag=0.19.0
src=${QJS_SRC:-/tmp/lx-probe-quickjs}
if [ ! -d "$src/.git" ]; then
  git clone --depth 1 --branch "v$tag" https://github.com/quickjs-ng/quickjs.git "$src"
fi
cmake -S "$src" -B "$src/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build "$src/build" --parallel
rm -rf vendor
mkdir -p vendor/include vendor/lib
cp "$src/quickjs.h" vendor/include/
cp "$src/build/libqjs.so.0" vendor/lib/libqjs.so.0
cp "$src/build/libqjs.so" vendor/lib/libqjs.so
echo "QuickJS-ng $tag ready in $(pwd)/vendor"
