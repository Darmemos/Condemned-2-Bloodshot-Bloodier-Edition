@echo off
setlocal
pushd "%~dp0Data" || exit /b 1
echo Checking multiplayer files and starting Bloodshot...
echo Keep this window open while playing.
echo First launch asks about optional local combat diagnostics.
".\python.exe" -I -B -u play.py direct
set "result=%errorlevel%"
popd
if not "%result%"=="0" (
  echo Multiplayer stopped. Check that the entire Multiplayer folder was extracted.
  pause
)
exit /b %result%
