@echo off
setlocal
rem ---------------------------------------------------------------
rem  One-click launcher for the 240x320 calculator simulator.
rem  Double-click to open the window; the console behind it shows the
rem  build log and the engine's text output.
rem
rem  From a console you can pass arguments through, for example:
rem     run_sim.bat --shot out.ppm --keys "1/3+1/6{ENTER}"
rem     run_sim.bat --scale 3
rem ---------------------------------------------------------------

cd /d "%~dp0"
title CAS calculator simulator (close the screen window to quit)

set "BASH=C:\msys64\usr\bin\bash.exe"
if not exist "%BASH%" set "BASH=bash"

rem Make sure the MSYS2 toolchain is reachable even from a minimal PATH.
set "PATH=C:\msys64\ucrt64\bin;C:\msys64\usr\bin;%PATH%"

echo Starting the calculator simulator (first run compiles the engine)...
"%BASH%" --noprofile --norc tools/run_sim.sh %*
set "RC=%ERRORLEVEL%"

if not "%RC%"=="0" (
  echo.
  echo The simulator exited with code %RC%.
  pause
)
endlocal
