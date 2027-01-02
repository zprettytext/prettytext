@echo off
setlocal EnableExtensions
for %%I in ("%~dp0..") do set "REPO_ROOT=%%~fI"

taskkill /F /IM prettytext.exe >nul 2>&1
if not exist "%APPDATA%\prettytext\file_index" mkdir "%APPDATA%\prettytext\file_index" >nul 2>&1
type nul > "%APPDATA%\prettytext\file_index\prettytext_srv.stop" 2>nul
timeout /t 2 /nobreak >nul
taskkill /F /IM prettytext_srv.exe >nul 2>&1
timeout /t 1 /nobreak >nul

if "%1"=="" (
    echo [*] No version parameter provided, automatically getting version...
    for /f "delims=" %%i in ('python "%REPO_ROOT%\scripts\get_version.py"') do set VERSION=%%i
) else (
    set VERSION=%1
)
echo current version: [%VERSION%]

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [X] vswhere.exe not found.
    exit /b 1
)
set "VSINSTALL="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo [X] Visual Studio with MSVC toolchain not found.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

python "%REPO_ROOT%\scripts\build_prettytext.py" %VERSION%
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

call MSBuild.exe "%REPO_ROOT%\build\PrettyText_New.slnx" /t:Rebuild /p:Configuration=FinalRelease /p:Platform=x64
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

python "%REPO_ROOT%\scripts\stage_runtime_deps.py" --config FinalRelease --vs-install "%VSINSTALL%"
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

python "%REPO_ROOT%\scripts\release_to_github.py" --src_folder "%REPO_ROOT%\bin\FinalRelease\x64" --version %VERSION%
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

python "%REPO_ROOT%\scripts\release_prettytext.py" %VERSION% 1
if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%

echo [OK] all done
exit /b 0
