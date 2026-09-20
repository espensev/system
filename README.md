# Windows Privileged Shells

A portable pair of Windows launchers for deliberate local administration:

- `SystemShell.exe` launches a program with an interactive
  `NT AUTHORITY\SYSTEM` token.
- `TrustedInstallerShell.exe` launches a program with the Windows Modules
  Installer service token.
- `systemshell.cmd` and `ti.cmd` are the short paired commands. They locate the
  executables beside themselves and forward the complete argument tail.
  `ti.cmd` deliberately enters through `SystemShell.exe` first so TI-token
  acquisition runs from a LocalSystem context instead of depending on the
  administrator account's optional debug privileges.

The product contains no account names, personal directories, terminal profiles,
portable-tool locations, certificates, or machine-specific configuration.

## Default behavior

With no arguments, either launcher opens `cmd.exe`. This is the only universal
Windows terminal fallback and does not depend on a Store package, a user
profile, or an installation outside Windows.

Use a shortcut when the desired shell is installed:

```cmd
systemshell --pwsh
systemshell --terminal
ti --powershell
ti --terminal -p "PowerShell"
```

Or pass any executable or supported script followed by its arguments:

```cmd
systemshell notepad.exe
systemshell wt.exe new-tab -p "PowerShell" -d "%CD%"
ti "%ProgramFiles%\Vendor\Admin Tool.exe" --mode repair
ti .\maintenance.cmd quiet "value with spaces"
systemshell .\inspect.ps1 -Detailed
```

Explicit `.cmd`, `.bat`, and `.ps1` targets are hosted automatically. Executable
names resolve through the caller's normal Windows command search. Relative and
absolute paths are accepted and normalized before the privileged token is used.
This also applies to `ti`: it resolves the target and any script host in the
caller's environment before switching to LocalSystem. The final child receives
its already resolved executable and arguments without searching LocalSystem's PATH.

For `.cmd` and `.bat` targets, arguments are literal values: shell operators
such as `&`, `|`, and `>` are quoted, and delayed expansion is disabled. Batch
paths and arguments containing a double quote, percent sign, carriage return,
or line feed are rejected before acquiring a token. Batch scripts remain
responsible for safely using their arguments. To deliberately supply command
processor syntax, use `--cmd /c` with an explicit command instead.

## Command contract

```text
<launcher> [launcher-options] [--] [target [target-arguments...]]

--cmd             Windows command processor
--powershell      Windows PowerShell
--pwsh            PowerShell 7
--terminal        Windows Terminal resolved from PATH
--cwd <directory> Child working directory
--wait            Wait and return the child's exit code
--help            Usage
--                Treat the next token as the target
```

Launcher options belong before the target. After a target or shell shortcut is
selected, every remaining token belongs to the child. This keeps terminal
arguments such as `new-tab`, `split-pane`, `-p`, and `-d` available without the
launcher needing to understand them.

The underlying `CreateProcessWithTokenW` API limits its command line to 1024
characters. Both launchers validate that limit and fail before acquiring a
privileged token if it is exceeded.
The paired `ti` command also checks its intermediate launch request against
that limit; its encoded request can be longer than the final child command.

## Build

Requirements:

- Windows 10 or 11
- CMake 3.24+
- Visual Studio 2022 or Build Tools with the Desktop development with C++
  workload and a Windows SDK

Build, test, and create a self-contained distribution:

```powershell
.\Build.ps1
```

Outputs are installed to `out\dist\x64`. Other useful forms:

```powershell
.\Build.ps1 -Configuration Debug
.\Build.ps1 -Architecture Win32
.\Build.ps1 -Clean
```

The build uses only paths derived from the checkout and the toolchain selected by
CMake. The installed folder contains the two executables, their paired `.cmd`
commands, and this README.

## Security model

Both executables request administrator elevation in their manifests. They
resolve and validate the complete launch request before acquiring a privileged
token.

`SystemShell.exe` duplicates the token of `winlogon.exe` in the active
interactive session and verifies that the donor token belongs to LocalSystem.

`TrustedInstallerShell.exe` starts the Windows Modules Installer service when
needed, verifies that its process token contains the TrustedInstaller service
SID, and duplicates that token for the requested child. Use `ti.cmd` for the
normal paired flow; direct executable invocation is intended for a caller that
already has sufficient token-inspection privileges.

These are powerful local administration tools. Keep the binaries in a
write-protected directory and do not expose them through an unattended service
or remotely callable endpoint.
