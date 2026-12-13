@echo off
setlocal
cd /d "%~dp0" || exit /b 1
echo Read PHASE-1.md before starting. Both choices request fullscreen.
echo A  Stay in game for 90 seconds
echo B  Switch to Notepad at 30 seconds and return at 35
echo Q  Quit without launching
choice /c ABQ /n /m "Choose A, B or Q: "
if errorlevel 3 exit /b 0
if errorlevel 2 (
    set "arm=B"
) else if errorlevel 1 (
    set "arm=A"
) else (
    exit /b 1
)
python -c "from diagnose import play; raise SystemExit(play('%arm%'))"
set "result=%errorlevel%"
echo Launcher result %result%. Keep the run ID for your report.
pause
exit /b %result%
