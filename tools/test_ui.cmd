@echo off
setlocal
rem Run from a Visual Studio x64 developer command prompt.
pushd "%~dp0.." || exit /b 1
if not exist build\ui-tests mkdir build\ui-tests
cl /nologo /std:c++20 /utf-8 /EHsc /UNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
  /Iinclude /Iext\imgui /Fo:build\ui-tests\ /Fe:build\ui-tests\ui_tests.exe ^
  tools\ui_tests.cpp src\menu\settings.cpp ext\imgui\imgui.cpp ext\imgui\imgui_draw.cpp ^
  ext\imgui\imgui_tables.cpp ext\imgui\imgui_widgets.cpp ext\imgui\backends\imgui_impl_win32.cpp user32.lib imm32.lib
if errorlevel 1 (popd & exit /b 1)
build\ui-tests\ui_tests.exe
set "result=%errorlevel%"
popd
exit /b %result%
