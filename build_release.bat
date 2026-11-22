@echo off
call "%~dp0scripts\vcvars.bat"
if errorlevel 1 exit /b 1
rem Match CMake/Ninja dependency output encoding, including localized MSVC installs.
chcp 65001 >nul
set "VSLANG=1033"
set "KEEL_LUMATEXT_PREBUILT="
if exist "%~dp0third_party\lumatext\bin\lumatext.dll" set "KEEL_LUMATEXT_PREBUILT=1"
if not defined LUMATEXT_SOURCE_DIR if not defined KEEL_LUMATEXT_PREBUILT if exist "%~dp0..\lumatext\CMakeLists.txt" set "LUMATEXT_SOURCE_DIR=%~dp0..\lumatext"
set "KEEL_CMAKE_FRESH="
set "KEEL_CMAKE_CLEAN="
set "KEEL_BUILD_TYPE=Release"
rem Signed packages archive PDBs; optimized RelWithDebInfo emits matching symbols.
if /i "%~1"=="/symbols" set "KEEL_BUILD_TYPE=RelWithDebInfo"
if /i "%~1"=="/clean" (
    set "KEEL_CMAKE_FRESH=--fresh"
    set "KEEL_CMAKE_CLEAN=--clean-first"
)
set "KEEL_DEPS="
set "KEEL_SYMBOLS=OFF"
if /i "%~1"=="/symbols" set "KEEL_SYMBOLS=ON"
set /p KEEL_UPDATE_KEY=<"%~dp0cmake\update-public-key.txt"
set KEEL_UPDATE_CONFIG=-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DKEEL_WITH_SELFTEST=OFF -DKEEL_WITH_TEST_HOOKS=OFF -DKEEL_RELEASE_SYMBOLS=%KEEL_SYMBOLS% -DKEEL_UPDATE_MANIFEST_URL="https://github.com/elinac/Keel/releases/latest/download/update-manifest.json" -DKEEL_UPDATE_PUBLIC_KEY_HEX=%KEEL_UPDATE_KEY%
if exist "%LUMATEXT_SOURCE_DIR%\build-vs18\_deps\harfbuzz-src\src\harfbuzz.cc" set KEEL_DEPS=-DFETCHCONTENT_SOURCE_DIR_HARFBUZZ="%LUMATEXT_SOURCE_DIR%\build-vs18\_deps\harfbuzz-src" -DFETCHCONTENT_SOURCE_DIR_FREETYPE="%LUMATEXT_SOURCE_DIR%\build-vs18\_deps\freetype-src"
if defined LUMATEXT_SOURCE_DIR (
    cmake %KEEL_CMAKE_FRESH% -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=%KEEL_BUILD_TYPE% -DLUMATEXT_SOURCE_DIR="%LUMATEXT_SOURCE_DIR%" -DKEEL_WITH_LUMATEXT=ON %KEEL_DEPS% %KEEL_UPDATE_CONFIG%
) else if defined KEEL_LUMATEXT_PREBUILT (
    rem -DLUMATEXT_SOURCE_DIR= clears a cached source tree; CMakeLists.txt picks
    rem up the committed third_party\lumatext package on its own.
    cmake %KEEL_CMAKE_FRESH% -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=%KEEL_BUILD_TYPE% -DLUMATEXT_SOURCE_DIR= -DKEEL_WITH_LUMATEXT=ON %KEEL_UPDATE_CONFIG%
) else (
    cmake %KEEL_CMAKE_FRESH% -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=%KEEL_BUILD_TYPE% %KEEL_UPDATE_CONFIG%
)
if errorlevel 1 exit /b 1
cmake --build build %KEEL_CMAKE_CLEAN%
if errorlevel 1 exit /b 1
