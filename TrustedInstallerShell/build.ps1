[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [ValidateSet('x64', 'Win32')]
    [string]$Platform = 'x64',

    [ValidateSet('Build', 'Rebuild', 'Clean')]
    [string]$Target = 'Build',

    [ValidateSet('quiet', 'minimal', 'normal', 'detailed', 'diagnostic')]
    [string]$Verbosity = 'minimal'
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $PSCommandPath
$Project = Join-Path $Root 'TrustedInstallerShell\TrustedInstallerShell.vcxproj'

function Resolve-MSBuild {
    $fromPath = Get-Command msbuild -ErrorAction SilentlyContinue
    if ($fromPath) {
        return $fromPath.Source
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $found = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' |
            Select-Object -First 1
        if ($found) {
            return $found
        }
    }

    throw 'MSBuild.exe was not found. Install Visual Studio Build Tools with the C++ workload.'
}

function Add-ProcessArguments {
    param(
        [Parameter(Mandatory)]
        [System.Diagnostics.ProcessStartInfo]$ProcessStartInfo,

        [Parameter(Mandatory)]
        [string[]]$Arguments
    )

    $argumentListProperty = $ProcessStartInfo.GetType().GetProperty('ArgumentList')
    if ($argumentListProperty) {
        foreach ($argument in $Arguments) {
            [void]$ProcessStartInfo.ArgumentList.Add($argument)
        }
        return
    }

    $ProcessStartInfo.Arguments = ($Arguments | ForEach-Object {
        if ($_ -notmatch '[\s"]') {
            $_
        }
        else {
            '"' + ($_ -replace '"', '\"') + '"'
        }
    }) -join ' '
}

function Copy-CleanEnvironment {
    param(
        [Parameter(Mandatory)]
        [System.Diagnostics.ProcessStartInfo]$ProcessStartInfo
    )

    $pathValue = (Get-Item Env:PATH).Value
    $ProcessStartInfo.EnvironmentVariables.Clear()

    foreach ($entry in [Environment]::GetEnvironmentVariables('Process').GetEnumerator()) {
        $name = [string]$entry.Key
        if ($name -ieq 'Path') {
            continue
        }

        if (-not $ProcessStartInfo.EnvironmentVariables.ContainsKey($name)) {
            $ProcessStartInfo.EnvironmentVariables[$name] = [string]$entry.Value
        }
    }

    $ProcessStartInfo.EnvironmentVariables['Path'] = $pathValue
}

$msbuild = Resolve-MSBuild
$arguments = @(
    $Project,
    "/t:$Target",
    '/m',
    "/p:Configuration=$Configuration",
    "/p:Platform=$Platform",
    "/v:$Verbosity"
)

Write-Host "Building $Configuration|$Platform using $msbuild"

$psi = [System.Diagnostics.ProcessStartInfo]::new()
$psi.FileName = $msbuild
$psi.WorkingDirectory = $Root
$psi.UseShellExecute = $false

Copy-CleanEnvironment -ProcessStartInfo $psi
Add-ProcessArguments -ProcessStartInfo $psi -Arguments $arguments

$process = [System.Diagnostics.Process]::Start($psi)
$process.WaitForExit()

if ($process.ExitCode -ne 0) {
    throw "MSBuild failed with exit code $($process.ExitCode)."
}

$artifact = Join-Path $Root "TrustedInstallerShell\$Platform\$Configuration\TrustedInstallerShell.exe"
if ($Platform -eq 'Win32') {
    $artifact = Join-Path $Root "TrustedInstallerShell\$Configuration\TrustedInstallerShell.exe"
}

if (Test-Path -LiteralPath $artifact) {
    Write-Host "Built $artifact"
}
