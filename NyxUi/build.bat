@echo off
setlocal
rem Builds LOADER_MAIN.NyxUi.dll (Nyx Panel in-game overlay) into the panel root.
set "VCVARS="
for %%P in (
  "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
  "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
) do if exist %%P set "VCVARS=%%~P"

if "%VCVARS%"=="" (
  echo VCVARS64 not found - install Visual Studio Build Tools with the C++ workload.
  echo BUILD_EXIT=9009
  exit /b 9009
)
echo Using %VCVARS%
call "%VCVARS%" >nul

cd /d "%~dp0"
cl /nologo /LD /O2 /MT /std:c++17 /EHsc /DUNICODE /D_UNICODE ^
   /I imgui /I imgui\backends /I . /I oldesp /I oldesp\MinHook\include ^
   nyx_overlay.cpp nyx_hook.cpp nyx_esp.cpp nyx_old_esp.cpp nyx_ui_imgui.cpp ^
   oldesp\oldesp_mem.cpp ^
   oldesp\MinHook\src\hook.c oldesp\MinHook\src\buffer.c oldesp\MinHook\src\trampoline.c oldesp\MinHook\src\hde\hde32.c oldesp\MinHook\src\hde\hde64.c ^
   imgui\imgui.cpp imgui\imgui_draw.cpp imgui\imgui_tables.cpp imgui\imgui_widgets.cpp ^
   imgui\backends\imgui_impl_win32.cpp imgui\backends\imgui_impl_dx11.cpp ^
   /link d3d11.lib dxgi.lib d3dcompiler.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib dwmapi.lib ^
   /OUT:..\LOADER_MAIN.NyxUi.dll /IMPLIB:NyxUi.lib
echo BUILD_EXIT=%ERRORLEVEL%
