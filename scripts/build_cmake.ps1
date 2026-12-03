<#
.SYNOPSIS
    EUVLab - CMake build track (PR0-09), with the sandbox proxy workaround.

.DESCRIPTION
    This is the CMake counterpart of scripts/build_msvc.ps1. It configures,
    builds and tests via CMake using the Visual Studio generator.

    WHY THIS SCRIPT EXISTS (root cause, found 2026-12-03):
      The sandbox injects proxy variables in BOTH upper and lower case
      (HTTP_PROXY/http_proxy, HTTPS_PROXY/https_proxy, NO_PROXY/no_proxy).
      On Windows the .NET ProcessStartInfo environment dictionary is
      case-insensitive, so MSBuild throws:
          MSB6001: System.ArgumentException: key already added (HTTP_PROXY / http_proxy)
      when it launches CL.exe for the compiler-identification step. CMake then
      misleadingly reports "No CMAKE_CXX_COMPILER could be found", even though
      MSVC is fully installed. Removing the lower-case variants with the .NET
      API (a plain $env:X = "" is NOT enough - the empty key still collides)
      makes CMake detect MSVC normally.

    Machine configuration this was verified on (2026-12-03):
      - MSVC toolset 14.44.35207 / Windows SDK 10.0.26100.0
      - CMake 3.20+, Visual Studio 17 2022 generator, x64
      - Generator was located via vswhere (no manual path needed).

.PARAMETER BuildDir
    CMake binary directory. Default: a system-temp directory, because this
    sandbox refuses to execute freshly built binaries under the workspace tree
    (they exit 5 before main()). Pass an absolute path to override, or use
    -UseInTreeBuildDir to place it under the repository root.

.PARAMETER Config
    Build configuration (default: Release).

.PARAMETER UseInTreeBuildDir
    Put the binary directory at <repo>\build_cmake instead of the system temp
    dir. Only use this where freshly built in-tree exes are executable.

.PARAMETER SkipProxyFix
    Do not clear lower-case proxy variables. Useful outside this sandbox.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_cmake.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_cmake.ps1 -Config Debug

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_cmake.ps1 -BuildDir 'C:\tmp\euvlab-build'
#>

[CmdletBinding()]
param(
    [string]$BuildDir = '',
    [string]$Config = 'Release',
    [switch]$UseInTreeBuildDir,
    [switch]$SkipProxyFix
)

$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
if ($BuildDir -ne '') {
    $binaryDir = $BuildDir
} elseif ($UseInTreeBuildDir) {
    $binaryDir = Join-Path $repo 'build_cmake'
} else {
    $binaryDir = Join-Path $env:TEMP "euvlab_cmake_build_$PID"
}

try {
    if (-not $SkipProxyFix) {
        # Use the .NET API: assigning $env:NAME = '' keeps an empty key that
        # still collides case-insensitively in ProcessStartInfo.
        foreach ($name in @('http_proxy', 'https_proxy', 'no_proxy')) {
            [System.Environment]::SetEnvironmentVariable($name, $null, 'Process')
        }
        Write-Host '==> Cleared lower-case proxy variables (MSBuild MSB6001 workaround)'
    }

    Write-Host "==> cmake -S $repo -B $binaryDir -G 'Visual Studio 17 2022' -A x64"
    & cmake -S $repo -B $binaryDir -G 'Visual Studio 17 2022' -A x64
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed with exit $LASTEXITCODE" }

    Write-Host "==> cmake --build $binaryDir --config $Config"
    & cmake --build $binaryDir --config $Config
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed with exit $LASTEXITCODE" }

    Write-Host "==> ctest --test-dir $binaryDir -C $Config --output-on-failure"
    & ctest --test-dir $binaryDir -C $Config --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "ctest failed with exit $LASTEXITCODE" }

    Write-Host 'PR0-09 CMake build track: DONE'
    exit 0
} catch {
    Write-Error $_
    exit 1
}
