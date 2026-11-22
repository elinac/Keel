@echo off
setlocal
set "KEEL_EXTENSION_EXE=%~dp0..\..\..\build\keel.exe"
if not exist "%KEEL_EXTENSION_EXE%" (
    echo Build the keel target first.
    pause
    exit /b 1
)
"%KEEL_EXTENSION_EXE%" --extension-check "%~dp0manifest.json"
if errorlevel 1 (
    echo Manifest validation failed.
    pause
    exit /b 1
)
start "" "%KEEL_EXTENSION_EXE%" --extension-manifest "%~dp0manifest.json"
