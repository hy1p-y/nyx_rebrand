@echo off
rem Builds LOADER_MAIN.NyxUi.dll (Nyx Panel in-game overlay) into the panel root.
if exist "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" (
  call "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul
) else (
  call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
)
cd /d "%~dp0"
cl /nologo /LD /O2 /MT /std:c++17 /EHsc /DUNICODE /D_UNICODE ^
   /I imgui /I imgui\backends /I . ^
   nyx_overlay.cpp nyx_hook.cpp nyx_ui_imgui.cpp nyx_esp_render.cpp nyx_aim_readonly.cpp ^
   imgui\imgui.cpp imgui\imgui_draw.cpp imgui\imgui_tables.cpp imgui\imgui_widgets.cpp ^
   imgui\backends\imgui_impl_win32.cpp imgui\backends\imgui_impl_dx11.cpp ^
   /link d3d11.lib dxgi.lib d3dcompiler.lib windowscodecs.lib ole32.lib user32.lib gdi32.lib dwmapi.lib ^
   /OUT:..\LOADER_MAIN.NyxUi.dll /IMPLIB:NyxUi.lib
echo BUILD_EXIT=%ERRORLEVEL%
