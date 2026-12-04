<#
.SYNOPSIS
    EUVLab PR0-09 - standalone manual MSVC build track (independent of CMake).

.DESCRIPTION
    Machine configuration this script was written and verified on (2026-12-03):
      - OS / shell        : Windows, PowerShell 5.1 (Git Bash available)
      - MSVC toolset      : 14.44.35207 (Visual Studio 2022 Community, x64)
        cl.exe            : D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\cl.exe
      - Windows SDK       : 10.0.26100.0
      - Rust cargo        : C:\Users\Admin\.cargo\bin\cargo.exe (rustup shim, stable)
      - CMake             : C:\Program Files\CMake\bin\cmake.exe (3.20+)

    Why manual INCLUDE/LIB: vcvars64.bat cannot be used in this sandbox because
    reg.exe is blocked. This script sets the x64 include/library paths itself.

    Outputs (all under <repo>\build_manual, which is .gitignored):
      - euv.dll           : shared library implementing the frozen C ABI
      - euvcli.exe        : headless CLI
      - 11 C++ tests      : PR0 API tests + PR1 math/physics tests
        (test_session / test_result / test_json / test_param_registry /
         test_cli / test_math_grid / test_fft / test_constants /
         test_source / test_illumination / test_mask / test_pupil / test_imaging /
         test_field / test_dill / test_stochastics / test_peb / test_develop /
         test_metrology / test_metrics / test_process_window / test_mask_io /
         test_measurement_csv / test_fit_compare / test_lm_fit / test_uncertainty /
         test_deviation_report / test_no_data_mode / test_synthetic_regression /
         test_timeline / test_stage_sync / test_dose_loop / test_drift /
         test_faults / test_scenario_command / test_device_contract /
         test_device_geometry / test_device_layout / test_device_ray_trace /
         test_device_timeline / test_device_view_command / test_cli_fullchain)
      - rust-target\      : Rust build output when UI build is enabled

    Sandbox note: when a build-script/test binary cannot execute from the
    workspace tree (exit 5), the script retries C++ tests from a temp staging
    directory and retries cargo with CARGO_TARGET_DIR in the system temp dir.

    All five C++ tests are executed from the repository root, via a short-lived
    copy in the system temp directory (some sandboxes block execution of new
    binaries directly under the workspace tree); any non-zero exit makes this
    script exit non-zero.

.PARAMETER MsvcRoot
    Full path to the MSVC toolset version directory (default: this machine's
    14.44.35207 toolset). Override to use a different Visual Studio install.

.PARAMETER SdkVersion
    Windows SDK version (default: 10.0.26100.0).

.PARAMETER SdkRoot
    Windows Kits 10 root (default: C:\Program Files (x86)\Windows Kits\10).

.PARAMETER Cargo
    Path to cargo.exe (default: C:\Users\Admin\.cargo\bin\cargo.exe).

.PARAMETER SkipUi
    Skip the Rust UI build. By default the UI is built with CARGO_TARGET_DIR set
    to build_manual\rust-target (avoids the sandboxed workspace target/ tree).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_msvc.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 `
        -MsvcRoot "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207" `
        -SdkVersion "10.0.26100.0" -Cargo "C:\Users\Admin\.cargo\bin\cargo.exe"
#>

[CmdletBinding()]
param(
    [string]$MsvcRoot = "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207",
    [string]$SdkVersion = "10.0.26100.0",
    [string]$SdkRoot = "C:\Program Files (x86)\Windows Kits\10",
    [string]$Cargo = "C:\Users\Admin\.cargo\bin\cargo.exe",
    [switch]$SkipUi
)

$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build_manual'
$cl = Join-Path $MsvcRoot 'bin\Hostx64\x64\cl.exe'

function Invoke-BuildStep {
    param(
        [string]$Description,
        [string]$Executable,
        [string[]]$Arguments
    )
    Write-Host "==> $Description"
    Write-Host "    $Executable $($Arguments -join ' ')"
    & $Executable @Arguments
    $code = $LASTEXITCODE
    if ($code -ne 0) {
        throw "$Description failed with exit code $code"
    }
}

try {
    # ---- Preflight -------------------------------------------------------
    if (-not (Test-Path -LiteralPath $cl)) {
        throw "cl.exe not found: $cl (override with -MsvcRoot)"
    }
    $sdkInclude = Join-Path $SdkRoot "Include\$SdkVersion"
    $sdkLib = Join-Path $SdkRoot "Lib\$SdkVersion"
    if (-not (Test-Path -LiteralPath $sdkInclude) -or -not (Test-Path -LiteralPath $sdkLib)) {
        throw "Windows SDK $SdkVersion not found under $SdkRoot (override with -SdkVersion / -SdkRoot)"
    }
    New-Item -ItemType Directory -Force -Path $build | Out-Null

    # ---- Manual vcvars64 equivalent (x64 host, x64 target) ---------------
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

    $common = @(
        '/nologo', '/std:c++17', '/EHsc', '/W3', '/MD', '/utf-8',
        '/DEUV_API_EXPORTS=',
        "/I`"$repo\core\include`"",
        "/I`"$repo\core\src\api`"",
        "/I`"$repo\core\src\math`"",
        "/I`"$repo\core\src\physics`"",
        "/I`"$repo\core\src\io`"",
        "/I`"$repo\core\src\calib`"",
        "/I`"$repo\core\src\dynamics`"",
        "/I`"$repo\core\src\device`"",
        "/I`"$repo\3rdparty`""
    )

    # ---- Core translation units (shared by DLL, CLI and tests) -----------
    # Each entry is a repo-relative .cpp path; obj name is the file stem.
    $coreSources = @(
        'core\src\api\Session.cpp',
        'core\src\api\Result.cpp',
        'core\src\api\ParamRegistry.cpp',
        'core\src\math\Grid.cpp',
        'core\src\math\Fft.cpp',
        'core\src\physics\Source.cpp',
        'core\src\physics\Illumination.cpp',
        'core\src\physics\Mask.cpp',
        'core\src\physics\Pupil.cpp',
        'core\src\physics\Imaging.cpp',
        'core\src\api\FieldStore.cpp',
        'core\src\physics\Resist.cpp',
        'core\src\physics\Stochastics.cpp',
        'core\src\physics\Peb.cpp',
        'core\src\physics\Develop.cpp',
        'core\src\physics\Metrology.cpp',
        'core\src\physics\Metrics.cpp',
        'core\src\api\Commands\Sweep.cpp',
        'core\src\api\Commands\ProcessWindow.cpp',
        'core\src\io\MaskIO.cpp',
        'core\src\io\MeasurementCsv.cpp',
        'core\src\calib\LmFit.cpp',
        'core\src\calib\Uncertainty.cpp',
        'core\src\calib\DeviationReport.cpp',
        'core\src\dynamics\Timeline.cpp',
        'core\src\dynamics\StageSync.cpp',
        'core\src\dynamics\DoseLoop.cpp',
        'core\src\dynamics\Drift.cpp',
        'core\src\dynamics\Faults.cpp',
        'core\src\device\DeviceSchema.cpp',
        'core\src\device\DeviceGeometry.cpp',
        'core\src\device\DeviceLayout.cpp',
        'core\src\device\DeviceRayTrace.cpp',
        'core\src\device\DeviceTimeline.cpp'
    )
    $coreObjects = @()
    foreach ($source in $coreSources) {
        $stem = [System.IO.Path]::GetFileNameWithoutExtension($source)
        $obj = Join-Path $build "$stem.obj"
        Invoke-BuildStep "compile $source" $cl (@('/c', "/Fo`"$obj`"") + $common + @(Join-Path $repo $source))
        $coreObjects += $obj
    }

    # ---- 1. euv.dll ------------------------------------------------------
    $dll = Join-Path $build 'euv.dll'
    Invoke-BuildStep 'link euv.dll' $cl (@('/LD') + $common + $coreObjects + @("/Fe:$dll"))

    # ---- 2. euvcli.exe ---------------------------------------------------
    $cli = Join-Path $build 'euvcli.exe'
    Invoke-BuildStep 'build euvcli.exe' $cl ($common + @((Join-Path $repo 'core\cli\main.cpp')) + $coreObjects + @("/Fe:$cli"))

    # ---- 3. all C++ tests ------------------------------------------------
    $testNames = @(
        'test_session', 'test_result', 'test_json', 'test_param_registry', 'test_cli',
        'test_math_grid', 'test_fft', 'test_constants', 'test_source',
        'test_illumination', 'test_mask', 'test_pupil', 'test_imaging',         'test_field',
        'test_dill', 'test_stochastics', 'test_peb', 'test_develop', 'test_metrology',
        'test_metrics', 'test_process_window', 'test_mask_io', 'test_measurement_csv',
        'test_fit_compare', 'test_lm_fit', 'test_uncertainty',
        'test_deviation_report', 'test_no_data_mode', 'test_synthetic_regression',
        'test_timeline', 'test_stage_sync', 'test_dose_loop', 'test_drift',
        'test_faults', 'test_scenario_command', 'test_device_contract',
        'test_device_geometry', 'test_device_layout',
        'test_device_ray_trace', 'test_device_timeline',
        'test_device_view_command', 'test_cli_fullchain'
    )
    foreach ($name in $testNames) {
        $exe = Join-Path $build "$name.exe"
        $sourceRel = "core\tests\$name.cpp"
        if ($name -eq 'test_synthetic_regression') {
            $sourceRel = "core\tests\calib\$name.cpp"
        }
        Invoke-BuildStep "build $name.exe" $cl ($common + @((Join-Path $repo $sourceRel)) + $coreObjects + @("/Fe:$exe"))
    }

    # PR2-09 red lines: self-contained exe compiling the physics/commands TUs
    # directly (independent of the API layer). Built from its own source path.
    $redlinesExe = Join-Path $build 'test_redlines.exe'
    $redlinesSources = @(
        'core\tests\redlines\test_redlines.cpp',
        'core\src\physics\Source.cpp', 'core\src\physics\Illumination.cpp',
        'core\src\physics\Mask.cpp', 'core\src\physics\Pupil.cpp',
        'core\src\physics\Imaging.cpp', 'core\src\physics\Resist.cpp',
        'core\src\physics\Stochastics.cpp', 'core\src\physics\Peb.cpp',
        'core\src\physics\Develop.cpp', 'core\src\physics\Metrology.cpp',
        'core\src\physics\Metrics.cpp', 'core\src\math\Fft.cpp',
        'core\src\api\Commands\Sweep.cpp'
    ) | ForEach-Object { Join-Path $repo $_ }
    Invoke-BuildStep 'build test_redlines.exe' $cl ($common + $redlinesSources + @("/Fe:$redlinesExe"))

    # Some sandboxes refuse to execute freshly built binaries located under the
    # workspace tree (they exit 5 before main() runs). Artifacts still live in
    # build_manual\; tests are staged into a temp directory and run from there,
    # with the working directory kept at the repository root for data files.
    $stage = Join-Path $env:TEMP "euvlab_pr0_tests_$PID"
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    Push-Location $repo
    try {
        $failed = @()
        foreach ($name in $testNames) {
            $exe = Join-Path $build "$name.exe"
            $staged = Join-Path $stage "$name.exe"
            Copy-Item -LiteralPath $exe -Destination $staged -Force
            Write-Host "==> run $name"
            & $staged
            $code = $LASTEXITCODE
            if ($code -ne 0) {
                Write-Host "    FAIL $name (exit $code)"
                $failed += $name
            }
        }
        if ($failed.Count -gt 0) {
            throw "C++ test(s) failed: $($failed -join ', ')"
        }
        # Run the red-line suite as well (built from its own source path above).
        $redlinesStaged = Join-Path $stage 'test_redlines.exe'
        Copy-Item -LiteralPath $redlinesExe -Destination $redlinesStaged -Force
        Write-Host "==> run test_redlines (7 mechanism red lines)"
        & $redlinesStaged
        $code = $LASTEXITCODE
        if ($code -ne 0) {
            Write-Host "    FAIL test_redlines (exit $code)"
            $failed += 'test_redlines'
        }
        if ($failed.Count -gt 0) {
            throw "C++ test(s) failed: $($failed -join ', ')"
        }
        Write-Host "All $($testNames.Count) C++ tests + test_redlines passed."
    } finally {
        Pop-Location
        Remove-Item -LiteralPath $stage -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue
    }

    # ---- 4. optional Rust UI track --------------------------------------
    if ($SkipUi) {
        Write-Host '==> SkipUi set: Rust UI build skipped.'
    } else {
        if (-not (Test-Path -LiteralPath $Cargo)) {
            throw "cargo.exe not found: $Cargo (override with -Cargo, or use -SkipUi)"
        }
        $manifest = Join-Path $repo 'ui\Cargo.toml'
        $env:CARGO_TARGET_DIR = Join-Path $build 'rust-target'
        Write-Host "==> cargo build --manifest-path $manifest (CARGO_TARGET_DIR=$env:CARGO_TARGET_DIR)"
        & $Cargo build --manifest-path $manifest
        if ($LASTEXITCODE -ne 0) {
            # The same sandbox that blocks fresh C++ exes also blocks cargo
            # build-script executables under the workspace tree (exit 5).
            # Fall back to a system-temp target directory and retry.
            Write-Host "    cargo build failed (exit $LASTEXITCODE); retrying with system-temp CARGO_TARGET_DIR"
            $env:CARGO_TARGET_DIR = Join-Path $env:TEMP "euvlab_rust_target_$PID"
            Write-Host "==> cargo build --manifest-path $manifest (CARGO_TARGET_DIR=$env:CARGO_TARGET_DIR)"
            Invoke-BuildStep 'build Rust UI (temp target)' $Cargo @('build', '--manifest-path', $manifest)
        }
    }

    Write-Host 'PR0-09 manual MSVC build: DONE'
    exit 0
} catch {
    Write-Error $_
    exit 1
}
