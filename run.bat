@echo off
rem Starts the overlay from the project folder so offsets.json is found.
setlocal
pushd "%~dp0"

if not exist build\nightfall.exe (
  echo [run] build\nightfall.exe is missing - run build.bat first
  popd
  pause
  exit /b 1
)

if not exist build\offsets.json copy /y offsets.json build\offsets.json >nul
build\nightfall.exe --no-console %*
popd
