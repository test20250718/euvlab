<#
.SYNOPSIS
    EUVLab PR3-11 - standalone PR3 integration acceptance (PowerShell 5.1).

.DESCRIPTION
    Prints five explicit PASS/FAIL checks and exits 0 only when all five pass.
    This script does not modify core/, ui/, CMakeLists.txt, build scripts, CI,
    the task card or Cargo files. It calls build_msvc.ps1 -SkipUi and cargo test
    with CARGO_TARGET_DIR under the system temp directory to avoid executing
    freshly built .exe files from the workspace tree.

    Five checks:
      1. build_msvc.ps1 -SkipUi (log contains "All <N> C++ tests + test_redlines
         passed.") plus staged test_redlines.exe whose last line is
         "REDLINES: 7/7 PASS".
      2. cargo test without EUV_DLL_PATH. The PR3 end-to-end test is explicitly
         skipped with --skip because the task card requires that test to hard
         panic (never silently skip) when the DLL is missing. All other UI tests
         run normally.
      3. cargo test with EUV_DLL_PATH set to build_manual/euv.dll.
      4. cargo test acceptance_pr3_full_loop -- --nocapture; stdout must contain
         the "PR3 ACCEPTANCE LOOP" marker and the test must exit 0.
      5. DoD file inventory plus static UI source checks: no latticeKernel
         reference and no affirmative "engineering-grade truth / fab-ready"
         wording (negated forms are explicitly allowed).

    The script source is ASCII-only so Windows PowerShell 5.1 does not need a
    UTF-8 BOM. Chinese banned words are built from code points.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts\acceptance_pr3.ps1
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
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$OutputEncoding = New-Object System.Text.UTF8Encoding($false)

$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build_manual'
$buildScript = Join-Path $PSScriptRoot 'build_msvc.ps1'
$uiManifest = Join-Path $repo 'ui\Cargo.toml'
$dll = Join-Path $build 'euv.dll'
$stage = Join-Path $env:TEMP "euvlab_pr3_acceptance_$PID"
$cargoTarget = Join-Path $env:TEMP 'euvlab_pr3_cargo'
[System.Environment]::SetEnvironmentVariable('CARGO_TARGET_DIR', $cargoTarget, 'Process')
New-Item -ItemType Directory -Force -Path $stage | Out-Null
New-Item -ItemType Directory -Force -Path $cargoTarget | Out-Null

$script:failures = @()
$testNames = @(
    'test_session', 'test_result', 'test_json', 'test_param_registry', 'test_cli',
    'test_math_grid', 'test_fft', 'test_constants', 'test_source',
    'test_illumination', 'test_mask', 'test_pupil', 'test_imaging', 'test_field',
    'test_dill', 'test_stochastics', 'test_peb', 'test_develop', 'test_metrology',
    'test_metrics', 'test_process_window', 'test_mask_io', 'test_cli_fullchain'
)
$titles = @(
    'C++ full build/tests + redlines 7/7 PASS',
    'cargo test without EUV_DLL_PATH (acceptance case explicitly skipped)',
    'cargo test with EUV_DLL_PATH set to build_manual/euv.dll',
    'end-to-end loop acceptance_pr3_full_loop --nocapture',
    'DoD files + static UI source checks'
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

function Get-TestSummary {
    param([string]$Text)
    $pattern = 'test result: (?<state>\w+)\. (?<passed>\d+) passed; (?<failed>\d+) failed; (?<ignored>\d+) ignored; (?<measured>\d+) measured; (?<filtered>\d+) filtered out'
    $match = [regex]::Match($Text, $pattern)
    if (-not $match.Success) { return $null }
    [pscustomobject]@{
        State    = $match.Groups['state'].Value
        Passed   = [int]$match.Groups['passed'].Value
        Failed   = [int]$match.Groups['failed'].Value
        Ignored  = [int]$match.Groups['ignored'].Value
        Filtered = [int]$match.Groups['filtered'].Value
    }
}

function Set-DllEnv {
    param([string]$Value)
    [System.Environment]::SetEnvironmentVariable('EUV_DLL_PATH', $Value, 'Process')
}

function Get-DllEnvValue {
    return [System.Environment]::GetEnvironmentVariable('EUV_DLL_PATH', 'Process')
}

# Chinese banned words built from code points: keep this .ps1 ASCII-only.
$bannedWords = @(
    [string]::Join('', [char[]](0x5DE5, 0x7A0B, 0x7EA7, 0x771F, 0x503C)),
    [string]::Join('', [char[]](0x53EF, 0x6D41, 0x7247)),
    [string]::Join('', [char[]](0x771F, 0x503C, 0x7CBE, 0x5EA6))
)
$negationWords = @(
    [string]::Join('', [char[]](0x975E)),
    [string]::Join('', [char[]](0x4E0D)),
    [string]::Join('', [char[]](0x65E0)),
    [string]::Join('', [char[]](0x672A)),
    [string]::Join('', [char[]](0x7981)),
    [string]::Join('', [char[]](0x6B62)),
    [string]::Join('', [char[]](0x62D2)),
    [string]::Join('', [char[]](0x7EDD)),
    [string]::Join('', [char[]](0x907F)),
    [string]::Join('', [char[]](0x514D)),
    '!', 'not ', 'non-', 'never'
)

function Find-AffirmativeBanned {
    param([string]$Text)
    $hits = @()
    foreach ($line in ($Text -split "`r?`n")) {
        foreach ($word in $bannedWords) {
            $start = 0
            while ($true) {
                $index = $line.IndexOf($word, $start, [System.StringComparison]::Ordinal)
                if ($index -lt 0) { break }
                $prefixStart = [Math]::Max(0, $index - 64)
                $prefix = $line.Substring($prefixStart, $index - $prefixStart)
                $negated = $false
                foreach ($neg in $negationWords) {
                    if ($prefix.Contains($neg)) { $negated = $true; break }
                }
                if (-not $negated) { $hits += "${word}@${index}" }
                $start = $index + $word.Length
            }
        }
    }
    return $hits
}

try {
    # ---- Prerequisites -----------------------------------------------------
    $required = @('euv.dll', 'test_redlines.exe') + @($testNames | ForEach-Object { "$_.exe" })
    $missingBefore = @($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $build $_) -PathType Leaf) })

    if ($SkipBuild) {
        Write-Host '==> Build: -SkipBuild set, reusing existing build_manual artifacts'
        $buildOk = $missingBefore.Count -eq 0
        $buildLogPass = $true
        $buildNote = '-SkipBuild: build-log assertion skipped; staged test_redlines is authoritative'
    } else {
        Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
        $b = Invoke-Captured -Exe 'powershell.exe' `
            -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript,
                         '-SkipUi', '-MsvcRoot', $MsvcRoot, '-SdkVersion', $SdkVersion,
                         '-SdkRoot', $SdkRoot, '-Cargo', $Cargo) `
            -WorkDir $repo
        $buildOk = $b.ExitCode -eq 0
        $buildLogPass = [regex]::IsMatch($b.All, 'All\s+\d+\s+C\+\+ tests \+ test_redlines passed\.')
        $buildNote = if ($buildLogPass) {
            "build log: $([regex]::Match($b.All, 'All\s+\d+\s+C\+\+ tests \+ test_redlines passed\.').Value)"
        } else {
            'build log missing the all-tests-passed summary'
        }
        if (-not $buildOk) {
            Write-Host "    build_msvc.ps1 exit=$($b.ExitCode)"
            Write-Host (($b.All -split "`n" | Select-Object -Last 14) -join "`n")
        }
    }

    $missingAfter = @($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $build $_) -PathType Leaf) })
    if (-not $buildOk -or $missingAfter.Count -gt 0) {
        Write-Host 'FAIL 0. build prerequisites'
        if ($missingAfter.Count -gt 0) { Write-Host "    missing: $($missingAfter -join ', ')" }
        for ($i = 1; $i -le 5; $i++) {
            Write-Host "FAIL $i. $($titles[$i-1]) (blocked by build prerequisite)"
            $script:failures += "$i $($titles[$i-1])"
        }
        Write-Host 'PR3 ACCEPTANCE: FAIL (build prerequisite)'
        exit 1
    }

    foreach ($name in $required) {
        if ($name -like '*.exe' -or $name -eq 'euv.dll') {
            Copy-Item -LiteralPath (Join-Path $build $name) -Destination (Join-Path $stage $name) -Force
        }
    }

    # ---- 1. C++ full suite + independent redlines --------------------------
    $rl = Invoke-Captured -Exe (Join-Path $stage 'test_redlines.exe') -Arguments @() -WorkDir $repo
    $rlLines = @($rl.All -split "`r?`n" | Where-Object { $_.Trim() -ne '' })
    $rlLast = if ($rlLines.Count -gt 0) { $rlLines[$rlLines.Count - 1].Trim() } else { '' }
    $rlPass = [regex]::IsMatch($rlLast, '^REDLINES:\s*7/7\s+PASS\s*$')
    $v1 = $buildOk -and $buildLogPass -and $rl.ExitCode -eq 0 -and $rlPass
    $rlNote = @($rlLines | Where-Object { $_ -match '^\[REDLINE [1-7]\] PASS:' }) -join ' | '
    Add-Result 1 $titles[0] $v1 `
        "exit=$($rl.ExitCode); last line='$rlLast'; $buildNote; $rlNote; source=core/tests/redlines/test_redlines.cpp via staged test_redlines.exe"

    # ---- 2. cargo test without the DLL -------------------------------------
    Set-DllEnv $null
    $dllUnset = [string]::IsNullOrEmpty((Get-DllEnvValue))
    $r2 = Invoke-Captured -Exe $Cargo `
        -Arguments @('test', '--manifest-path', $uiManifest, '--', '--skip', 'acceptance_pr3_full_loop') `
        -WorkDir $repo
    $s2 = Get-TestSummary $r2.All
    $v2 = $dllUnset -and $r2.ExitCode -eq 0 -and $null -ne $s2 -and
        $s2.State -eq 'ok' -and $s2.Failed -eq 0 -and $s2.Passed -ge 50
    $s2Detail = if ($null -ne $s2) {
        "exit=$($r2.ExitCode) EUV_DLL_PATH_unset=$dllUnset $($s2.Passed) passed / $($s2.Failed) failed / $($s2.Filtered) filtered (acceptance case explicitly skipped: it must hard-panic without DLL)"
    } else {
        "exit=$($r2.ExitCode) EUV_DLL_PATH_unset=$dllUnset no test summary; tail=$((($r2.All -split "`n" | Select-Object -Last 6) -join ' | '))"
    }
    Add-Result 2 $titles[1] $v2 $s2Detail

    # ---- 3. cargo test with the DLL ----------------------------------------
    Set-DllEnv $dll
    $dllSet = ((Get-DllEnvValue) -eq $dll)
    $r3 = Invoke-Captured -Exe $Cargo -Arguments @('test', '--manifest-path', $uiManifest) -WorkDir $repo
    $s3 = Get-TestSummary $r3.All
    $acceptanceRan = [regex]::IsMatch($r3.All, 'acceptance::acceptance_pr3_full_loop\s+\.\.\.\s+ok')
    $v3 = $dllSet -and $r3.ExitCode -eq 0 -and $null -ne $s3 -and
        $s3.State -eq 'ok' -and $s3.Failed -eq 0 -and $s3.Passed -ge 54 -and $acceptanceRan
    $s3Detail = if ($null -ne $s3) {
        "exit=$($r3.ExitCode) EUV_DLL_PATH=$dll $($s3.Passed) passed / $($s3.Failed) failed; acceptance case ok=$acceptanceRan"
    } else {
        "exit=$($r3.ExitCode) no test summary; tail=$((($r3.All -split "`n" | Select-Object -Last 6) -join ' | '))"
    }
    Add-Result 3 $titles[2] $v3 $s3Detail

    # ---- 4. End-to-end loop ------------------------------------------------
    Set-DllEnv $dll
    $r4 = Invoke-Captured -Exe $Cargo `
        -Arguments @('test', '--manifest-path', $uiManifest, 'acceptance_pr3_full_loop', '--', '--nocapture') `
        -WorkDir $repo
    $s4 = Get-TestSummary $r4.All
    $hasMarker = $r4.All.Contains('PR3 ACCEPTANCE LOOP')
    $hasDone = $r4.All.Contains('PR3 ACCEPTANCE LOOP DONE')
    $v4 = $r4.ExitCode -eq 0 -and $hasMarker -and $hasDone -and $null -ne $s4 -and
        $s4.State -eq 'ok' -and $s4.Failed -eq 0 -and $s4.Passed -ge 1
    $loopLines = @($r4.All -split "`r?`n" | Where-Object { $_ -match 'PR3 ACCEPTANCE LOOP' } | ForEach-Object { $_.Trim() })
    Add-Result 4 $titles[3] $v4 `
        "exit=$($r4.ExitCode) marker=$hasMarker done=$hasDone; $($loopLines -join ' | ')"
    $script:loopLines = $loopLines

    # ---- 5. DoD files + static UI source checks ----------------------------
    $expectedFiles = @(
        'ui\src\ffi.rs', 'ui\src\app.rs', 'ui\src\export.rs', 'ui\src\acceptance.rs',
        'ui\src\panels\params.rs', 'ui\src\panels\bossung.rs',
        'ui\src\panels\metrics.rs', 'ui\src\panels\scenarios.rs',
        'ui\src\render\heatmap.rs', 'ui\src\render\profile.rs',
        'data\examples\scenarios\01_baseline.json',
        'data\examples\scenarios\02_dose_sweep.json',
        'data\examples\scenarios\03_bossung.json',
        'docs\pr3_acceptance.md'
    )
    $foundFiles = @($expectedFiles | Where-Object { Test-Path -LiteralPath (Join-Path $repo $_) -PathType Leaf })
    $scenarioDir = Join-Path $repo 'data\examples\scenarios'
    $scenarioCount = @(Get-ChildItem -LiteralPath $scenarioDir | Where-Object {
        -not $_.PSIsContainer -and $_.Extension -eq '.json'
    }).Count
    $uiSources = @(Get-ChildItem -LiteralPath (Join-Path $repo 'ui\src') -Recurse | Where-Object {
        -not $_.PSIsContainer -and $_.Extension -eq '.rs'
    })
    $latticeHits = @()
    $bannedHits = @()
    foreach ($file in $uiSources) {
        $text = [string](Get-Content -Raw -LiteralPath $file.FullName -Encoding UTF8)
        if ([regex]::IsMatch($text, '(?i)lattice[\s/\\_-]*kernel')) { $latticeHits += $file.FullName }
        $hits = @(Find-AffirmativeBanned -Text $text)
        if ($hits.Count -gt 0) { $bannedHits += "$($file.Name):$($hits -join ',')" }
    }
    $v5 = $foundFiles.Count -eq $expectedFiles.Count -and $scenarioCount -eq 3 -and
        $latticeHits.Count -eq 0 -and $bannedHits.Count -eq 0
    Add-Result 5 $titles[4] $v5 `
        "DoD files=$($foundFiles.Count)/$($expectedFiles.Count); scenarios=$scenarioCount; ui_rs_files=$($uiSources.Count); lattice refs=$($latticeHits.Count); affirmative banned wording=$($bannedHits.Count) (scope=ui/src/*.rs; negated forms such as 'non-engineering-grade truth' excluded; ASCII '!'/'not'/'non-' in assertions also treated as negation)"

    # ---- Summary -----------------------------------------------------------
    if ($script:failures.Count -gt 0) {
        Write-Host "PR3 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR3 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Host "FAIL. unexpected error: $($_.Exception.Message)"
    Write-Host 'PR3 ACCEPTANCE: FAIL'
    exit 1
}
