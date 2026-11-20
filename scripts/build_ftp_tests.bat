@echo off
setlocal
call "%~dp0vcvars.bat"
if errorlevel 1 exit /b 1
set "PULSE_MSVC=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\14.50.35717\bin\Hostx64\x64"
set "PULSE_SDK=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"
set "PULSE_NINJA=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
set "PULSE_CMAKE=C:\Users\farme\AppData\Local\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin"
rem MSVC link.exe must precede any MinGW ld.exe.
set "PATH=%PULSE_MSVC%;%PULSE_SDK%;%PULSE_NINJA%;%PULSE_CMAKE%;%SystemRoot%\System32;%SystemRoot%"
set CC=cl
set CXX=cl
cd /d "%~dp0.."
if not exist build\build.ninja (
  if exist build rmdir /s /q build
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DPULSE_WITH_LUMATEXT=OFF -DPULSE_WITH_SELFTEST=OFF
  if errorlevel 1 exit /b 1
)
cmake --build build --target pulse_ftp_session_fake_test --target pulse_ftp_curl_session_test --target pulse_ftp_path_test --target pulse_ftp_connections_test --target pulse_ftp_transfer_test --target pulse_ftp_server_test --target pulse_ftp_cert_test --target pulse_connect_server_dialog_test --target pulse_network_connect_parse_test
if errorlevel 1 (
  echo Build failed; wiping build and retrying configure...
  if exist build rmdir /s /q build
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DPULSE_WITH_LUMATEXT=OFF -DPULSE_WITH_SELFTEST=OFF
  if errorlevel 1 exit /b 1
  cmake --build build --target pulse_ftp_session_fake_test --target pulse_ftp_curl_session_test --target pulse_ftp_path_test --target pulse_ftp_connections_test --target pulse_ftp_transfer_test --target pulse_ftp_server_test --target pulse_ftp_cert_test --target pulse_connect_server_dialog_test --target pulse_network_connect_parse_test
  if errorlevel 1 exit /b 1
)
build\pulse_ftp_path_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_connections_test.exe
if errorlevel 1 exit /b 1
build\pulse_network_connect_parse_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_session_fake_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_curl_session_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_transfer_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_server_test.exe
if errorlevel 1 exit /b 1
build\pulse_ftp_cert_test.exe
if errorlevel 1 exit /b 1
build\pulse_connect_server_dialog_test.exe
if errorlevel 1 exit /b 1
echo ALL FTP UNIT TESTS PASSED
