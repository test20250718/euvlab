<#
.SYNOPSIS
    EUVLab PR7 integration acceptance (PowerShell 5.1, ASCII-only source).

.DESCRIPTION
    Prints five explicit PASS/FAIL checks and exits 0 only when all five pass.

      1. C++ full build: CMake 43/43 and the manual track reports
         "REDLINES: 7/7 PASS" with a staged test_redlines.exe last line
         exactly "REDLINES: 7/7 PASS".
      2. PR7 units: four C++ device tests exit 0 with the teaching-scale last
         line, and the full Rust suite passes 115/115 against the real DLL.
      3. device-view CLI: same request byte-reproducible, seed-sensitive,
         both archived v2 outputs parse and match fresh live output.
      4. UI matches CLI: real-DLL v2 fixture tests and all workbench unit
         tests pass with a system-temp CARGO_TARGET_DIR.
      5. DoD inventory: code, tests, docs, archives and release files exist.

    Scope note: all checks are teaching-scale L0 / non-engineering-grade.
    This script does not modify core/, ui/, CMakeLists.txt, Cargo files or
    the task card. It writes only temporary staging files under the system
    temp dir (build scripts keep their own existing output layout).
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

# Sandbox injects duplicate proxy variables in both cases; MSBuild fails with
# MSB6001 when the lower-case copy is present in a case-insensitive env dict.
foreach ($proxyName in @('http_proxy','https_proxy','ftp_proxy','all_proxy','no_proxy')) {
    [System.Environment]::SetEnvironmentVariable($proxyName, $null, 'Process')
}

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build_manual'
$cmakeScript = Join-Path $PSScriptRoot 'build_cmake.ps1'
$buildScript = Join-Path $PSScriptRoot 'build_msvc.ps1'
$uiManifest = Join-Path $repo 'ui\Cargo.toml'
$kernelDll = Join-Path $build 'euv.dll'
$defaultFixture = Join-Path $repo 'data\examples\cli_outputs\device_view_default.json'
$dropFixture = Join-Path $repo 'data\examples\cli_outputs\device_view_source_drop.json'
$stage = Join-Path $env:TEMP "euvlab_pr7_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$cargoTarget = Join-Path $env:TEMP "euvlab_pr7_cargo_$PID"

$script:failures = @()
$titles = @(
    'C++ full build: CMake 43/43 and manual track redlines 7/7 PASS',
    'PR7 units: four C++ device tests and Rust 115/115 all green',
    'device-view CLI byte-reproducible, seed-sensitive, v2 fixtures identical',
    'UI v2 fixtures and workbench unit tests all pass with real DLL',
    'DoD inventory: code + tests + docs + archives + release'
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
        ExitCode  = $code
        StdOut    = $so
        StdErr    = $se
        All       = $so + "`n" + $se
        OutBase64 = [Convert]::ToBase64String($outBytes)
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

function Get-CargoSummary {
    param([string]$Text)
    $pattern = 'test result: (\w+)\. (\d+) passed; (\d+) failed; (\d+) ignored; (\d+) measured; (\d+) filtered out'
    $matches = [regex]::Matches($Text, $pattern)
    $passed = 0; $failed = 0; $ignored = 0; $measured = 0; $filtered = 0; $ok = $true
    foreach ($m in $matches) {
        if ($m.Groups[1].Value -ne 'ok') { $ok = $false }
        $passed   += [int]$m.Groups[2].Value
        $failed   += [int]$m.Groups[3].Value
        $ignored  += [int]$m.Groups[4].Value
        $measured += [int]$m.Groups[5].Value
        $filtered += [int]$m.Groups[6].Value
    }
    [pscustomobject]@{
        Found = $matches.Count -gt 0
        Ok = $ok
        Passed = $passed
        Failed = $failed
        Ignored = $ignored
        Measured = $measured
        Filtered = $filtered
    }
}

try {
    # ---- 1. CMake and manual MSVC builds ---------------------------------
    Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_cmake.ps1'
    $cmake = Invoke-Captured -Exe 'powershell.exe' -Arguments @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $cmakeScript
    ) -WorkDir $repo
    $cmakeOk = $cmake.ExitCode -eq 0 -and
        $cmake.All -match '100% tests passed out of 43' -and
        $cmake.All -match 'PR0-09 CMake build track: DONE'

    Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
    $b = Invoke-Captured -Exe 'powershell.exe' -Arguments @(
        '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript,
        '-MsvcRoot', $MsvcRoot, '-SdkVersion', $SdkVersion,
        '-SdkRoot', $SdkRoot, '-SkipUi'
    ) -WorkDir $repo
    # Same derivation as PR6: N C++ tests plus redlines equals the CMake total.
    $summary = [regex]::Match($b.All, 'All (\d+) C\+\+ tests \+ test_redlines passed\.')
    $cxxCount = 0
    if ($summary.Success) { $cxxCount = [int]$summary.Groups[1].Value }
    $runLineCount = @([regex]::Matches($b.All, '(?m)^==> run ')).Count
    $totalExecutables = $cxxCount + 1
    $buildOk = $b.ExitCode -eq 0 -and $summary.Success -and
        $totalExecutables -eq 43 -and $runLineCount -eq 43 -and
        $b.All -match 'REDLINES: 7/7 PASS'
    $redlinesExe = Stage-Binary 'test_redlines'
    $redlines = Invoke-Captured -Exe $redlinesExe -Arguments @() -WorkDir $repo
    $redlineLast = Get-LastNonEmptyLine -Text $redlines.StdOut
    $redlinesOk = $redlines.ExitCode -eq 0 -and $redlineLast -ceq 'REDLINES: 7/7 PASS'
    $check1 = $cmakeOk -and $buildOk -and $redlinesOk
    $note1 = "cmake_exit=$($cmake.ExitCode) cmake_43=$cmakeOk; manual_exit=$($b.ExitCode) cxx=$cxxCount+1=$totalExecutables run_lines=$runLineCount; staged_redlines_exit=$($redlines.ExitCode) last_line=[$redlineLast]"
    Add-Result 1 $titles[0] $check1 $note1

    # ---- 2. PR7 unit tests: four C++ device tests plus full Rust suite ---
    $deviceNames = @(
        'test_device_layout', 'test_device_ray_trace',
        'test_device_timeline', 'test_device_view_command'
    )
    $deviceBad = @()
    $deviceDetail = @()
    foreach ($name in $deviceNames) {
        $exe = Stage-Binary $name
        $r = Invoke-Captured -Exe $exe -Arguments @() -WorkDir $repo
        $last = Get-LastNonEmptyLine -Text $r.StdOut
        $ok = $r.ExitCode -eq 0 -and
            $last.Contains('all checks passed') -and
            $last.Contains('teaching-scale L0 / non-engineering-grade')
        if (-not $ok) { $deviceBad += $name }
        $deviceDetail += "$name=$($r.ExitCode)"
    }

    [System.Environment]::SetEnvironmentVariable('CARGO_TARGET_DIR', $cargoTarget, 'Process')
    [System.Environment]::SetEnvironmentVariable('EUV_DLL_PATH', $kernelDll, 'Process')
    Write-Host '==> cargo test (full suite, real DLL)'
    $rustAll = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest
    ) -WorkDir $repo
    $rustSummary = Get-CargoSummary -Text $rustAll.All
    $rustOk = $rustAll.ExitCode -eq 0 -and $rustSummary.Found -and $rustSummary.Ok -and
        $rustSummary.Passed -eq 115 -and $rustSummary.Failed -eq 0 -and
        $rustSummary.Ignored -eq 0 -and $rustSummary.Filtered -eq 0
    $cppOk = $deviceBad.Count -eq 0
    $check2 = $cppOk -and $rustOk
    $note2 = "cpp_tests=$($deviceNames.Count); $($deviceDetail -join ' '); failed=$($deviceBad.Count) $($deviceBad -join ','); rust_exit=$($rustAll.ExitCode) passed=$($rustSummary.Passed)/115 failed=$($rustSummary.Failed) filtered=$($rustSummary.Filtered)"
    Add-Result 2 $titles[1] $check2 $note2

    # ---- 3. device-view CLI reproducibility and archived v2 fixtures -----
    $cli = Stage-Binary 'euvcli'
    $run1 = Invoke-Captured -Exe $cli -Arguments @('device-view') -WorkDir $repo
    $run2 = Invoke-Captured -Exe $cli -Arguments @('device-view') -WorkDir $repo
    $seed2 = Invoke-Captured -Exe $cli -Arguments @('device-view', '--seed', '2') -WorkDir $repo
    $byteRepro = $run1.ExitCode -eq 0 -and $run2.ExitCode -eq 0 -and
        $run1.OutBase64 -ceq $run2.OutBase64
    $seedDifferent = $seed2.ExitCode -eq 0 -and $run1.OutBase64 -cne $seed2.OutBase64

    $defaultText = ''
    $dropText = ''
    if (Test-Path -LiteralPath $defaultFixture) {
        $defaultText = [string](Get-Content -Raw -LiteralPath $defaultFixture -Encoding UTF8)
    }
    if (Test-Path -LiteralPath $dropFixture) {
        $dropText = [string](Get-Content -Raw -LiteralPath $dropFixture -Encoding UTF8)
    }
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    $defaultSame = $defaultText.Length -gt 0 -and $run1.StdOut.Trim() -ceq $defaultText.Trim()
    $defaultByteSame = $defaultSame -and
        [Convert]::ToBase64String($utf8.GetBytes($run1.StdOut.Trim())) -ceq
        [Convert]::ToBase64String($utf8.GetBytes($defaultText.Trim()))

    $dropArgs = @('device-view', '--fault', 'source_power_drop', '--seed', '1', '--time', '1.25')
    $dropRun = Invoke-Captured -Exe $cli -Arguments $dropArgs -WorkDir $repo
    $dropSame = $dropText.Length -gt 0 -and $dropRun.ExitCode -eq 0 -and
        $dropRun.StdOut.Trim() -ceq $dropText.Trim()
    $dropByteSame = $dropSame -and
        [Convert]::ToBase64String($utf8.GetBytes($dropRun.StdOut.Trim())) -ceq
        [Convert]::ToBase64String($utf8.GetBytes($dropText.Trim()))

    $parsedDefault = $null
    $parsedDrop = $null
    try { $parsedDefault = $run1.StdOut | ConvertFrom-Json } catch { $parsedDefault = $null }
    try { $parsedDrop = $dropRun.StdOut | ConvertFrom-Json } catch { $parsedDrop = $null }
    $jsonOk = $false
    $rayCount = 0
    $ifOk = $false
    $intensityDropOk = $false
    if ($null -ne $parsedDefault -and $null -ne $parsedDrop) {
        $rayCount = [int]$parsedDefault.result.metrics.ray_count
        $factorDefault = [double]$parsedDefault.result.animation.intensity_factor
        $factorDrop = [double]$parsedDrop.result.animation.intensity_factor
        $ifOk = [double]$parsedDefault.result.mapping.if_x_du -eq -70
        $jsonOk = $rayCount -eq 21 -and
            [string]$parsedDefault.result.plane -ceq 'XZ' -and
            [string]$parsedDefault.result.units -ceq 'du' -and
            [string]$parsedDefault.result.fidelity_level -ceq 'teaching_v0.1' -and
            @($parsedDefault.result.components).Count -eq 10
        $intensityDropOk = $factorDrop -lt $factorDefault
    }
    $check3 = $byteRepro -and $seedDifferent -and $defaultByteSame -and $dropByteSame -and
        $jsonOk -and $ifOk -and $intensityDropOk
    $note3 = "repro=$byteRepro; seed2_differs=$seedDifferent; default_fixture_bytes=$defaultByteSame; drop_fixture_bytes=$dropByteSame; json_ok=$jsonOk rays=$rayCount if_ok=$ifOk; intensity_drop=$intensityDropOk"
    Add-Result 3 $titles[2] $check3 $note3

    # ---- 4. UI v2 fixtures and workbench unit tests ----------------------
    $fixture1 = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'device_view_matches_cli_fixture', '--', '--nocapture'
    ) -WorkDir $repo
    $s1 = Get-CargoSummary -Text $fixture1.All
    $fixture1Ok = $fixture1.ExitCode -eq 0 -and $s1.Found -and $s1.Ok -and
        $s1.Passed -ge 1 -and $s1.Failed -eq 0 -and
        $fixture1.All -match 'PR7-08 fixture'

    $fixture2 = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'workbench_v2_fixture_drives_displayed_values_and_canvas_geometry',
        '--', '--nocapture'
    ) -WorkDir $repo
    $s2 = Get-CargoSummary -Text $fixture2.All
    $fixture2Ok = $fixture2.ExitCode -eq 0 -and $s2.Found -and $s2.Ok -and
        $s2.Passed -ge 1 -and $s2.Failed -eq 0 -and
        $fixture2.All -match 'PR7-08'

    $workbench = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest, 'workbench'
    ) -WorkDir $repo
    $sw = Get-CargoSummary -Text $workbench.All
    $workbenchOk = $workbench.ExitCode -eq 0 -and $sw.Found -and $sw.Ok -and
        $sw.Passed -ge 25 -and $sw.Failed -eq 0
    $check4 = $fixture1Ok -and $fixture2Ok -and $workbenchOk
    $note4 = "dll_fixture_exit=$($fixture1.ExitCode) passed=$($s1.Passed) failed=$($s1.Failed); workbench_fixture_exit=$($fixture2.ExitCode) passed=$($s2.Passed) failed=$($s2.Failed); workbench_exit=$($workbench.ExitCode) passed=$($sw.Passed) failed=$($sw.Failed)"
    Add-Result 4 $titles[3] $check4 $note4

    # ---- 5. DoD inventory ------------------------------------------------
    $planDoc = 'EUV' + [char]0x865A + [char]0x62DF + [char]0x7CFB + [char]0x7EDF +
        '-' + [char]0x5149 + [char]0x8DEF + [char]0x5DE5 + [char]0x4F5C +
        [char]0x53F0 + [char]0x89C4 + [char]0x5212 + '-v0.1.md'
    $cardDoc = [char]0x4EFB + [char]0x52A1 + [char]0x5361 + '-' +
        [char]0x5149 + [char]0x8DEF + [char]0x5DE5 + [char]0x4F5C +
        [char]0x53F0 + '-v0.1.md'
    $adrName = 'ADR-18-' + [char]0x6559 + [char]0x5B66 + [char]0x5E03 +
        [char]0x5C40 + 'v2-' + [char]0x53D8 + [char]0x66F4 + [char]0x8BF4 +
        [char]0x660E + '.md'
    $visualDoc = 'docs\design\EUV' + [char]0x5149 + [char]0x8DEF +
        [char]0x5DE5 + [char]0x4F5C + [char]0x53F0 + '-' +
        [char]0x89C6 + [char]0x89C9 + [char]0x8BBE + [char]0x8BA1 +
        '-v1.0.md'

    $codeFiles = @(
        'core\src\device\DeviceLayout.cpp',
        'core\src\device\DeviceRayTrace.cpp',
        'ui\src\theme.rs',
        'ui\src\workbench.rs',
        'ui\src\main.rs',
        'ui\src\panels\device_view.rs',
        'ui\src\panels\mod.rs',
        'ui\src\panels\workbench_canvas.rs'
    )
    $testFiles = @(
        'core\tests\test_device_layout.cpp',
        'core\tests\test_device_ray_trace.cpp',
        'core\tests\test_device_timeline.cpp',
        'ui\src\acceptance.rs'
    )
    $docFiles = @(
        $planDoc,
        $cardDoc,
        $adrName,
        $visualDoc,
        'docs\device\layout_v2.md',
        'docs\device\ray_trace_v2.md',
        'docs\device\cli_v0.1.md',
        'docs\device\ui_v0.1.md',
        'docs\design\design_tokens.json',
        'docs\pr7_acceptance.md'
    )
    $archiveFiles = @(
        'data\examples\cli_outputs\device_view_default.json',
        'data\examples\cli_outputs\device_view_source_drop.json'
    )
    $demoFiles = @(
        'scripts\acceptance_pr7.ps1',
        'release\euvlab-demo-win64.zip',
        'release\euvlab-demo-win64\LICENSE',
        'release\euvlab-demo-win64\NOTICE',
        'release\euvlab-demo-win64\euv.dll',
        'release\euvlab-demo-win64\euvcli.exe',
        'release\euvlab-demo-win64\euvlab-ui.exe',
        'release\euvlab-demo-win64\examples\config_fullchain.json',
        'release\euvlab-demo-win64\examples\config_minimal.json',
        'release\euvlab-demo-win64\examples\device_view_config.json',
        'release\euvlab-demo-win64\examples\device_view_default.json',
        'release\euvlab-demo-win64\examples\device_view_source_drop.json',
        'release\euvlab-demo-win64\examples\mask_1d.json',
        'release\euvlab-demo-win64\examples\params_v0.1.json',
        'release\euvlab-demo-win64\examples\cli_outputs\README.md',
        'release\euvlab-demo-win64\examples\cli_outputs\calibration_status_no_data.json',
        'release\euvlab-demo-win64\examples\cli_outputs\process_window.json',
        'release\euvlab-demo-win64\examples\cli_outputs\scenario_combined.json',
        'release\euvlab-demo-win64\examples\cli_outputs\scenario_none.json',
        'release\euvlab-demo-win64\examples\cli_outputs\simulate.json',
        'release\euvlab-demo-win64\examples\cli_outputs\sweep_dose.json',
        'release\euvlab-demo-win64\examples\cli_outputs\synthetic_regression.txt',
        'release\euvlab-demo-win64\examples\scenarios\01_baseline.json',
        'release\euvlab-demo-win64\examples\scenarios\02_dose_sweep.json',
        'release\euvlab-demo-win64\examples\scenarios\03_bossung.json'
    )
    $missing = @()
    $groups = @(
        @{ Name = 'code'; Files = $codeFiles },
        @{ Name = 'test'; Files = $testFiles },
        @{ Name = 'docs'; Files = $docFiles },
        @{ Name = 'archive'; Files = $archiveFiles },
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
    $totalFiles = $codeFiles.Count + $testFiles.Count + $docFiles.Count +
        $archiveFiles.Count + $demoFiles.Count
    Add-Result 5 $titles[4] $check5 "files=$totalFiles; missing=$($missing.Count) $($missing -join ', ')"

    if ($script:failures.Count -gt 0) {
        Write-Host "PR7 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR7 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Error $_
    exit 1
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue
}
