<#
.SYNOPSIS
    EUVLab PR0-10 - standalone PR0 integration acceptance (PowerShell 5.1).

.DESCRIPTION
    Chains the frozen PR0 deliverables and reports five explicit PASS/FAIL
    checks. Nothing here modifies core/, ui/, CMakeLists.txt or any frozen
    contract; it only builds (via scripts/build_msvc.ps1 -SkipUi), stages
    artifacts into the system temp directory and runs read-only probes.

    Machine configuration (same as PR0-09 build script):
      - MSVC x64 toolset 14.44.35207 / Windows SDK 10.0.26100.0
      - cargo.exe: C:\Users\Admin\.cargo\bin\cargo.exe (1.99.1)
      - cl.exe / cargo are invoked by absolute path; INCLUDE/LIB are set by
        hand because vcvars64.bat cannot be used under this sandbox.

    Five checks (in order):
      1. euvcli version == euv_version() read through a temporary C ABI probe
      2. euvcli simulate --config data\examples\config_minimal.json -> valid
         JSON with ok=true and result.fidelity_level=L0
      3. cargo test --manifest-path ui\Cargo.toml with EUV_DLL_PATH set to
         euv.dll (includes load_kernel_via_env_and_read_version)
      4. unknown command -> NOT_IMPLEMENTED, destroyed handle -> INVALID_ARG
         (covered by the staged test_cli.exe from core/tests/test_cli.cpp)
      5. Rust kernel_version() == euvcli version (parsed from the --nocapture
         output of check 3)

    All new binaries are staged under $env:TEMP because some sandboxes refuse
    to execute freshly built binaries directly under the workspace tree.

.PARAMETER SkipBuild
    Reuse existing build_manual artifacts instead of calling build_msvc.ps1.

.PARAMETER MsvcRoot / SdkVersion / SdkRoot / Cargo
    Same overrides as scripts/build_msvc.ps1.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr0.ps1
#>

[CmdletBinding()]
param(
    [string]$MsvcRoot = "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207",
    [string]$SdkVersion = "10.0.26100.0",
    [string]$SdkRoot = "C:\Program Files (x86)\Windows Kits\10",
    [string]$Cargo = "C:\Users\Admin\.cargo\bin\cargo.exe",
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
# Keep UTF-8 text emitted by Rust/cargo readable when redirected to files.
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = New-Object System.Text.UTF8Encoding($false)

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build_manual'
$buildScript = Join-Path $PSScriptRoot 'build_msvc.ps1'
$stage = Join-Path $env:TEMP "euvlab_pr0_acceptance_$PID"
$cargoTarget = Join-Path $env:TEMP 'euvlab_pr0_acceptance_cargo_target'
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$script:failures = @()

function Add-Result {
    param([int]$Index, [string]$Title, [bool]$Passed, [string]$Detail)
    $tag = if ($Passed) { 'PASS' } else { 'FAIL' }
    Write-Host "$tag $Index. $Title"
    if ($Detail) { Write-Host "    $Detail" }
    if (-not $Passed) { $script:failures += "$Index $Title" }
}

function Invoke-Captured {
    param([string]$Exe, [string[]]$Arguments, [string]$WorkDir)
    $id = [guid]::NewGuid().ToString('N')
    $outFile = Join-Path $script:stage "out_$id.txt"
    $errFile = Join-Path $script:stage "err_$id.txt"
    # Do not use Start-Process here: some sandboxes expose both HTTPS_PROXY and
    # https_proxy, which makes .NET's ProcessStartInfo environment dictionary
    # throw on this PowerShell 5.1. The call operator inherits the env block
    # directly and avoids that collision.
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        Push-Location -LiteralPath $WorkDir
        & $Exe @Arguments > $outFile 2> $errFile
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
        $ErrorActionPreference = $previous
    }
    $so = if (Test-Path -LiteralPath $outFile) { [string](Get-Content -Raw -LiteralPath $outFile) } else { '' }
    $se = if (Test-Path -LiteralPath $errFile) { [string](Get-Content -Raw -LiteralPath $errFile) } else { '' }
    Remove-Item -LiteralPath $outFile, $errFile -Force -ErrorAction SilentlyContinue
    [pscustomobject]@{
        ExitCode = $code
        StdOut   = $so
        StdErr   = $se
        All      = $so + "`n" + $se
    }
}

try {
    # ---- Build (or reuse) ------------------------------------------------
    $required = @('euv.dll', 'euv.lib', 'euvcli.exe', 'test_cli.exe')
    $missing = @($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $build $_)) })
    if ($SkipBuild) {
        Write-Host '==> Build: -SkipBuild set, reusing existing build_manual artifacts'
        $buildOk = $true
    } elseif ($missing.Count -eq 0) {
        Write-Host '==> Build: calling build_msvc.ps1 -SkipUi (fresh C++ build + 5 C++ tests)'
        $b = Invoke-Captured -Exe 'powershell.exe' `
            -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript, '-SkipUi') `
            -WorkDir $repo
        $buildOk = $b.ExitCode -eq 0
        if ($b.All -match 'All 5 C\+\+ tests passed\.') {
            Write-Host '    build_msvc.ps1: All 5 C++ tests passed.'
        }
        if (-not $buildOk) {
            Write-Host "    build_msvc.ps1 exit=$($b.ExitCode)"
            Write-Host (($b.All -split "`n" | Select-Object -Last 12) -join "`n")
        }
    } else {
        Write-Host '==> Build: artifacts missing, calling build_msvc.ps1 -SkipUi'
        $b = Invoke-Captured -Exe 'powershell.exe' `
            -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript, '-SkipUi') `
            -WorkDir $repo
        $buildOk = $b.ExitCode -eq 0
        if (-not $buildOk) {
            Write-Host "    build_msvc.ps1 exit=$($b.ExitCode)"
            Write-Host (($b.All -split "`n" | Select-Object -Last 12) -join "`n")
        }
    }

    if (-not $buildOk) {
        Write-Host 'FAIL 0. build_msvc.ps1 -SkipUi'
        Write-Host 'PR0 ACCEPTANCE: FAIL (build prerequisite)'
        exit 1
    }

    foreach ($name in @('euv.dll', 'euv.lib', 'euvcli.exe', 'test_cli.exe')) {
        if (-not (Test-Path -LiteralPath (Join-Path $build $name))) {
            Write-Host "FAIL 0. missing build artifact: $name"
            Write-Host 'PR0 ACCEPTANCE: FAIL (build prerequisite)'
            exit 1
        }
    }

    # Stage all executables + DLL into the system temp directory.
    foreach ($name in @('euv.dll', 'euvcli.exe', 'test_cli.exe')) {
        Copy-Item -LiteralPath (Join-Path $build $name) -Destination (Join-Path $stage $name) -Force
    }
    $cli = Join-Path $stage 'euvcli.exe'
    $testCli = Join-Path $stage 'test_cli.exe'

    # ---- Temporary C ABI probe for euv_version() -------------------------
    $cl = Join-Path $MsvcRoot 'bin\Hostx64\x64\cl.exe'
    $sdkInclude = Join-Path $SdkRoot "Include\$SdkVersion"
    $sdkLib = Join-Path $SdkRoot "Lib\$SdkVersion"
    $env:INCLUDE = (@(
        (Join-Path $MsvcRoot 'include'),
        (Join-Path $sdkInclude 'ucrt'),
        (Join-Path $sdkInclude 'shared'),
        (Join-Path $sdkInclude 'um'),
        (Join-Path $sdkInclude 'winrt')
    ) -join ';')
    $env:LIB = (@(
        (Join-Path $MsvcRoot 'lib\x64'),
        (Join-Path $sdkLib 'ucrt\x64'),
        (Join-Path $sdkLib 'um\x64')
    ) -join ';')

    $probeSrc = Join-Path $stage 'euv_version_probe.cpp'
    $probeExe = Join-Path $stage 'euv_version_probe.exe'
    Set-Content -LiteralPath $probeSrc -Encoding ASCII -Value @(
        '#include <euv/api.h>',
        '#include <cstdio>',
        'int main() {',
        '    const char* v = euv_version();',
        '    std::printf("%s\n", v != nullptr ? v : "");',
        '    return v != nullptr ? 0 : 1;',
        '}'
    )
    $probeBuild = Invoke-Captured -Exe $cl -Arguments @(
        '/nologo', '/std:c++17', '/EHsc', '/W3',
        "/I$repo\core\include", "/Fe$probeExe", $probeSrc, "$build\euv.lib"
    ) -WorkDir $stage
    if ($probeBuild.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $probeExe)) {
        Write-Host 'FAIL 1. euvcli version == euv_version() (C ABI probe failed to build)'
        Write-Host (($probeBuild.All -split "`n" | Select-Object -Last 8) -join "`n")
        $script:failures += '1 euvcli version == euv_version()'
    }

    # ---- 1. CLI version vs C ABI version ---------------------------------
    $cliVersionRes = Invoke-Captured -Exe $cli -Arguments @('version') -WorkDir $repo
    $abiVersionRes = if (Test-Path -LiteralPath $probeExe) {
        Invoke-Captured -Exe $probeExe -Arguments @() -WorkDir $stage
    } else { $null }
    $cliVersion = ($cliVersionRes.StdOut).Trim()
    $abiVersion = if ($abiVersionRes) { ($abiVersionRes.StdOut).Trim() } else { '' }
    $v1 = $cliVersionRes.ExitCode -eq 0 -and $abiVersionRes -and $abiVersionRes.ExitCode -eq 0 `
        -and $cliVersion -eq $abiVersion -and $cliVersion -eq '0.1.0-pr0'
    Add-Result 1 'euvcli version == euv_version()' $v1 `
        "euvcli='$cliVersion'  C ABI probe='$abiVersion'  frozen version='0.1.0-pr0'"

    # ---- 2. simulate JSON -------------------------------------------------
    $configPath = Join-Path $repo 'data\examples\config_minimal.json'
    $sim = Invoke-Captured -Exe $cli -Arguments @('simulate', '--config', $configPath) -WorkDir $repo
    $parsed = $null
    try { $parsed = $sim.StdOut | ConvertFrom-Json } catch { $parsed = $null }
    $v2 = $sim.ExitCode -eq 0 -and $null -ne $parsed -and $parsed.ok -eq $true `
        -and $parsed.result.fidelity_level -eq 'L0'
    $jsonText = ($sim.StdOut).Trim()
    if ($jsonText.Length -gt 240) { $jsonText = $jsonText.Substring(0, 240) + '...' }
    Add-Result 2 'simulate returns valid JSON (ok=true, fidelity_level=L0)' $v2 `
        "exit=$($sim.ExitCode)  stdout=$jsonText"

    # ---- 3 + 5. cargo FFI smoke, Rust kernel_version() --------------------
    $env:EUV_DLL_PATH = (Resolve-Path -LiteralPath (Join-Path $build 'euv.dll')).Path
    $env:CARGO_TARGET_DIR = $cargoTarget
    $manifest = Join-Path $repo 'ui\Cargo.toml'
    Write-Host "==> cargo test --manifest-path $manifest -- --nocapture (EUV_DLL_PATH=$env:EUV_DLL_PATH)"
    $cargoRun = Invoke-Captured -Exe $Cargo `
        -Arguments @('test', '--manifest-path', $manifest, '--', '--nocapture') `
        -WorkDir (Join-Path $repo 'ui')

    $v3 = $cargoRun.ExitCode -eq 0 `
        -and $cargoRun.All -match 'load_kernel_via_env_and_read_version' `
        -and $cargoRun.All -match 'test result:\s*ok'
    $cargoTail = ($cargoRun.All -split "`n" | Where-Object { $_ -match 'test |test result|error' } | Select-Object -Last 6) -join ' | '
    Add-Result 3 'FFI smoke: cargo test with EUV_DLL_PATH (load_kernel_via_env_and_read_version)' $v3 `
        "exit=$($cargoRun.ExitCode)  $cargoTail"

    # Check 5 reuses the same cargo output; compute it now but print after 4.
    $ffiMatch = [regex]::Match($cargoRun.All, 'FFI[^\r\n]*?=\s*(\S+)')
    $rustVersion = if ($ffiMatch.Success) { $ffiMatch.Groups[1].Value.Trim() } else { '' }
    $v5 = $cargoRun.ExitCode -eq 0 -and $rustVersion -ne '' -and $rustVersion -eq $cliVersion

    # ---- 4. unknown command / destroyed handle ----------------------------
    $tc = Invoke-Captured -Exe $testCli -Arguments @() -WorkDir $repo
    $v4 = $tc.ExitCode -eq 0 -and $tc.All -match 'test_cli: all checks passed'
    Add-Result 4 'unknown command -> NOT_IMPLEMENTED; destroyed handle -> INVALID_ARG' $v4 `
        "test_cli.exe exit=$($tc.ExitCode); source=core/tests/test_cli.cpp::test_pr0_03_regressions()"

    # ---- 5. CLI/UI version consistency -----------------------------------
    Add-Result 5 'CLI/UI version consistency: Rust kernel_version() == euvcli version' $v5 `
        "Rust kernel_version()='$rustVersion'  euvcli version='$cliVersion'"

    # ---- Summary ----------------------------------------------------------
    if ($script:failures.Count -gt 0) {
        Write-Host "PR0 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR0 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Host "FAIL. unexpected error: $($_.Exception.Message)"
    Write-Host 'PR0 ACCEPTANCE: FAIL'
    exit 1
}
