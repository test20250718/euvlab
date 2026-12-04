<#
.SYNOPSIS
    EUVLab PR6 integration acceptance (PowerShell 5.1, ASCII-only source).

.DESCRIPTION
    Prints five explicit PASS/FAIL checks and exits 0 only when all five pass.

      1. C++ full build: CMake 43/43 and the manual track reports
         "REDLINES: 7/7 PASS" with a staged test_redlines.exe last line
         exactly "REDLINES: 7/7 PASS".
      2. Six new PR6 unit tests: exit 0 and last stdout line contains
         "all checks passed" and "teaching-scale L0 / non-engineering-grade".
      3. device-view CLI: same request byte-reproducible, seed-sensitive,
         both archived outputs parse and match freshly generated live output.
      4. UI panel matches CLI: real-DLL fixture test and all device panel
         unit tests pass with a system-temp CARGO_TARGET_DIR.
      5. DoD inventory: code, tests, docs and demonstrable outputs exist.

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
$stage = Join-Path $env:TEMP "euvlab_pr6_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null
$cargoTarget = Join-Path $env:TEMP "euvlab_pr6_cargo_$PID"

$script:failures = @()
$titles = @(
    'C++ full build: CMake 43/43 and manual track redlines 7/7 PASS',
    'Six PR6 device unit tests all green (teaching-scale L0)',
    'device-view CLI byte-reproducible, seed-sensitive, fixtures identical',
    'UI device panel matches CLI fixture and panel unit tests pass',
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
    # Same derivation as PR5: N C++ tests plus redlines equals the CMake total.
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

    # ---- 2. Six new PR6 device unit tests --------------------------------
    $deviceNames = @(
        'test_device_contract', 'test_device_geometry', 'test_device_layout',
        'test_device_ray_trace', 'test_device_timeline', 'test_device_view_command'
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
    $check2 = $deviceBad.Count -eq 0
    Add-Result 2 $titles[1] $check2 "tests=$($deviceNames.Count); $($deviceDetail -join ' '); failed=$($deviceBad.Count) $($deviceBad -join ',')"

    # ---- 3. device-view CLI reproducibility and archived fixtures --------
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
    $defaultSame = $defaultText.Length -gt 0 -and $run1.StdOut.Trim() -ceq $defaultText.Trim()

    $dropArgs = @('device-view', '--fault', 'source_power_drop', '--seed', '1', '--time', '1.25')
    $dropRun = Invoke-Captured -Exe $cli -Arguments $dropArgs -WorkDir $repo
    $dropSame = $dropText.Length -gt 0 -and $dropRun.ExitCode -eq 0 -and
        $dropRun.StdOut.Trim() -ceq $dropText.Trim()

    $parsedDefault = $null
    $parsedDrop = $null
    try { $parsedDefault = $run1.StdOut | ConvertFrom-Json } catch { $parsedDefault = $null }
    try { $parsedDrop = $dropRun.StdOut | ConvertFrom-Json } catch { $parsedDrop = $null }
    $jsonOk = $false
    $rayCount = 0
    $intensityDropOk = $false
    if ($null -ne $parsedDefault -and $null -ne $parsedDrop) {
        $rayCount = [int]$parsedDefault.result.metrics.ray_count
        $factorDefault = [double]$parsedDefault.result.animation.intensity_factor
        $factorDrop = [double]$parsedDrop.result.animation.intensity_factor
        $jsonOk = $rayCount -eq 21 -and
            [string]$parsedDefault.result.plane -ceq 'XZ' -and
            [string]$parsedDefault.result.units -ceq 'du' -and
            [string]$parsedDefault.result.fidelity_level -ceq 'teaching_v0.1' -and
            @($parsedDefault.result.components).Count -eq 10
        $intensityDropOk = $factorDrop -lt $factorDefault
    }
    $check3 = $byteRepro -and $seedDifferent -and $defaultSame -and $dropSame -and
        $jsonOk -and $intensityDropOk
    Add-Result 3 $titles[2] $check3 "repro=$byteRepro; seed2_differs=$seedDifferent; default_fixture=$defaultSame; drop_fixture=$dropSame; json_ok=$jsonOk rays=$rayCount; intensity_drop=$intensityDropOk"

    # ---- 4. UI panel vs CLI fixture -------------------------------------
    [System.Environment]::SetEnvironmentVariable('CARGO_TARGET_DIR', $cargoTarget, 'Process')
    [System.Environment]::SetEnvironmentVariable('EUV_DLL_PATH', $kernelDll, 'Process')
    $fixtureTest = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'device_view_matches_cli_fixture', '--', '--nocapture'
    ) -WorkDir $repo
    $fixtureSummary = [regex]::Match($fixtureTest.All, 'test result: (\w+)\. (\d+) passed; (\d+) failed')
    $fixtureOk = $fixtureTest.ExitCode -eq 0 -and $fixtureSummary.Success -and
        $fixtureSummary.Groups[1].Value -eq 'ok' -and
        [int]$fixtureSummary.Groups[2].Value -ge 1 -and
        [int]$fixtureSummary.Groups[3].Value -eq 0 -and
        $fixtureTest.All -match 'PR6-08 fixture'
    $panelTest = Invoke-Captured -Exe $Cargo -Arguments @(
        'test', '--manifest-path', $uiManifest,
        'panels::device_view::tests', '--', '--nocapture'
    ) -WorkDir $repo
    $panelSummary = [regex]::Match($panelTest.All, 'test result: (\w+)\. (\d+) passed; (\d+) failed')
    $panelOk = $panelTest.ExitCode -eq 0 -and $panelSummary.Success -and
        $panelSummary.Groups[1].Value -eq 'ok' -and
        [int]$panelSummary.Groups[2].Value -ge 10 -and
        [int]$panelSummary.Groups[3].Value -eq 0
    $check4 = $fixtureOk -and $panelOk
    Add-Result 4 $titles[3] $check4 "fixture_exit=$($fixtureTest.ExitCode) passed=$($fixtureSummary.Groups[2].Value) failed=$($fixtureSummary.Groups[3].Value); panel_exit=$($panelTest.ExitCode) passed=$($panelSummary.Groups[2].Value) failed=$($panelSummary.Groups[3].Value)"

    # ---- 5. DoD inventory ------------------------------------------------
    $planDoc = 'EUV' + [char]0x865A + [char]0x62DF + [char]0x7CFB + [char]0x7EDF +
        '-' + [char]0x8BBE + [char]0x5907 + [char]0x53EF + [char]0x89C6 +
        [char]0x5316 + [char]0x89C4 + [char]0x5212 + '-v0.1.md'
    $cardDoc = [char]0x4EFB + [char]0x52A1 + [char]0x5361 + '-' +
        [char]0x8BBE + [char]0x5907 + [char]0x53EF + [char]0x89C6 +
        [char]0x5316 + '-v0.1.md'
    $adrName = 'ADR-12-device-view-' + [char]0x547D + [char]0x4EE4 +
        [char]0x53D8 + [char]0x66F4 + [char]0x8BF4 + [char]0x660E + '.md'

    $codeFiles = @(
        'core\src\device\DeviceSchema.cpp',
        'core\src\device\DeviceGeometry.cpp',
        'core\src\device\DeviceLayout.cpp',
        'core\src\device\DeviceRayTrace.cpp',
        'core\src\device\DeviceTimeline.cpp',
        'core\src\api\Session.cpp',
        'core\cli\main.cpp',
        'ui\src\panels\device_view.rs',
        'ui\src\app.rs',
        'ui\src\main.rs'
    )
    $testFiles = @(
        'core\tests\test_device_contract.cpp',
        'core\tests\test_device_geometry.cpp',
        'core\tests\test_device_layout.cpp',
        'core\tests\test_device_ray_trace.cpp',
        'core\tests\test_device_timeline.cpp',
        'core\tests\test_device_view_command.cpp'
    )
    $docFiles = @(
        $planDoc,
        $cardDoc,
        $adrName,
        'docs\schema\device_view_v0.1.md',
        'docs\device\geometry_v0.1.md',
        'docs\device\layout_v0.1.md',
        'docs\device\ray_trace_v0.1.md',
        'docs\device\timeline_v0.1.md',
        'docs\device\device_view_command_v0.1.md',
        'docs\device\cli_v0.1.md',
        'docs\device\ui_v0.1.md',
        'docs\pr6_acceptance.md'
    )
    $demoFiles = @(
        'data\examples\cli_outputs\device_view_default.json',
        'data\examples\cli_outputs\device_view_source_drop.json',
        'scripts\acceptance_pr6.ps1'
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
        Write-Host "PR6 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR6 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Error $_
    exit 1
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -Confirm:$false -ErrorAction SilentlyContinue
}
