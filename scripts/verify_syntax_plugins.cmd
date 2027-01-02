@echo off
rem Double-click wrapper for verify_syntax_plugins.ps1.
rem
rem   verify_syntax_plugins.cmd                                  (double-click: pauses)
rem   verify_syntax_plugins.cmd -ExpectedPackType Min            (pauses)
rem   verify_syntax_plugins.cmd --no-pause -ExpectedPackType Full (no pause, for scripts/CI)
setlocal
set "PS1=%~dp0verify_syntax_plugins.ps1"
set "ARGS=%*"
set "PAUSE_AT_END=1"
if /i "%~1"=="--no-pause" (
    set "PAUSE_AT_END="
    set "ARGS=%ARGS:*--no-pause=%"
)

if not exist "%PS1%" (
    echo [X] script not found: "%PS1%"
    set "RC=1"
    goto :done
)

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%PS1%" %ARGS%
set "RC=%ERRORLEVEL%"

:done
echo.
echo Exit code: %RC%
if defined PAUSE_AT_END pause
exit /b %RC%
