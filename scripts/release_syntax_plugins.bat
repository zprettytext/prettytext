@echo off
setlocal EnableExtensions
for %%I in ("%~dp0..") do set "REPO_ROOT=%%~fI"
set "CONFIG=FinalRelease"
set "NOBUILD="
:parse
if "%~1"=="" goto parsed
if /i "%~1"=="Release" set "CONFIG=Release"
if /i "%~1"=="FinalRelease" set "CONFIG=FinalRelease"
if /i "%~1"=="--no-build" set "NOBUILD=1"
shift
goto parse
:parsed
if "%R2_ACCESS_KEY_ID%"=="" echo [!] R2_ACCESS_KEY_ID is not set; upload will fail.
if "%R2_SECRET_ACCESS_KEY%"=="" echo [!] R2_SECRET_ACCESS_KEY is not set; upload will fail.
if "%R2_EENPOINT%"=="" if "%R2_ENDPOINT%"=="" echo [!] R2_EENPOINT is not set; upload will fail.
set "BUILD_FLAG="
if defined NOBUILD (
    echo [*] Skipping build, packaging existing %CONFIG% DLLs.
) else (
    set "BUILD_FLAG=--build"
)
cd /d "%REPO_ROOT%"
python "%REPO_ROOT%\scripts\build_syntax_plugins.py" %BUILD_FLAG% --config %CONFIG% --out "%REPO_ROOT%\release\syntax-plugins"
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%
python "%REPO_ROOT%\scripts\upload_syntax_plugins.py"
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%
echo [OK] tree-sitter plugins built, packaged and uploaded.
exit /b 0
