@echo off
REM Builds Stager.exe with Visual Studio (2022 or newer).
REM Needs: Visual Studio Community with the "Desktop development with C++" workload.
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :novs
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :novs

call "%VSPATH%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release || goto :fail
cmake --build build || goto :fail
if not exist bin mkdir bin
copy /y build\Stager.exe bin\Stager.exe >nul
echo.
echo Done: bin\Stager.exe
pause
exit /b 0

:novs
echo Visual Studio with C++ tools was not found.
echo Install "Visual Studio Community" and tick "Desktop development with C++".
pause
exit /b 1

:fail
echo.
echo Build failed - scroll up for the first error.
pause
exit /b 1
