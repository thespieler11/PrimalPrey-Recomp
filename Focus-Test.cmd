@echo off
cd /d "%~dp0"
echo Each test uses a fresh copy. Progress stays in that copy.
echo 1 Windowed   2 Fullscreen
choice /c 12 /m "Choose display mode"
if errorlevel 3 exit /b
if errorlevel 2 (set "mode=fullscreen") else (set "mode=windowed")
python diagnose.py focus-%mode% --route focus-switch
python report.py
pause
