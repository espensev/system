@echo off
setlocal
set "launcher=%~dp0SystemShell.exe"
if not exist "%launcher%" (
    >&2 echo [systemshell] SystemShell.exe was not found beside this command.
    exit /b 5
)
"%launcher%" %*
exit /b %errorlevel%
