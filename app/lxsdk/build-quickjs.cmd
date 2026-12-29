@echo off
rem Builds QuickJS-ng into vendor\ on Windows, as build-quickjs.sh does on Unix: quickjs.h and a static qjs.lib.
rem shortcut: expects Visual Studio 2022 Build Tools in its default folder, upgrade to vswhere when another edition is used.
setlocal
cd /d "%~dp0"
set TAG=0.19.0
if "%QJS_SRC%"=="" set QJS_SRC=%TEMP%\lx-probe-quickjs
if not exist "%QJS_SRC%\.git" git clone --depth 1 --branch v%TAG% https://github.com/quickjs-ng/quickjs.git "%QJS_SRC%" || exit /b 1
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
cmake -S "%QJS_SRC%" -B "%QJS_SRC%\build" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF || exit /b 1
cmake --build "%QJS_SRC%\build" --config Release || exit /b 1
if exist vendor rmdir /s /q vendor
mkdir vendor\include || exit /b 1
mkdir vendor\lib || exit /b 1
copy /y "%QJS_SRC%\quickjs.h" vendor\include\ || exit /b 1
copy /y "%QJS_SRC%\build\Release\qjs.lib" vendor\lib\ || exit /b 1
echo QuickJS-ng %TAG% ready in %CD%\vendor
