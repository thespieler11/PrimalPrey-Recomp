@echo off
cd /d "%~dp0"
echo 1 Original settings   2 Windowed   3 No 3D sound   4 Sound off
choice /c 1234 /m "Select test copy"
if errorlevel 5 exit /b
if errorlevel 4 (set "profile=silent") else if errorlevel 3 (set "profile=stereo") else if errorlevel 2 (set "profile=windowed") else (set "profile=baseline")
python diagnose.py %profile% --route manual
pause
