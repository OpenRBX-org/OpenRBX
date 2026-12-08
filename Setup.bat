@echo off
setlocal
pushd "%~dp0"
if errorlevel 1 exit /b 1

if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" call :vsenv
if errorlevel 1 goto :fail

where cmake >nul 2>nul
if errorlevel 1 (
    echo CMake was not found. Add the "C++ CMake tools for Windows" component in the Visual Studio Installer.
    goto :fail
)

py -3 -c "import sys; sys.exit(sys.version_info < (3, 10))" >nul 2>nul
if errorlevel 1 python -c "import sys; sys.exit(sys.version_info < (3, 10))" >nul 2>nul
if errorlevel 1 (
    echo Python 3.10 or later is required to build Mesa but was not found.
    echo Install it from https://www.python.org/downloads/ and rerun Setup.bat.
    goto :fail
)

perl -e "exit($^O ne 'MSWin32')" >nul 2>nul
if errorlevel 1 (
    echo Strawberry Perl is required to build OpenSSL but was not found on PATH.
    echo Install it from https://strawberryperl.com/ and rerun Setup.bat.
    goto :fail
)

cmake --preset windows %*
if errorlevel 1 goto :fail
cmake --build --preset windows
if errorlevel 1 goto :fail
popd & exit /b 0

:vsenv
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSDIR="
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSDIR (
    echo Visual Studio 2022 or later with the Desktop development with C++ workload is required but was not found.
    echo Install it from https://visualstudio.microsoft.com/ and rerun Setup.bat.
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%

:fail
popd & exit /b 1
