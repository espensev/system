[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [ValidateSet('x64', 'Win32')]
    [string]$Architecture = 'x64',

    [switch]$Clean,

    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSCommandPath
$buildRoot = Join-Path $root "out\build\$Architecture-$Configuration"
$distRoot = Join-Path $root "out\dist\$Architecture"

if ($Clean -and (Test-Path -LiteralPath $buildRoot)) {
    $resolvedRoot = [IO.Path]::GetFullPath($root)
    $resolvedBuild = [IO.Path]::GetFullPath($buildRoot)
    if (-not $resolvedBuild.StartsWith(
        $resolvedRoot + [IO.Path]::DirectorySeparatorChar,
        [StringComparison]::OrdinalIgnoreCase
    )) {
        throw "Refusing to clean a build directory outside the product root: $resolvedBuild"
    }
    Remove-Item -LiteralPath $resolvedBuild -Recurse -Force
}

$generatorArchitecture = if ($Architecture -eq 'Win32') { 'Win32' } else { 'x64' }

# The product has no third-party dependencies. An ambient vcpkg toolchain
# (CMAKE_TOOLCHAIN_FILE in the environment) would add a post-build
# "vcpkg z-applocal" step that fails whenever vcpkg.exe is not bootstrapped,
# so the configure explicitly runs with no toolchain file.
& cmake -S $root -B $buildRoot -A $generatorArchitecture -DBUILD_TESTING=ON -DCMAKE_TOOLCHAIN_FILE=
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed with exit code $LASTEXITCODE."
}

& cmake --build $buildRoot --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed with exit code $LASTEXITCODE."
}

if (-not $SkipTests) {
    & ctest --test-dir $buildRoot -C $Configuration --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        throw "CTest failed with exit code $LASTEXITCODE."
    }
}

& cmake --install $buildRoot --config $Configuration --prefix $distRoot
if ($LASTEXITCODE -ne 0) {
    throw "CMake install failed with exit code $LASTEXITCODE."
}

Write-Host "Product ready at $distRoot"
