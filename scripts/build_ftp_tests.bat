@echo off
setlocal
call "%~dp0vcvars.bat"
if errorlevel 1 exit /b 1
set "KEEL_MSVC=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\14.50.35717\bin\Hostx64\x64"
set "KEEL_SDK=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
set "KEEL_NINJA=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
set "KEEL_CMAKE=C:\Users\farme\AppData\Local\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin"
rem MSVC link.exe must precede any MinGW ld.exe.
set "PATH=%KEEL_MSVC%;%KEEL_SDK%;%KEEL_NINJA%;%KEEL_CMAKE%;%SystemRoot%\System32;%SystemRoot%"
set CC=cl
set CXX=cl
cd /d "%~dp0.."
if not exist build\build.ninja (
  if exist build rmdir /s /q build
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DKEEL_WITH_LUMATEXT=OFF -DKEEL_WITH_SELFTEST=OFF
  if errorlevel 1 exit /b 1
)
cmake --build build --target keel_ftp_session_fake_test --target keel_ftp_curl_session_test --target keel_ftp_path_test --target keel_ftp_places_test --target keel_ftp_connections_test --target keel_ftp_transfer_test --target keel_ftp_server_test --target keel_ftp_cert_test --target keel_connect_server_dialog_test --target keel_network_connect_parse_test
if errorlevel 1 (
  echo Build failed; wiping build and retrying configure...
  if exist build rmdir /s /q build
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DKEEL_WITH_LUMATEXT=OFF -DKEEL_WITH_SELFTEST=OFF
  if errorlevel 1 exit /b 1
  cmake --build build --target keel_ftp_session_fake_test --target keel_ftp_curl_session_test --target keel_ftp_path_test --target keel_ftp_places_test --target keel_ftp_connections_test --target keel_ftp_transfer_test --target keel_ftp_server_test --target keel_ftp_cert_test --target keel_connect_server_dialog_test --target keel_network_connect_parse_test
  if errorlevel 1 exit /b 1
)
build\keel_ftp_path_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_places_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_connections_test.exe
if errorlevel 1 exit /b 1
build\keel_network_connect_parse_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_session_fake_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_curl_session_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_transfer_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_server_test.exe
if errorlevel 1 exit /b 1
build\keel_ftp_cert_test.exe
if errorlevel 1 exit /b 1
build\keel_connect_server_dialog_test.exe
if errorlevel 1 exit /b 1
echo ALL FTP UNIT TESTS PASSED
