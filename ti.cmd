@echo off
setlocal
set "system_launcher=%~dp0SystemShell.exe"
set "ti_launcher=%~dp0TrustedInstallerShell.exe"
if not exist "%system_launcher%" (
    >&2 echo [ti] SystemShell.exe was not found beside this command.
    exit /b 5
)
if not exist "%ti_launcher%" (
    >&2 echo [ti] TrustedInstallerShell.exe was not found beside this command.
    exit /b 5
)
"%system_launcher%" --wait "%ti_launcher%" %*
exit /b %errorlevel%
