#!/bin/bash
# Builds QuickJS-ng into vendor/ (include/quickjs.h and lib/libqjs.a). Static, so the probe needs no shared library
# at run time on macOS or Linux.
set -euo pipefail
cd "$(dirname "$0")"
tag=0.19.0
src=${QJS_SRC:-/tmp/lx-probe-quickjs}
if [ ! -d "$src/.git" ]; then
  git clone --depth 1 --branch "v$tag" https://github.com/quickjs-ng/quickjs.git "$src"
fi
cmake -S "$src" -B "$src/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build "$src/build" --parallel
rm -rf vendor
mkdir -p vendor/include vendor/lib
cp "$src/quickjs.h" vendor/include/
cp "$src/build/libqjs.a" vendor/lib/libqjs.a
echo "QuickJS-ng $tag ready in $(pwd)/vendor"
