#!/bin/bash
# build.sh DIR BLOOD QUICKJS: builds this checkout, with what is not committed yet, in DIR/src on a Windows disk, and leaves DIR/src/out/BloodLX.exe.
# BLOOD is a folder with Blood for Windows (bin/blood.exe), QUICKJS one with quickjs.h and build/Release/qjs.lib of QuickJS-ng (see
# .github/workflows/build.yml for both). LLVM and the Visual Studio Build Tools lie where their installers put them.
set -e
[ $# = 3 ] || { sed -n 2,4p "$0"; exit 1; }
cd "$(dirname "$0")/../.."
vendor=$1/src/app/lxsdk/vendor
# A file that is gone from the checkout must not be built. Only a folder this script has filled before has a make.cmd.
[ ! -f "$1/make.cmd" ] || find "$1/src/app" "$1/src/tools" -name '*.blood' -delete
mkdir -p "$vendor/include" "$vendor/lib"
git ls-files -z --cached --others --exclude-standard | rsync -a --files-from=- --from0 --ignore-missing-args ./ "$1/src/"
cp "$3/quickjs.h" "$vendor/include/"
cp "$3/build/Release/qjs.lib" "$vendor/lib/"
printf '%s\r\n' '@echo off' 'cd /d "%~dp0src"' \
    'call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1' \
    "set \"PATH=$(wslpath -w "$2")\\bin;C:\\Program Files\\LLVM\\bin;%PATH%\"" 'blood pkg fetch || exit /b 1' \
    'powershell -NoProfile -ExecutionPolicy Bypass -File app\bloodlx\build-windows.ps1 || exit /b 1' > "$1/make.cmd"
cd "$1" && cmd.exe /c make.cmd
