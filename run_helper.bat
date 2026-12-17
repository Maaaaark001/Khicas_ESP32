@echo off
rem One click: KhiCAS host helper (TI-84 Plus CE keypad + serial terminal + AnySearch).
rem Needs pyserial + pillow (pip install pyserial pillow).
rem Arguments pass through, e.g.  run_helper.bat --selftest
setlocal
cd /d "%~dp0"
where py >nul 2>&1
if errorlevel 1 (
    python tools\khicas_helper.py %*
) else (
    py tools\khicas_helper.py %*
)
if errorlevel 1 pause
endlocal
