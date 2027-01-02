@echo off
chcp 65001 > nul
for %%I in ("%~dp0..\..\..") do set "REPO_ROOT=%%~fI"
if not defined PRETTYTEXT_SFTP_REMOTE (
    echo [X] PRETTYTEXT_SFTP_REMOTE is not set.
    echo     Example: set PRETTYTEXT_SFTP_REMOTE=:sftp,host=example.com,user=deploy,key_file=~/.ssh/id_rsa,known_hosts_file=none:/var/www/prettytext/client
    exit /b 1
)
rclone sync "%REPO_ROOT%\release\client" "%PRETTYTEXT_SFTP_REMOTE%" --transfers=4 -P
if %errorlevel% equ 0 (
    echo [sync] OK
) else (
    echo [sync] FAILED, exit code: %errorlevel%
    exit /b %errorlevel%
)
