<#
.SYNOPSIS
    EUVLab PR4 integration acceptance (PowerShell 5.1, ASCII-only source).

.DESCRIPTION
    Prints five explicit PASS/FAIL checks and exits 0 only when all five pass.

      1. build_msvc.ps1 -SkipUi: all C++ tests + redlines 7/7 PASS.
      2. Synthetic regression: staged test_synthetic_regression.exe recovers
         all four fittable parameters within pre-declared tolerances.
      3. Deviation report: staged test_deviation_report.exe passes and the
         implementation contains the required JSON/CSV field names.
      4. No-data mode: staged C++ test passes; euvcli calibration-status is
         trend-only with a null absolute CD field; UI no-data notice test passes.
      5. DoD inventory: code, tests, docs and demonstrable outputs exist.

    This script does not modify core/, ui/, CMakeLists.txt, Cargo files or the
    task card. It writes only temporary staging files under the system temp dir.
#>

[CmdletBinding()]
param(
    [string]$MsvcRoot = "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207",
    [string]$SdkVersion = "10.0.26100.0",
    [string]$SdkRoot = "C:\Program Files (x86)\Windows Kits\10",
    [string]$Cargo = "C:\Users\Admin\.cargo\bin\cargo.exe"
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = New-Object System.Text.UTF8Encoding($false)

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build_manual'
$buildScript = Join-Path $PSScriptRoot 'build_msvc.ps1'
$uiManifest = Join-Path $repo 'ui\Cargo.toml'
$stage = Join-Path $env:TEMP "euvlab_pr4_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$cargoTarget = Join-Path $env:TEMP "euvlab_pr4_cargo_$PID"

$script:failures = @()
$titles = @(
    'C++ full build/tests + redlines 7/7 PASS',
    'Synthetic four-parameter regression within fixed tolerances',
    'Deviation report fields complete and banned claims tested',
    'No-data mode: kernel, CLI and UI notice all explicit',
    'DoD inventory: code + tests + docs + demonstrable outputs'
)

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
    $so = if (Test-Path -LiteralPath $outFile) { [string](Get-Content -Raw -LiteralPath $outFile -Encoding UTF8) } else { '' }
    $se = if (Test-Path -LiteralPath $errFile) { [string](Get-Content -Raw -LiteralPath $errFile -Encoding UTF8) } else { '' }
    Remove-Item -LiteralPath $outFile, $errFile -Force -ErrorAction SilentlyContinue
    [pscustomobject]@{
        ExitCode = $code
        StdOut   = $so
        StdErr   = $se
        All      = $so + "`n" + $se
    }
}

function Stage-Binary {
    param([string]$Name)
    $source = Join-Path $script:build "$Name.exe"
    $target = Join-Path $script:stage "$Name.exe"
    if (-not (Test-Path -LiteralPath $source)) {
        throw "staged binary missing: $source"
    }
    Copy-Item -LiteralPath $source -Destination $target -Force
    return $target
}

function Get-Triple {
    param([string]$Text, [string]$Label)
    $pattern = $Label + '\s*=\s*([-+]?[0-9]+(?:\.[0-9]+)?)\s+([-+]?[0-9]+(?:\.[0-9]+)?)\s+([-+]?[0-9]+(?:\.[0-9]+)?)\s+([-+]?[0-9]+(?:\.[0-9]+)?)'
    $match = [regex]::Match($Text, $pattern)
    if (-not $match.Success) { return $null }
    return @(
        [double]::Parse($match.Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture),
        [double]::Parse($match.Groups[2].Value, [Globalization.CultureInfo]::InvariantCulture),
        [double]::Parse($match.Groups[3].Value, [Globalization.CultureInfo]::InvariantCulture),
        [double]::Parse($match.Groups[4].Value, [Globalization.CultureInfo]::InvariantCulture)
    )
}

try {
    # ---- 1. Full C++ build, all tests and seven mechanism red lines --------
    Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
    $b = Invoke-Captured -Exe 'powershell.exe' -Arguments @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript,
        '-MsvcRoot', $MsvcRoot, '-SdkVersion', $SdkVersion,
        '-SdkRoot', $SdkRoot, '-SkipUi'
    ) -WorkDir $repo
    $buildOk = $b.ExitCode -eq 0 -and
        $b.All -match 'All 30 C\+\+ tests \+ test_redlines passed\.' -and
        $b.All -match 'REDLINES: 7/7 PASS'
    $buildNote = if ($buildOk) {
        'exit=0; 30 C++ tests + test_redlines 7/7; staged artifacts verified below'
    } else {
        "exit=$($b.ExitCode); tail=$((($b.All -split "`n" | Select-Object -Last 8) -join ' | '))"
    }
    Add-Result 1 $titles[0] $buildOk $buildNote

    # ---- 2. Synthetic four-parameter regression ---------------------------
    $synthExe = Stage-Binary 'test_synthetic_regression'
    $synth = Invoke-Captured -Exe $synthExe -Arguments @() -WorkDir $repo
    $truth = Get-Triple -Text $synth.StdOut -Label 'truth\s*'
    $recovered = Get-Triple -Text $synth.StdOut -Label 'recovered\s*'
    $tolerances = @(0.6, 0.05, 0.8, 0.02)
    $within = $false
    if ($null -ne $truth -and $null -ne $recovered) {
        $within = $true
        for ($i = 0; $i -lt 4; $i++) {
            if ([Math]::Abs($recovered[$i] - $truth[$i]) -gt $tolerances[$i]) {
                $within = $false
            }
        }
    }
    $synthOk = $synth.ExitCode -eq 0 -and
        $synth.StdOut -match 'synthetic fit status=ok' -and
        $synth.StdOut -match 'all checks passed' -and $within
    $synthNote = if ($null -ne $truth -and $null -ne $recovered) {
        "exit=$($synth.ExitCode) truth=$($truth -join '/') recovered=$($recovered -join '/') tolerances=$($tolerances -join '/') within=$within"
    } else {
        "exit=$($synth.ExitCode) no truth/recovered lines; tail=$((($synth.All -split "`n" | Select-Object -Last 6) -join ' | '))"
    }
    Add-Result 2 $titles[1] $synthOk $synthNote

    # ---- 3. Deviation report fields --------------------------------------
    $reportExe = Stage-Binary 'test_deviation_report'
    $report = Invoke-Captured -Exe $reportExe -Arguments @() -WorkDir $repo
    $reportCpp = Join-Path $repo 'core\src\calib\DeviationReport.cpp'
    $reportSource = if (Test-Path -LiteralPath $reportCpp) {
        [string](Get-Content -Raw -LiteralPath $reportCpp -Encoding UTF8)
    } else { '' }
    $requiredFields = @(
        'report_id', 'fidelity_level', 'fitted_params', 'comparisons',
        'summary', 'notes', 'provenance', 'measured_cd_nm', 'predicted_cd_nm'
    )
    $missingFields = @()
    foreach ($field in $requiredFields) {
        if (-not $reportSource.Contains($field)) { $missingFields += $field }
    }
    $reportOk = $report.ExitCode -eq 0 -and
        $report.StdOut -match 'all checks passed' -and
        -not $report.All.Contains('FAIL ') -and $missingFields.Count -eq 0
    $reportNote = "exit=$($report.ExitCode); missing_fields=$($missingFields.Count); banned/adversarial checks are asserted inside test_deviation_report"
    Add-Result 3 $titles[2] $reportOk $reportNote

    # ---- 4. No-data mode: kernel, CLI and UI notice ------------------------
    $noDataExe = Stage-Binary 'test_no_data_mode'
    $noData = Invoke-Captured -Exe $noDataExe -Arguments @() -WorkDir $repo
    $cli = Stage-Binary 'euvcli'
    $status = Invoke-Captured -Exe $cli -Arguments @('calibration-status') -WorkDir $repo
    $cliOk = $status.ExitCode -eq 0 -and
        $status.StdOut -match 'trend_only' -and
        $status.StdOut -match 'absolute_cd_prediction":null' -and
        -not $status.All.Contains('cd_nm')
    [System.Environment]::SetEnvironmentVariable('CARGO_TARGET_DIR', $cargoTarget, 'Process')
    [System.Environment]::SetEnvironmentVariable('EUV_DLL_PATH', $null, 'Process')
    $ui = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'no_data_notice_is_explicit_and_has_no_absolute_cd',
        '--', '--nocapture'
    ) -WorkDir $repo
    $uiSummary = [regex]::Match($ui.All, 'test result: (\w+)\. (\d+) passed; (\d+) failed')
    $uiOk = $ui.ExitCode -eq 0 -and $uiSummary.Success -and
        $uiSummary.Groups[1].Value -eq 'ok' -and
        [int]$uiSummary.Groups[2].Value -ge 1 -and
        [int]$uiSummary.Groups[3].Value -eq 0
    $noDataOk = $noData.ExitCode -eq 0 -and
        $noData.StdOut -match 'all checks passed' -and $cliOk -and $uiOk
    Add-Result 4 $titles[3] $noDataOk "kernel=$($noData.ExitCode); cli=$($status.ExitCode) trend=$cliOk; ui=$($ui.ExitCode) notice=$uiOk"

    # ---- 5. DoD inventory --------------------------------------------------
    $codeFiles = @(
        'core\src\io\MeasurementCsv.cpp',
        'core\src\api\ParamRegistry.cpp',
        'core\src\calib\LmFit.cpp',
        'core\src\calib\Uncertainty.cpp',
        'core\src\calib\DeviationReport.cpp',
        'core\src\api\Session.cpp',
        'core\cli\main.cpp',
        'ui\src\panels\fit_compare.rs'
    )
    $testFiles = @(
        'core\tests\test_measurement_csv.cpp',
        'core\tests\test_fit_compare.cpp',
        'core\tests\test_lm_fit.cpp',
        'core\tests\test_uncertainty.cpp',
        'core\tests\test_deviation_report.cpp',
        'core\tests\test_no_data_mode.cpp',
        'core\tests\calib\test_synthetic_regression.cpp',
        'core\tests\redlines\test_redlines.cpp'
    )
    $docFiles = @(
        'docs\schema\measurement_v0.1.md',
        'docs\schema\fit_parameters_v0.1.md',
        'docs\calib\lm_fit_v0.1.md',
        'docs\calib\uncertainty_v0.1.md',
        'docs\calib\deviation_report_v0.1.md',
        'docs\calib\no_data_mode_v0.1.md',
        'docs\calib\synthetic_regression_v0.1.md'
    )
    $demoFiles = @(
        'data\examples\cli_outputs\simulate.json',
        'data\examples\cli_outputs\sweep_dose.json',
        'data\examples\cli_outputs\process_window.json',
        'data\examples\cli_outputs\calibration_status_no_data.json',
        'data\examples\cli_outputs\synthetic_regression.txt',
        'scripts\acceptance_pr4.ps1'
    )
    $missing = @()
    $groups = @(
        @{ Name = 'code'; Files = $codeFiles },
        @{ Name = 'test'; Files = $testFiles },
        @{ Name = 'docs'; Files = $docFiles },
        @{ Name = 'demo'; Files = $demoFiles }
    )
    foreach ($group in $groups) {
        foreach ($relative in $group.Files) {
            if (-not (Test-Path -LiteralPath (Join-Path $repo $relative))) {
                $missing += "$($group.Name):$relative"
            }
        }
    }
    $dodOk = $missing.Count -eq 0
    Add-Result 5 $titles[4] $dodOk "files=$($codeFiles.Count + $testFiles.Count + $docFiles.Count + $demoFiles.Count); missing=$($missing.Count) $($missing -join ', ')"

    if ($script:failures.Count -gt 0) {
        Write-Host "PR4 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR4 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Error $_
    exit 1
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue
}
