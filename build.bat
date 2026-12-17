@echo off
rem Builds the layer and runs its checks. Needs the Visual Studio C++ build tools (any recent version).
rem You only need this if you change src\layer.cpp: bin\kbm-vr-layer.dll is already built.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ build tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /std:c++17 /O2 /MT /W3 /EHsc /LD /Fobuild\ /Febuild\kbm-vr-layer.dll src\layer.cpp user32.lib || exit /b 1
cl /nologo /std:c++17 /O2 /MT /W3 /EHsc /Fobuild\ /Febuild\kbm-test.exe src\test.cpp user32.lib || exit /b 1
copy /y build\kbm-vr-layer.dll bin\ >nul || exit /b 1
cd build
.\kbm-test.exe
