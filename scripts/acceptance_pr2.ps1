<#
.SYNOPSIS
    EUVLab PR2-11 - standalone PR2 integration acceptance (PowerShell 5.1).

.DESCRIPTION
    Chains the PR2 resist / metrology / CLI deliverables and prints five explicit
    PASS/FAIL checks. This script is read-only with respect to core/, ui/,
    CMakeLists.txt, build_msvc.ps1, build_cmake.ps1, ci.yml, docs/cli.md,
    config_*.json, the task card and reference_compare fixtures. It only calls
    scripts/build_msvc.ps1 -SkipUi, stages binaries in the system temp directory
    and runs read-only probes. CLI output fixtures under data/examples/cli_outputs/
    are only checked for existence and non-zero size; they are never rewritten.

    Machine configuration (same as scripts/build_msvc.ps1):
      - MSVC x64 toolset 14.44.35207 / Windows SDK 10.0.26100.0
      - Some sandboxes refuse to execute freshly built .exe files directly
        under the workspace tree, so all executables are staged under $env:TEMP.

    Five checks (in order):
      1. build_msvc.ps1 -SkipUi builds and runs every C++ test (including
         test_redlines and test_cli_fullchain); build log must contain
         "All <N> C++ tests + test_redlines passed." and exit 0. All staged
         test_*.exe are re-run from the temp directory as an authoritative
         cross-check. The test count is matched with a wildcard regex.
      2. Staged test_redlines.exe exits 0 and its last non-empty line is
         "REDLINES: 7/7 PASS".
      3. euvcli simulate --config data\examples\config_fullchain.json returns
         valid JSON with ok=true, result.status=ok, non-empty fidelity_level,
         metrics cd_nm>0 / nils>0 / ler_3sigma_nm>0 / finite epe_nm, no
         affirmative banned-wording, and teaching-scale / non-engineering-grade
         disclaimers.
      4. euvcli process-window (dof_nm>=0, el_percent>=0, CSV contains
         defocus_nm and fidelity_level), euvcli sweep dose 24..36/7 steps, and
         a second simulate whose four metric values match the first exactly.
      5. core/tests/reference_compare/ has all five files, baseline_pr1.json
         has defocus 0/100/200 nm cases, and data/examples/cli_outputs/ has
         three non-empty CLI output fixtures.

.PARAMETER SkipBuild
    Reuse existing build_manual artifacts instead of calling build_msvc.ps1.
    The staged tests are still re-run from the system temp directory.

.PARAMETER MsvcRoot / SdkVersion / SdkRoot / Cargo
    Same overrides as scripts/build_msvc.ps1.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr2.ps1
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
$compareDir = Join-Path $repo 'core\tests\reference_compare'
$cliOutDir = Join-Path $repo 'data\examples\cli_outputs'
$stage = Join-Path $env:TEMP "euvlab_pr2_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$script:failures = @()
$testNames = @(
    'test_session', 'test_result', 'test_json', 'test_param_registry', 'test_cli',
    'test_math_grid', 'test_fft', 'test_constants', 'test_source',
    'test_illumination', 'test_mask', 'test_pupil', 'test_imaging', 'test_field',
    'test_dill', 'test_stochastics', 'test_peb', 'test_develop', 'test_metrology',
    'test_metrics', 'test_process_window', 'test_mask_io', 'test_cli_fullchain'
)
$titles = @(
    'C++ full suite + test_redlines build/run',
    'redlines 7/7 PASS',
    'CLI full-chain JSON honest metrics',
    'CLI three commands + Bossung CSV + reproducibility',
    'numerical comparison archive + CLI output fixtures'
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

function Convert-InvariantDouble {
    param($Value)
    if ($null -eq $Value) { return $null }
    $number = 0.0
    if ([double]::TryParse([string]$Value, [System.Globalization.NumberStyles]::Float,
                           [System.Globalization.CultureInfo]::InvariantCulture, [ref]$number)) {
        return $number
    }
    return $null
}

function Test-Finite {
    param($Value)
    return ($null -ne $Value -and -not [double]::IsNaN($Value) -and -not [double]::IsInfinity($Value))
}

# ASCII-only source for Windows PowerShell 5.1. Build the Chinese banned words
# from code points instead of embedding UTF-8 literals in this .ps1 file.
$bannedZhenZhi = [string]::Join('', [char[]](0x771F, 0x503C))
$bannedGongChengJi = [string]::Join('', [char[]](0x5DE5, 0x7A0B, 0x7EA7))
$bannedKeLiuPian = [string]::Join('', [char[]](0x53EF, 0x6D41, 0x7247))

try {
    # ---- Build / artifact prerequisite -----------------------------------
    $required = @('euv.dll', 'euvcli.exe') + @($testNames | ForEach-Object { "$_.exe" }) + @('test_redlines.exe')
    $missingBefore = @($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $build $_) -PathType Leaf) })

    if ($SkipBuild) {
        Write-Host '==> Build: -SkipBuild set, reusing existing build_manual artifacts'
        $buildOk = $missingBefore.Count -eq 0
        $buildLogPass = $true
        $buildLogNote = '-SkipBuild: build-log assertion skipped; staged tests are authoritative'
    } else {
        Write-Host '==> Build: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
        $b = Invoke-Captured -Exe 'powershell.exe' `
            -Arguments @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $buildScript,
                         '-SkipUi', '-MsvcRoot', $MsvcRoot, '-SdkVersion', $SdkVersion,
                         '-SdkRoot', $SdkRoot, '-Cargo', $Cargo) `
            -WorkDir $repo
        $buildOk = $b.ExitCode -eq 0
        # The concrete test count grows card by card; accept any N here.
        $buildLogPass = ($b.All -match 'All\s+\d+\s+C\+\+ tests \+ test_redlines passed\.')
        $buildLogNote = if ($buildLogPass) { "build log: $($Matches[0])" } else { 'build log missing the all-tests-passed summary' }
        if (-not $buildOk) {
            Write-Host "    build_msvc.ps1 exit=$($b.ExitCode)"
            Write-Host (($b.All -split "`n" | Select-Object -Last 14) -join "`n")
        }
    }

    $missingAfter = @($required | Where-Object { -not (Test-Path -LiteralPath (Join-Path $build $_) -PathType Leaf) })
    if (-not $buildOk -or $missingAfter.Count -gt 0) {
        Write-Host 'FAIL 0. build_msvc.ps1 -SkipUi / required artifacts'
        if ($missingAfter.Count -gt 0) { Write-Host "    missing: $($missingAfter -join ', ')" }
        for ($i = 1; $i -le 5; $i++) {
            Write-Host "FAIL $i. $($titles[$i-1]) (blocked by build prerequisite)"
            $script:failures += "$i $($titles[$i-1])"
        }
        Write-Host 'PR2 ACCEPTANCE: FAIL (build prerequisite)'
        exit 1
    }

    # Stage all executables + DLL in the system temp directory.
    foreach ($name in $required) {
        if ($name -like '*.exe' -or $name -eq 'euv.dll') {
            Copy-Item -LiteralPath (Join-Path $build $name) -Destination (Join-Path $stage $name) -Force
        }
    }
    $cli = Join-Path $stage 'euvcli.exe'
    $configPath = Join-Path $repo 'data\examples\config_fullchain.json'

    # ---- 1. C++ full suite ------------------------------------------------
    $passedTests = @()
    $failedTests = @()
    foreach ($name in $testNames) {
        $r = Invoke-Captured -Exe (Join-Path $stage "$name.exe") -Arguments @() -WorkDir $repo
        if ($r.ExitCode -eq 0) { $passedTests += $name } else { $failedTests += "$name(exit=$($r.ExitCode))" }
    }
    $v1 = $buildOk -and $buildLogPass -and ($passedTests.Count -eq $testNames.Count)
    Add-Result 1 $titles[0] $v1 `
        "staged test_*.exe: $($passedTests.Count)/$($testNames.Count) exit 0; $buildLogNote; failed=$($failedTests -join ', ')"

    # ---- 2. Seven mechanism red lines ------------------------------------
    $rl = Invoke-Captured -Exe (Join-Path $stage 'test_redlines.exe') -Arguments @() -WorkDir $repo
    $rlLines = @($rl.All -split "`r?`n" | Where-Object { $_.Trim() -ne '' })
    $rlLast = if ($rlLines.Count -gt 0) { $rlLines[$rlLines.Count - 1].Trim() } else { '' }
    $rlPass = ($rlLast -match '^REDLINES:\s*7/7\s+PASS\s*$')
    $v2 = $rl.ExitCode -eq 0 -and $rlPass
    $rlNote = @($rlLines | Where-Object { $_ -match '^\[REDLINE [1-7]\] PASS:' }) -join ' | '
    Add-Result 2 $titles[1] $v2 `
        "exit=$($rl.ExitCode); last line='$rlLast'; source=core/tests/redlines/test_redlines.cpp via staged test_redlines.exe; $rlNote"

    # ---- 3. CLI full-chain JSON -------------------------------------------
    $sim1 = Invoke-Captured -Exe $cli -Arguments @('simulate', '--config', $configPath) -WorkDir $repo
    $reply1 = $null
    try { $reply1 = $sim1.StdOut | ConvertFrom-Json } catch { $reply1 = $null }
    $result1 = if ($null -ne $reply1) { $reply1.result } else { $null }
    $metrics1 = if ($null -ne $result1) { $result1.metrics } else { $null }
    $cd1 = Convert-InvariantDouble $metrics1.cd_nm
    $nils1 = Convert-InvariantDouble $metrics1.nils
    $epe1 = Convert-InvariantDouble $metrics1.epe_nm
    $ler1 = Convert-InvariantDouble $metrics1.ler_3sigma_nm
    $text1 = [string]$sim1.StdOut
    $hasDisclaimer = $text1.Contains('teaching-scale') -and $text1.Contains('non-engineering-grade')
    $bannedHit = $text1.Contains($bannedZhenZhi) -or $text1.Contains($bannedGongChengJi) -or
        $text1.Contains($bannedKeLiuPian) -or
        [regex]::IsMatch($text1, '(?i)(?<!non-)engineering-grade') -or
        [regex]::IsMatch($text1, '(?i)(?<!non-)truth') -or
        [regex]::IsMatch($text1, '(?i)(?<!non-)fab[- ]?ready')
    $v3 = $sim1.ExitCode -eq 0 -and $null -ne $reply1 -and $reply1.ok -eq $true -and
        $null -ne $result1 -and $result1.status -eq 'ok' -and
        -not [string]::IsNullOrWhiteSpace([string]$result1.fidelity_level) -and
        (Test-Finite $cd1) -and $cd1 -gt 0 -and
        (Test-Finite $nils1) -and $nils1 -gt 0 -and
        (Test-Finite $ler1) -and $ler1 -gt 0 -and
        (Test-Finite $epe1) -and $hasDisclaimer -and (-not $bannedHit)
    $v3Detail = if ($null -ne $result1) {
        "exit=$($sim1.ExitCode) ok=$($reply1.ok) status=$($result1.status) fidelity=$($result1.fidelity_level) metrics: cd_nm=$cd1 nils=$nils1 epe_nm=$epe1 ler_3sigma_nm=$ler1; disclaimer=$hasDisclaimer bannedHit=$bannedHit"
    } else {
        "exit=$($sim1.ExitCode) stdout='$($sim1.StdOut.Trim())' stderr='$($sim1.StdErr.Trim())'"
    }
    Add-Result 3 $titles[2] $v3 $v3Detail

    # ---- 4. Three CLI commands + Bossung CSV + reproducibility ------------
    $pw = Invoke-Captured -Exe $cli -Arguments @('process-window', '--config', $configPath) -WorkDir $repo
    $pwReply = $null
    try { $pwReply = $pw.StdOut | ConvertFrom-Json } catch { $pwReply = $null }
    $dof = Convert-InvariantDouble $pwReply.result.dof_nm
    $el = Convert-InvariantDouble $pwReply.result.el_percent
    $csv = if ($null -ne $pwReply) { [string]($pwReply.result.csv) } else { '' }
    $csvOk = $csv.Contains('defocus_nm') -and $csv.Contains('fidelity_level')
    $pwOk = $pw.ExitCode -eq 0 -and $null -ne $pwReply -and $pwReply.ok -eq $true -and
        $null -ne $pwReply.result -and $pwReply.result.status -eq 'ok' -and
        (Test-Finite $dof) -and $dof -ge 0 -and (Test-Finite $el) -and $el -ge 0 -and $csvOk

    $sw = Invoke-Captured -Exe $cli -Arguments @('sweep', '--config', $configPath,
        '--axis', 'dose', '--from', '24', '--to', '36', '--steps', '7') -WorkDir $repo
    $swReply = $null
    try { $swReply = $sw.StdOut | ConvertFrom-Json } catch { $swReply = $null }
    $swCds = @()
    if ($null -ne $swReply -and $null -ne $swReply.result) { $swCds = @($swReply.result.cd_nm) }
    $swOk = $sw.ExitCode -eq 0 -and $null -ne $swReply -and $swReply.ok -eq $true -and
        $null -ne $swReply.result -and $swReply.result.status -eq 'ok' -and
        [string]($swReply.result.axis) -eq 'dose' -and $swCds.Count -eq 7
    foreach ($value in $swCds) {
        $d = Convert-InvariantDouble $value
        if (-not (Test-Finite $d) -or $d -le 0) { $swOk = $false }
    }

    $sim2 = Invoke-Captured -Exe $cli -Arguments @('simulate', '--config', $configPath) -WorkDir $repo
    $reply2 = $null
    try { $reply2 = $sim2.StdOut | ConvertFrom-Json } catch { $reply2 = $null }
    $metrics2 = if ($null -ne $reply2 -and $null -ne $reply2.result) { $reply2.result.metrics } else { $null }
    $cd2 = Convert-InvariantDouble $metrics2.cd_nm
    $nils2 = Convert-InvariantDouble $metrics2.nils
    $epe2 = Convert-InvariantDouble $metrics2.epe_nm
    $ler2 = Convert-InvariantDouble $metrics2.ler_3sigma_nm
    $repro = $sim2.ExitCode -eq 0 -and $null -ne $reply2 -and $reply2.ok -eq $true -and
        (Test-Finite $cd2) -and (Test-Finite $nils2) -and (Test-Finite $epe2) -and (Test-Finite $ler2) -and
        $cd1 -eq $cd2 -and $nils1 -eq $nils2 -and $epe1 -eq $epe2 -and $ler1 -eq $ler2
    $v4 = $pwOk -and $swOk -and $repro
    Add-Result 4 $titles[3] $v4 `
        "process-window: exit=$($pw.ExitCode) dof_nm=$dof el_percent=$el csv_ok=$csvOk; sweep: exit=$($sw.ExitCode) steps=$($swCds.Count) cd_nm=[$($swCds -join ', ')]; simulate rerun: cd/nils/epe/ler identical=$repro (cd=$cd2 nils=$nils2 epe=$epe2 ler=$ler2)"

    # ---- 5. Archived comparison + CLI output fixtures ---------------------
    $expectedFiles = @('README.md', 'config_template.json', 'collect_baseline.ps1',
                       'baseline_pr1.json', 'report_template.md')
    $foundFiles = @($expectedFiles | Where-Object { Test-Path -LiteralPath (Join-Path $compareDir $_) -PathType Leaf })
    $baseline = $null
    try { $baseline = (Get-Content -Raw -LiteralPath (Join-Path $compareDir 'baseline_pr1.json') -Encoding UTF8) | ConvertFrom-Json } catch { $baseline = $null }
    $defocusValues = @()
    if ($null -ne $baseline -and $null -ne $baseline.cases) {
        $defocusValues = @($baseline.cases | ForEach-Object { Convert-InvariantDouble ([string]$_.config.defocus_nm) } | Sort-Object -Unique)
    }
    $hasThreeDefocus = ($defocusValues -join ',') -eq '0,100,200'
    $fixtureFiles = @('simulate.json', 'sweep_dose.json', 'process_window.json')
    $fixtureSizes = @()
    foreach ($name in $fixtureFiles) {
        $path = Join-Path $cliOutDir $name
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            $fixtureSizes += "$name=$((Get-Item -LiteralPath $path).Length)B"
        } else {
            $fixtureSizes += "$name=MISSING"
        }
    }
    $fixturesOk = @($fixtureFiles | Where-Object {
        $path = Join-Path $cliOutDir $_
        (Test-Path -LiteralPath $path -PathType Leaf) -and (Get-Item -LiteralPath $path).Length -gt 0
    }).Count -eq $fixtureFiles.Count
    $v5 = $foundFiles.Count -eq $expectedFiles.Count -and $hasThreeDefocus -and $fixturesOk
    Add-Result 5 $titles[4] $v5 `
        "reference_compare files=$($foundFiles.Count)/$($expectedFiles.Count); baseline defocus=$($defocusValues -join '/') nm; cli_outputs=$($fixtureSizes -join ', ')"

    # ---- Summary ----------------------------------------------------------
    if ($script:failures.Count -gt 0) {
        Write-Host "PR2 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR2 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Host "FAIL. unexpected error: $($_.Exception.Message)"
    Write-Host 'PR2 ACCEPTANCE: FAIL'
    exit 1
}
