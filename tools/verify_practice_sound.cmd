@echo off
setlocal
cd /d "%~dp0.."
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR exit /b 1
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul
if errorlevel 1 exit /b 1
if not exist out\tools mkdir out\tools
rem Use the game's generated hash and bank lookup with deterministic random input.
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; $s=Get-Content -Raw generated/game/ppc_recomp.43.cpp; $parts=foreach($fn in 'static void local_sub_821129C8(PPCContext& __restrict ctx, uint8_t* base) {','PPC_FUNC(__imp__sub_8268E790) {') { $pos=$s.IndexOf($fn); $start=$s.LastIndexOf('#define PPC_SPILL ',$pos); $end=$s.IndexOf('#undef PPC_RELOAD',$pos); $s.Substring($start,$end-$start+17) }; Set-Content -Encoding ascii out/tools/practice_lookup.inc $parts"
if errorlevel 1 exit /b 1
"%VSDIR%\VC\Tools\Llvm\x64\bin\clang++.exe" -std=c++20 -D_CRT_SECURE_NO_WARNINGS -O1 -Isdk/runtime -Igenerated/game -Isrc -Iout/tools -I.deps/ffmpeg/ffmpeg-n8.1-latest-win64-lgpl-shared-8.1/include -ffunction-sections -fdata-sections tools/test_practice_sound.cpp sdk/runtime/kernel/crypto.cpp sdk/runtime/app/game_files.cpp sdk/runtime/xex/lzx.cpp sdk/runtime/kernel/disc.cpp sdk/runtime/audio/xma_decoder.cpp -fuse-ld=lld -luser32 -lbcrypt -o out/tools/test_practice_sound.exe
if errorlevel 1 exit /b 1
set "PATH=%CD%\out\build\release;%PATH%"
out\tools\test_practice_sound.exe %*
exit /b %errorlevel%
