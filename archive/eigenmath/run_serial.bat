@echo off
rem One click: the calculator serial helper (needs pyserial, bundled with the "py" launcher).
setlocal
cd /d "%~dp0"
where py >nul 2>&1
if errorlevel 1 (
    python tools\serial_helper.py %*
) else (
    py tools\serial_helper.py %*
)
if errorlevel 1 pause
