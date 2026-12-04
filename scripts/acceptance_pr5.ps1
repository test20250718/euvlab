<#
.SYNOPSIS
    EUVLab PR5 integration acceptance (PowerShell 5.1, ASCII-only source).

.DESCRIPTION
    Prints five explicit PASS/FAIL checks and exits 0 only when all five pass.

      1. build_msvc.ps1 -SkipUi: 37 C++ tests + redlines, and the staged
         test_redlines.exe last line is exactly "REDLINES: 7/7 PASS".
      2. Six staged PR5 dynamic unit tests: exit 0 and last stdout line
         contains "all checks passed" and "teaching-scale L0 / non-engineering-grade".
      3. Fault scenario reproducibility: two identical live runs, a different
         seed run, live output equals the archived fixture after trimming, and
         the live JSON carries the required event/sample/timeline counts.
      4. UI replay vs CLI: Rust fixture test plus eight timeline panel tests,
         with EUV_DLL_PATH and a system-temp CARGO_TARGET_DIR.
      5. DoD inventory: code, tests, docs and demonstrable outputs exist.

    Scope note: all checks are teaching-scale L0 / non-engineering-grade.
    This script does not modify core/, ui/, CMakeLists.txt, Cargo files or the
    task card. It writes only temporary staging files under the system temp dir.
    Non-ASCII filenames are composed from Unicode code points to keep this
    source file ASCII-only.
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
$kernelDll = Join-Path $build 'euv.dll'
$fixturePath = Join-Path $repo 'data\examples\cli_outputs\scenario_combined.json'
$stage = Join-Path $env:TEMP "euvlab_pr5_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$cargoTarget = Join-Path $env:TEMP "euvlab_pr5_cargo_$PID"

$script:failures = @()
$titles = @(
    'C++ full build 37/37 + redlines staged last line 7/7 PASS',
    'Six PR5 dynamic unit tests all green (teaching-scale L0)',
    'Fault scenario byte-reproducible, seed-sensitive, fixture identical',
    'UI replay matches CLI fixture and eight timeline locator tests pass',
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
    $outBytes = if (Test-Path -LiteralPath $outFile) { [System.IO.File]::ReadAllBytes($outFile) } else { @() }
    Remove-Item -LiteralPath $outFile, $errFile -Force -ErrorAction SilentlyContinue
    [pscustomobject]@{
        ExitCode   = $code
        StdOut     = $so
        StdErr     = $se
        All        = $so + "`n" + $se
        OutBase64  = [Convert]::ToBase64String($outBytes)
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

function Get-LastNonEmptyLine {
    param([string]$Text)
    $lines = @($Text -split "`r?`n" | Where-Object { $_.Trim() -ne '' })
    if ($lines.Count -eq 0) { return '' }
    return ([string]$lines[$lines.Count - 1]).Trim()
}

try {
    # ---- 1. Full C++ build and mechanism red lines -----------------------
    Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
    $b = Invoke-Captured -Exe 'powershell.exe' -Arguments @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript,
        '-MsvcRoot', $MsvcRoot, '-SdkVersion', $SdkVersion,
        '-SdkRoot', $SdkRoot, '-SkipUi'
    ) -WorkDir $repo
    # The manual track prints "All <N> C++ tests + test_redlines passed.".
    # N is the C++ test count (currently 36); with test_redlines that is 37
    # executables in total, matching the CMake track's 37 registered tests.
    # Derive the number instead of hardcoding a literal, then assert the
    # total is exactly 37 and that 37 distinct "==> run" lines were emitted.
    $summary = [regex]::Match($b.All, 'All (\d+) C\+\+ tests \+ test_redlines passed\.')
    $cxxCount = 0
    if ($summary.Success) { $cxxCount = [int]$summary.Groups[1].Value }
    $runLineCount = @([regex]::Matches($b.All, '(?m)^==> run ')).Count
    $totalExecutables = $cxxCount + 1
    $buildOk = $b.ExitCode -eq 0 -and $summary.Success -and
        $totalExecutables -eq 37 -and $runLineCount -eq 37 -and
        $b.All -match 'REDLINES: 7/7 PASS'
    $redlinesExe = Stage-Binary 'test_redlines'
    $redlines = Invoke-Captured -Exe $redlinesExe -Arguments @() -WorkDir $repo
    $redlineLast = Get-LastNonEmptyLine -Text $redlines.StdOut
    $redlinesOk = $redlines.ExitCode -eq 0 -and $redlineLast -ceq 'REDLINES: 7/7 PASS'
    $check1 = $buildOk -and $redlinesOk
    $bNote = if ($buildOk) {
        "build_exit=0; cxx=$cxxCount + redlines=1 => total=$totalExecutables; run_lines=$runLineCount; REDLINES 7/7"
    } else {
        "build_exit=$($b.ExitCode); cxx=$cxxCount total=$totalExecutables run_lines=$runLineCount; tail=$((($b.All -split "`n" | Select-Object -Last 6) -join ' | '))"
    }
    Add-Result 1 $titles[0] $check1 "$bNote; staged_redlines_exit=$($redlines.ExitCode) last_line=[$redlineLast]"

    # ---- 2. Six PR5 dynamic unit tests -----------------------------------
    $dynamicNames = @(
        'test_timeline', 'test_stage_sync', 'test_dose_loop',
        'test_drift', 'test_faults', 'test_scenario_command'
    )
    $dynamicBad = @()
    $dynamicDetail = @()
    foreach ($name in $dynamicNames) {
        $exe = Stage-Binary $name
        $r = Invoke-Captured -Exe $exe -Arguments @() -WorkDir $repo
        $last = Get-LastNonEmptyLine -Text $r.StdOut
        $ok = $r.ExitCode -eq 0 -and
            $last.Contains('all checks passed') -and
            $last.Contains('teaching-scale L0 / non-engineering-grade')
        if (-not $ok) { $dynamicBad += $name }
        $dynamicDetail += "$name=$($r.ExitCode)"
    }
    $check2 = $dynamicBad.Count -eq 0
    Add-Result 2 $titles[1] $check2 "tests=$($dynamicNames.Count); $($dynamicDetail -join ' '); failed=$($dynamicBad.Count) $($dynamicBad -join ',')"

    # ---- 3. Fault scenario reproducibility and archived fixture ----------
    $cli = Stage-Binary 'euvcli'
    $run1 = Invoke-Captured -Exe $cli -Arguments @('scenario', '--fault', 'combined') -WorkDir $repo
    $run2 = Invoke-Captured -Exe $cli -Arguments @('scenario', '--fault', 'combined') -WorkDir $repo
    $seed2 = Invoke-Captured -Exe $cli -Arguments @('scenario', '--fault', 'combined', '--seed', '2') -WorkDir $repo
    $byteRepro = $run1.ExitCode -eq 0 -and $run2.ExitCode -eq 0 -and
        $run1.OutBase64 -ceq $run2.OutBase64
    $seedDifferent = $seed2.ExitCode -eq 0 -and $run1.OutBase64 -cne $seed2.OutBase64
    $fixtureText = ''
    if (Test-Path -LiteralPath $fixturePath) {
        $fixtureText = [string](Get-Content -Raw -LiteralPath $fixturePath -Encoding UTF8)
    }
    $fixtureSame = $fixtureText.Length -gt 0 -and $run1.StdOut.Trim() -ceq $fixtureText.Trim()
    $parsed = $null
    try { $parsed = $run1.StdOut | ConvertFrom-Json } catch { $parsed = $null }
    $eventsCount = 0; $samplesCount = 0; $processedCount = 0; $scenarioTag = ''
    $jsonOk = $false
    if ($null -ne $parsed) {
        $eventsCount = @($parsed.result.events).Count
        $samplesCount = @($parsed.result.samples).Count
        $processedCount = @($parsed.result.timeline.processed_events).Count
        $scenarioTag = [string]$parsed.result.scenario
        $jsonOk = $eventsCount -eq 3 -and $samplesCount -eq 32 -and
            $processedCount -eq 3 -and $scenarioTag -ceq 'combined'
    }
    $check3 = $byteRepro -and $seedDifferent -and $fixtureSame -and $jsonOk
    Add-Result 3 $titles[2] $check3 "repro=$byteRepro; seed2_differs=$seedDifferent; fixture_trim_equal=$fixtureSame; json_ok=$jsonOk; events=$eventsCount samples=$samplesCount processed=$processedCount scenario=[$scenarioTag]"

    # ---- 4. UI replay and event locator tests ----------------------------
    [System.Environment]::SetEnvironmentVariable('CARGO_TARGET_DIR', $cargoTarget, 'Process')
    [System.Environment]::SetEnvironmentVariable('EUV_DLL_PATH', $kernelDll, 'Process')
    $fixtureTest = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'timeline_replay_matches_cli_fixture', '--', '--nocapture'
    ) -WorkDir $repo
    $fixtureSummary = [regex]::Match($fixtureTest.All, 'test result: (\w+)\. (\d+) passed; (\d+) failed')
    $fixtureOk = $fixtureTest.ExitCode -eq 0 -and $fixtureSummary.Success -and
        $fixtureSummary.Groups[1].Value -eq 'ok' -and
        [int]$fixtureSummary.Groups[2].Value -ge 1 -and
        [int]$fixtureSummary.Groups[3].Value -eq 0
    $panelTest = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'panels::timeline::tests', '--', '--nocapture'
    ) -WorkDir $repo
    $panelSummary = [regex]::Match($panelTest.All, 'test result: (\w+)\. (\d+) passed; (\d+) failed')
    $panelOk = $panelTest.ExitCode -eq 0 -and $panelSummary.Success -and
        $panelSummary.Groups[1].Value -eq 'ok' -and
        [int]$panelSummary.Groups[2].Value -ge 8 -and
        [int]$panelSummary.Groups[3].Value -eq 0
    $check4 = $fixtureOk -and $panelOk
    Add-Result 4 $titles[3] $check4 "fixture_exit=$($fixtureTest.ExitCode) passed=$($fixtureSummary.Groups[2].Value) failed=$($fixtureSummary.Groups[3].Value); timeline_exit=$($panelTest.ExitCode) passed=$($panelSummary.Groups[2].Value) failed=$($panelSummary.Groups[3].Value)"

    # ---- 5. DoD inventory ------------------------------------------------
    $codeFiles = @(
        'core\src\dynamics\Timeline.cpp',
        'core\src\dynamics\StageSync.cpp',
        'core\src\dynamics\DoseLoop.cpp',
        'core\src\dynamics\Drift.cpp',
        'core\src\dynamics\Faults.cpp',
        'core\src\api\Session.cpp',
        'core\cli\main.cpp',
        'ui\src\panels\timeline.rs'
    )
    $testFiles = @(
        'core\tests\test_timeline.cpp',
        'core\tests\test_stage_sync.cpp',
        'core\tests\test_dose_loop.cpp',
        'core\tests\test_drift.cpp',
        'core\tests\test_faults.cpp',
        'core\tests\test_scenario_command.cpp',
        'core\tests\redlines\test_redlines.cpp'
    )
    $adrName = 'ADR-11-scenario-command-' + [char]0x53D8 + [char]0x66F4 +
        [char]0x8BF4 + [char]0x660E + '.md'
    $docFiles = @(
        'docs\dynamics\timeline_v0.1.md',
        'docs\dynamics\stage_sync_v0.1.md',
        'docs\dynamics\dose_loop_v0.1.md',
        'docs\dynamics\drift_v0.1.md',
        'docs\dynamics\faults_v0.1.md',
        'docs\dynamics\timeline_ui_v0.1.md',
        'docs\pr5_acceptance.md',
        $adrName
    )
    $demoFiles = @(
        'data\examples\cli_outputs\scenario_combined.json',
        'data\examples\cli_outputs\scenario_none.json',
        'scripts\acceptance_pr5.ps1'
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
    $check5 = $missing.Count -eq 0
    $totalFiles = $codeFiles.Count + $testFiles.Count + $docFiles.Count + $demoFiles.Count
    Add-Result 5 $titles[4] $check5 "files=$totalFiles; missing=$($missing.Count) $($missing -join ', ')"

    if ($script:failures.Count -gt 0) {
        Write-Host "PR5 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR5 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Error $_
    exit 1
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue
}
