# Windows Privileged Shells

Windows C++ utilities for privileged shell workflows.

## Projects

- `ConsoleApplication1` - legacy/example SYSTEM launch experiment.
- `TrustedInstallerShell` - launches PowerShell 7 as `NT SERVICE\TrustedInstaller` when available, otherwise falls back to `cmd.exe`.

## Build

`TrustedInstallerShell/build.ps1` builds `TrustedInstallerShell` with MSBuild when Visual Studio Build Tools with the C++ workload are installed:

```powershell
.\TrustedInstallerShell\build.ps1 -Configuration Release -Platform x64
```
