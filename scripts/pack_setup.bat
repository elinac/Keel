@echo off
rem Pack a Release build into dist\KeelSetup-<version>[-win81].exe with the
rem Keel setup (src\setup bootstrapper + tools\pack_installer\pack_installer.py).
rem usage: scripts\pack_setup.bat <build dir> <windows|win81>
setlocal
cd /d "%~dp0.."

set "KEEL_BUILD_DIR=%~1"
set "KEEL_CHANNEL=%~2"
if not defined KEEL_BUILD_DIR set "KEEL_BUILD_DIR=build"
if not defined KEEL_CHANNEL set "KEEL_CHANNEL=windows"
rem Accept a relative (to the repository) or absolute build directory.
for %%I in ("%KEEL_BUILD_DIR%") do set "KEEL_BUILD_DIR=%%~fI"
set "KEEL_SUFFIX="
if /i "%KEEL_CHANNEL%"=="win81" set "KEEL_SUFFIX=-win81"

set /p KEEL_VERSION=<version.txt
if not defined KEEL_VERSION (
    echo Missing version in version.txt
    exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%CD%\scripts\check_release_payload.ps1" -BuildDir "%KEEL_BUILD_DIR%" || exit /b 1

call "%CD%\scripts\vcvars.bat" >nul || exit /b 1
chcp 65001 >nul
set "VSLANG=1033"
cmake --build "%KEEL_BUILD_DIR%" --target keel_launcher keel_setup keel_dialog_auto keel_dialog_auto_control keel_dialog_launcher keel_file_dialog_ui_proof_runtime keel_picker_ui_proof || exit /b 1

for %%F in (keel.exe Keel.AI.exe Keel.Content.exe Keel.Document.exe Keel.Index.exe Keel.Preview.exe keel_shell.exe keel_start_pin.dll keel_elevated.exe keel_hotkey_broker.exe keel_integration.exe lumatext.dll pdfium.dll) do (
    if not exist "%KEEL_BUILD_DIR%\%%F" (
        echo Missing build output: %KEEL_BUILD_DIR%\%%F
        exit /b 1
    )
)

rem The payload carries no CRT DLLs, so every binary must link the static runtime.
powershell -NoProfile -ExecutionPolicy Bypass -File "%CD%\scripts\stage_installer_runtime.ps1" -BuildDir "%KEEL_BUILD_DIR%" -RequireStaticRuntime || exit /b 1

set "KEEL_PYTHON=python"
where python >nul 2>&1 || set "KEEL_PYTHON=py -3"
%KEEL_PYTHON% tools\l10n\check_binary_resources.py "%KEEL_BUILD_DIR%\KeelPickerUiProof.dll" || exit /b 1
%KEEL_PYTHON% tools\pack_installer\pack_installer.py --root . --build "%KEEL_BUILD_DIR%" --stub "%KEEL_BUILD_DIR%\keel_setup.exe" --version %KEEL_VERSION% --channel %KEEL_CHANNEL% --out "dist\KeelSetup-%KEEL_VERSION%%KEEL_SUFFIX%.exe" || exit /b 1
%KEEL_PYTHON% tools\l10n\check_binary_resources.py --installer "dist\KeelSetup-%KEEL_VERSION%%KEEL_SUFFIX%.exe" || exit /b 1
echo.
echo Installer written to dist\KeelSetup-%KEEL_VERSION%%KEEL_SUFFIX%.exe
