@echo off
setlocal enabledelayedexpansion

for %%I in ("%~dp0..") do set "REPO_ROOT=%%~fI"
set "SRC=%REPO_ROOT%\src"
set "OUT=%REPO_ROOT%\out"

if not "%STEAMWORKS_HDR%"=="" (
    set "SWHDR=%STEAMWORKS_HDR%"
) else if exist "%REPO_ROOT%\third_party\steamworks\public\steam\isteamnetworkingsockets.h" (
    set "SWHDR=%REPO_ROOT%\third_party\steamworks\public\steam"
) else (
    set "SWHDR=%REPO_ROOT%\third_party\steamworks"
)

rem Locate Visual Studio 2022 VC\Auxiliary\Build
set "VCVARS_DIR="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%P in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%P\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS_DIR=%%P\VC\Auxiliary\Build"
    )
)
if "%VCVARS_DIR%"=="" if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS_DIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build"
)
if "%VCVARS_DIR%"=="" if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
    set "VCVARS_DIR=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build"
)
if "%VCVARS_DIR%"=="" (
    echo [ERROR] Could not locate Visual Studio 2022 Build Tools / Community with x86+x64 C++ tools.
    exit /b 1
)

echo [INFO] REPO_ROOT = %REPO_ROOT%
echo [INFO] VCVARS_DIR = %VCVARS_DIR%
echo [INFO] SWHDR = %SWHDR%

if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%\Binaries\plugins" mkdir "%OUT%\Binaries\plugins"

echo === [1/5] Building x86 dinput8.dll (ASI Loader + Demonware Proxy + SteamFriends/User Proxy) ===
call "%VCVARS_DIR%\vcvars32.bat" >nul
cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 /LD /DUNICODE /D_UNICODE ^
    "%SRC%\tfoc_net_proxy\dllmain.cpp" ^
    /Fo:"%OUT%\dinput8.obj" ^
    /Fe:"%OUT%\Binaries\dinput8.dll" ^
    /link /DEF:"%SRC%\tfoc_net_proxy\dinput8.def" /SUBSYSTEM:WINDOWS ws2_32.lib advapi32.lib bcrypt.lib
if errorlevel 1 exit /b 1

echo === [2/5] Building x86 TFOCFix.asi (Borderless + FPS Unlock + Netcode/Lobby/PC-Port Fixes) ===
cl /nologo /std:c++20 /O2 /EHa /MT /utf-8 /LD /DUNICODE /D_UNICODE ^
    "%SRC%\tfoc_fix_asi\main.cpp" ^
    /Fo:"%OUT%\tfocfix_asi.obj" ^
    /Fe:"%OUT%\Binaries\plugins\TFOCFix.asi" ^
    /link /SUBSYSTEM:WINDOWS user32.lib bcrypt.lib ws2_32.lib psapi.lib
if errorlevel 1 exit /b 1

echo === [3/5] Building x64 TFOC_Launcher.exe (with embedded icon) ===
call "%VCVARS_DIR%\vcvars64.bat" >nul
rc /nologo /fo "%OUT%\launcher.res" "%SRC%\tfoc_launcher\launcher.rc"
if errorlevel 1 exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE ^
    "%SRC%\tfoc_launcher\main.cpp" "%OUT%\launcher.res" ^
    /Fo:"%OUT%\launcher.obj" ^
    /Fe:"%OUT%\TFOC_Launcher.exe" ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:"%SRC%\tfoc_launcher\app.manifest" ^
    ws2_32.lib comctl32.lib bcrypt.lib gdi32.lib user32.lib shell32.lib gdiplus.lib dwmapi.lib ole32.lib
if errorlevel 1 exit /b 1

echo === [4/5] Building x64 tfoc_server.exe (Local BitDemon Revival Server) ===
cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE ^
    "%SRC%\tfoc_server\main.cpp" ^
    /Fo:"%OUT%\tfoc_server.obj" ^
    /Fe:"%OUT%\tfoc_server.exe" ^
    /link /SUBSYSTEM:CONSOLE ws2_32.lib bcrypt.lib advapi32.lib
if errorlevel 1 exit /b 1

if not exist "%SWHDR%\isteamnetworkingsockets.h" (
    echo [WARN] Steamworks SDK headers not found at "%SWHDR%".
    echo [WARN] Targets 1-4 built successfully. To build tfoc_steam_relay.exe, place Valve Steamworks SDK
    echo        public headers under third_party\steamworks\ or set STEAMWORKS_HDR.
    exit /b 0
)

echo === [5/5] Building x64 tfoc_steam_relay.exe (Spacewar SDR Relay Bridge) ===
cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /I"%SWHDR%" ^
    "%SRC%\tfoc_steam_relay\main.cpp" ^
    /Fo:"%OUT%\tfoc_steam_relay.obj" ^
    /Fe:"%OUT%\tfoc_steam_relay.exe" ^
    /link /SUBSYSTEM:CONSOLE ws2_32.lib advapi32.lib
if errorlevel 1 exit /b 1

echo === BUILD ALL OK ===
