@echo off
rem Primal Prey Recomp v0.1.0 - starts the fixed copy that Prepare-PrimalPrey.cmd made in the launcher's data folder.
setlocal
if not defined RECOMPLAUNCHER_DATA set "RECOMPLAUNCHER_DATA=%~dp0recompdata"
set "GAMEDIR=%RECOMPLAUNCHER_DATA%\PrimalPrey"
if not exist "%GAMEDIR%\PrimalPrey.exe" (
  echo Primal Prey has not been set up yet. Press Set Up in RecompLauncher first.
  exit /b 1
)
pushd "%GAMEDIR%"
PrimalPrey.exe
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
