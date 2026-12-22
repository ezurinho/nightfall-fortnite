@echo off
setlocal
pushd "%~dp0"
set "VS="
if exist "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" set "VS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
if not defined VS if exist "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" set "VS=C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
rem Any other Visual Studio 18/17/16 install (or image, or BuildTools layout) is found through vswhere.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not defined VS if exist "%VSWHERE%" for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if not defined VS if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VS=%%I\VC\Auxiliary\Build\vcvars64.bat"
if not defined VS (
  echo [preview] vcvars64.bat not found
  popd
  exit /b 1
)
call "%VS%" >nul
if errorlevel 1 popd & exit /b 1

if not exist build mkdir build
cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD ^
  /I src /I third_party/imgui /I third_party/imgui/backends /I third_party/json ^
  src\preview.cpp src\config.cpp src\render.cpp src\modes.cpp src\selfupdate.cpp src\fonts_poppins.cpp ^
  build\imgui.obj build\imgui_draw.obj build\imgui_tables.obj build\imgui_widgets.obj ^
  build\imgui_impl_dx11.obj build\imgui_impl_win32.obj ^
  /Fe:build\nightfall-preview.exe /Fo:build\ ^
  /link d3d11.lib dxgi.lib user32.lib gdi32.lib shell32.lib urlmon.lib ole32.lib winhttp.lib bcrypt.lib advapi32.lib
if errorlevel 1 popd & exit /b 1
build\nightfall-preview.exe build\menu-preview
popd
endlocal
