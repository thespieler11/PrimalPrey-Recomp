@echo off
rem Primal Prey Recomp v0.1.0 - setup step run by RecompLauncher (also runnable by hand).
rem Copies the player's OWN Primal Prey folder into the launcher's data folder, then adds the display/mouse fix there.
rem The player's original folder is only read, never changed. Writes only under %RECOMPLAUNCHER_DATA%.
setlocal EnableExtensions
set "HERE=%~dp0"
set "GAME="
set "DGV="
:parse
if "%~1"=="" goto parsed
set "A=%~1"
if /I "%A:~0,7%"=="--game=" set "GAME=%A:~7%"
if /I "%A:~0,11%"=="--dgvoodoo=" set "DGV=%A:~11%"
shift
goto parse
:parsed
if defined GAME if "%GAME:~-1%"=="\" set "GAME=%GAME:~0,-1%"
if defined DGV if "%DGV:~-1%"=="\" set "DGV=%DGV:~0,-1%"
if not defined RECOMPLAUNCHER_DATA (
  echo RECOMPLAUNCHER_DATA is not set. Run this from RecompLauncher, or set it to an empty folder first.
  exit /b 1
)
if not defined GAME (
  echo wrong-input game No Primal Prey folder was given.
  exit /b 1
)
if not exist "%GAME%\PrimalPrey.exe" (
  echo wrong-input game PrimalPrey.exe was not found in that folder. Pick the folder where you installed Primal Prey.
  exit /b 1
)
if not defined DGV (
  echo wrong-input dgvoodoo No dgVoodoo2 folder was given.
  exit /b 1
)
if not exist "%DGV%\DDraw.dll" (
  echo wrong-input dgvoodoo DDraw.dll was not found. Pick the MS\x86 folder of the official dgVoodoo2 download.
  exit /b 1
)
if not exist "%DGV%\D3DImm.dll" (
  echo wrong-input dgvoodoo D3DImm.dll was not found. Pick the MS\x86 folder of the official dgVoodoo2 download.
  exit /b 1
)
set "DEST=%RECOMPLAUNCHER_DATA%\PrimalPrey"
echo progress 0.05 Copying your Primal Prey folder (only newer or missing files, your saves in the copy are kept)
if not exist "%DEST%" mkdir "%DEST%"
xcopy "%GAME%\*" "%DEST%\" /E /I /D /Y /Q >nul
if errorlevel 1 (
  echo Copying your Primal Prey folder failed. Check free disk space, then press Set Up again.
  exit /b 1
)
echo progress 0.7 Adding dgVoodoo2 DirectDraw files
copy /Y "%DGV%\DDraw.dll" "%DEST%\DDraw.dll" >nul || (echo Could not copy DDraw.dll. & exit /b 1)
copy /Y "%DGV%\D3DImm.dll" "%DEST%\D3DImm.dll" >nul || (echo Could not copy D3DImm.dll. & exit /b 1)
echo progress 0.85 Adding the display and mouse fix
if exist "%DEST%\dinput.dll" if not exist "%DEST%\dinput.dll.original" copy /Y "%DEST%\dinput.dll" "%DEST%\dinput.dll.original" >nul
if exist "%DEST%\dgVoodoo.conf" if not exist "%DEST%\dgVoodoo.conf.original" copy /Y "%DEST%\dgVoodoo.conf" "%DEST%\dgVoodoo.conf.original" >nul
copy /Y "%HERE%dinput.dll" "%DEST%\dinput.dll" >nul || (echo Could not copy dinput.dll. & exit /b 1)
copy /Y "%HERE%dgVoodoo.conf" "%DEST%\dgVoodoo.conf" >nul || (echo Could not copy dgVoodoo.conf. & exit /b 1)
copy /Y "%HERE%mousefix.forcewindow" "%DEST%\mousefix.forcewindow" >nul || (echo Could not copy mousefix.forcewindow. & exit /b 1)
echo progress 1 Done
exit /b 0
