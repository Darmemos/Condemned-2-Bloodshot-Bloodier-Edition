@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
if not defined C2_PYTHON set "C2_PYTHON=python"
"%C2_PYTHON%" -B tools\stage_multiplayer.py || exit /b 1
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR exit /b 1
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul
if errorlevel 1 exit /b 1
set "PATH=%VSDIR%\VC\Tools\Llvm\x64\bin;%PATH%"
set "D=%CD%\out\build\release\_deps"
set "ROOT=%CD%"
cd /d out\build\multiplayer\source || exit /b 1
cmake --preset release -B ..\native -DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_SOURCE_DIR_FFMPEG="%ROOT%\.deps\ffmpeg\ffmpeg-n8.1-latest-win64-lgpl-shared-8.1" -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS="%ROOT%\.deps\tomlplusplus" -DFETCHCONTENT_SOURCE_DIR_IMGUI="%D%\imgui-src" -DFETCHCONTENT_SOURCE_DIR_SDL3="%D%\sdl3-src" -DFETCHCONTENT_SOURCE_DIR_DXC="%D%\dxc-src" -DFETCHCONTENT_SOURCE_DIR_VULKAN_HEADERS="%D%\vulkan_headers-src"
if errorlevel 1 exit /b 1
cmake --build ..\native --parallel 10 --target Condemned2 Condemned2ShaderPrep Condemned2Play Arch02 %*
exit /b %errorlevel%
