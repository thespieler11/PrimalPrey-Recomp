@echo off
rem Builds the mouse-fix dinput.dll (x86, static CRT) into build-v5 and the offline mapping test. Runs neither the game nor the DLL.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build-v5 mkdir build-v5
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /LD /I. /Fo:build-v5\ /Fe:build-v5\dinput.dll dinput_proxy.cpp mousefix.cpp bridge_core.cpp input.cpp /link /DEF:dinput.def user32.lib dxguid.lib || exit /b 1
cl /nologo /std:c++17 /EHsc /W3 /I. /Fo:build-v5\ /Fe:build-v5\mousefix_map_test.exe mousefix_map_test.cpp /link user32.lib || exit /b 1
echo built build-v5\dinput.dll and build-v5\mousefix_map_test.exe
