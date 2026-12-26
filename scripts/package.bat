@echo off
rem Builds the Windows installer: build\windows-msvc\installer\Niveleer-<version>-setup.exe
rem Needs Inno Setup 6 (https://jrsoftware.org/isinfo.php, or: winget install JRSoftware.InnoSetup).
rem Usage: scripts\package.bat
setlocal
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\build\windows-msvc"

set "ISCC="
for %%p in ("%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" "%ProgramFiles%\Inno Setup 6\ISCC.exe" "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe") do (
  if not defined ISCC if exist %%p set "ISCC=%%~p"
)
if not defined ISCC for /f "delims=" %%i in ('where ISCC.exe 2^>nul') do if not defined ISCC set "ISCC=%%i"
if not defined ISCC (
  echo Inno Setup 6 was not found. Install it: winget install JRSoftware.InnoSetup 1>&2
  exit /b 1
)

pushd "%ROOT%"
call "%~dp0dev.bat" cmake --preset windows-msvc || goto :fail
call "%~dp0dev.bat" cmake --build --preset windows-msvc || goto :fail
if exist "%BUILD%\stage" rmdir /s /q "%BUILD%\stage"
call "%~dp0dev.bat" cmake --install "%BUILD%" --prefix "%BUILD%\stage" --component app || goto :fail
"%ISCC%" /Q "%BUILD%\packaging\niveleer.iss" || goto :fail
popd
echo.
for %%f in ("%BUILD%\installer\*.exe") do echo Installer: %%~ff
exit /b 0

:fail
popd
echo Packaging failed. 1>&2
exit /b 1
