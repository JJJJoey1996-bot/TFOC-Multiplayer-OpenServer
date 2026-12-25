@echo off
setlocal

for %%I in ("%~dp0..") do set "REPO_ROOT=%%~fI"
set "SRC=%REPO_ROOT%\src"
set "OUT=%REPO_ROOT%\out"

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
    echo [ERROR] Could not locate Visual Studio 2022 Build Tools / Community.
    exit /b 1
)

if not exist "%OUT%" mkdir "%OUT%"
call "%VCVARS_DIR%\vcvars64.bat" >nul
cl /nologo /std:c++20 /O2 /EHsc /MT /utf-8 ^
    "%SRC%\tools\dw_lobby_probe.cpp" ^
    /Fo:"%OUT%\dw_lobby_probe.obj" ^
    /Fe:"%OUT%\dw_lobby_probe.exe" ^
    /link /SUBSYSTEM:CONSOLE ws2_32.lib bcrypt.lib
if errorlevel 1 exit /b 1
echo === BUILD PROBE OK ===
