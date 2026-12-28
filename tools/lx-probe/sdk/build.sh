#!/bin/bash
# Builds sdk/build/lx-sdk.js from a checkout of https://github.com/lyswhut/lx-music-desktop (Apache-2.0).
# usage: LX_SRC=/path/to/lx-music-desktop ./build.sh      (esbuild is installed into LX_SDK_TOOLS, outside the package)
set -euo pipefail
cd "$(dirname "$0")"
tools=${LX_SDK_TOOLS:-/tmp/lx-sdk-tools}
export LX_SRC=$(realpath "${LX_SRC:?set LX_SRC to a checkout of lx-music-desktop}")
if [ ! -d "$tools/node_modules/esbuild" ]; then
  mkdir -p "$tools"
  npm install --prefix "$tools" --silent esbuild@0.28.2
fi
LX_SDK_TOOLS=$tools node build.mjs
