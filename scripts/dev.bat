@echo off
rem Runs a command inside the MSVC x64 developer environment.
rem Usage: scripts\dev.bat cmake --preset windows-msvc
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
  echo Visual Studio with the C++ workload was not found. 1>&2
  exit /b 1
)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
rem One console code page for configure and build: cl prints /showIncludes lines
rem in it, and Ninja only records header dependencies when they match the
rem prefix CMake detected. A mismatch leaves stale objects after header edits.
chcp 65001 >nul
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem vcvars points VCPKG_ROOT at the copy bundled with Visual Studio; prefer the
rem standalone checkout (its build trees live outside the source folder).
if exist "%USERPROFILE%\vcpkg\vcpkg.exe" set "VCPKG_ROOT=%USERPROFILE%\vcpkg"
if defined MODELER_VCPKG_ROOT set "VCPKG_ROOT=%MODELER_VCPKG_ROOT%"
if defined NIVELEER_VCPKG_ROOT set "VCPKG_ROOT=%NIVELEER_VCPKG_ROOT%"
%*
