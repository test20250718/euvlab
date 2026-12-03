<#
.SYNOPSIS
    EUVLab PR1-11 - standalone PR1 integration acceptance (PowerShell 5.1).

.DESCRIPTION
    Chains the PR1 imaging-chain deliverables and prints five explicit
    PASS/FAIL checks. This script is read-only with respect to core/, ui/,
    CMakeLists.txt, docs/cli.md, the task card and the reference_compare/
    fixtures. It only builds via scripts/build_msvc.ps1 -SkipUi, stages
    binaries in the system temp directory and runs read-only probes.

    Machine configuration (same as scripts/build_msvc.ps1):
      - MSVC x64 toolset 14.44.35207 / Windows SDK 10.0.26100.0
      - cl.exe is invoked by absolute path; INCLUDE/LIB are set by the build
        script because vcvars64.bat cannot be used under this sandbox.
      - Some sandboxes refuse to execute freshly built .exe files directly
        under the workspace tree, so all executables are staged under $env:TEMP.

    Five checks (in order):
      1. 14 staged test_*.exe all exit 0 (plus the build log assertion).
      2. euvcli simulate --config data\examples\config_minimal.json returns
         valid JSON with result.status=ok, non-empty fidelity_level, positive
         width/height and finite aerial min<=mean<=max inside [0,1].
      3. Redline #2: staged test_imaging.exe prints "[redline #2]" with
         NILS(0) > NILS(200nm) > 0 and ends with "test_imaging ALL PASS".
      4. Redline #3: staged test_illumination.exe shows three shape pairs with
         L1>0.05 and |dMx|>0.01; staged test_imaging.exe shows sigma-switch
         mean L1>1e-4. Both tests pass.
      5. core/tests/reference_compare/ has all five files; baseline_pr1.json
         contains defocus 0/100/200 nm cases; report_template.md keeps the
         reference-value column pending.

.PARAMETER SkipBuild
    Reuse existing build_manual artifacts instead of calling build_msvc.ps1.
    The 14 C++ tests are still re-run from the system temp directory.

.PARAMETER MsvcRoot / SdkVersion / SdkRoot / Cargo
    Same overrides as scripts/build_msvc.ps1.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr1.ps1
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
$stage = Join-Path $env:TEMP "euvlab_pr1_acceptance_$PID"
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$script:failures = @()
$testNames = @(
    'test_session', 'test_result', 'test_json', 'test_param_registry', 'test_cli',
    'test_math_grid', 'test_fft', 'test_constants', 'test_source',
    'test_illumination', 'test_mask', 'test_pupil', 'test_imaging', 'test_field'
)
$titles = @(
    '14/14 C++ tests passed',
    'CLI outputs valid aerial image JSON',
    'redline #2: defocus increases -> NILS decreases',
    'redline #3: illumination shape/sigma changes imaging',
    'numerical comparison framework ready'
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

function Convert-ToDouble {
    param($Value)
    if ($null -eq $Value) { return $null }
    $number = 0.0
    if ([double]::TryParse([string]$Value, [ref]$number)) { return $number }
    return $null
}

function Convert-InvariantDouble {
    param([string]$Value)
    $number = 0.0
    if ([double]::TryParse($Value, [System.Globalization.NumberStyles]::Float,
                           [System.Globalization.CultureInfo]::InvariantCulture, [ref]$number)) {
        return $number
    }
    return $null
}

try {
    # ---- Build / artifact prerequisite -----------------------------------
    $required = @('euv.dll', 'euvcli.exe') + @($testNames | ForEach-Object { "$_.exe" })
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
        # PR1 acceptance re-runs the 14 PR1-era tests explicitly below. The
        # build log may report more tests once PR2+ cards are added, so accept
        # any count here and let the explicit 14-test loop be authoritative.
        $buildLogPass = ($b.All -match 'All\s+\d+\s+C\+\+ tests passed\.')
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
        Write-Host 'PR1 ACCEPTANCE: FAIL (build prerequisite)'
        exit 1
    }

    # Stage all executables + DLL in the system temp directory.
    foreach ($name in $required) {
        if ($name -like '*.exe' -or $name -eq 'euv.dll') {
            Copy-Item -LiteralPath (Join-Path $build $name) -Destination (Join-Path $stage $name) -Force
        }
    }
    $cli = Join-Path $stage 'euvcli.exe'

    # ---- 1. 14/14 C++ tests ----------------------------------------------
    $runs = @{}
    $passedTests = @()
    $failedTests = @()
    foreach ($name in $testNames) {
        $staged = Join-Path $stage "$name.exe"
        $r = Invoke-Captured -Exe $staged -Arguments @() -WorkDir $repo
        $runs[$name] = $r
        if ($r.ExitCode -eq 0) { $passedTests += $name } else { $failedTests += "$name(exit=$($r.ExitCode))" }
    }
    $v1 = ($passedTests.Count -eq $testNames.Count) -and $buildLogPass
    Add-Result 1 '14/14 C++ tests passed' $v1 `
        "staged test_*.exe: $($passedTests.Count)/$($testNames.Count) exit 0; $buildLogNote; failed=$($failedTests -join ', ')"

    # ---- 2. CLI aerial image JSON ----------------------------------------
    $configPath = Join-Path $repo 'data\examples\config_minimal.json'
    $sim = Invoke-Captured -Exe $cli -Arguments @('simulate', '--config', $configPath) -WorkDir $repo
    $reply = $null
    try { $reply = $sim.StdOut | ConvertFrom-Json } catch { $reply = $null }
    $result = if ($null -ne $reply) { $reply.result } else { $null }
    $min = Convert-ToDouble $result.aerial.min
    $max = Convert-ToDouble $result.aerial.max
    $mean = Convert-ToDouble $result.aerial.mean
    $w = Convert-ToDouble $result.width
    $h = Convert-ToDouble $result.height
    $finiteOrder = $null -ne $min -and $null -ne $max -and $null -ne $mean -and
        -not [double]::IsNaN($min) -and -not [double]::IsNaN($max) -and -not [double]::IsNaN($mean) -and
        -not [double]::IsInfinity($min) -and -not [double]::IsInfinity($max) -and -not [double]::IsInfinity($mean) -and
        $min -ge 0.0 -and $min -le $mean -and $mean -le $max -and $max -le 1.0
    $v2 = $sim.ExitCode -eq 0 -and $null -ne $reply -and $reply.ok -eq $true -and
        $null -ne $result -and $result.status -eq 'ok' -and
        -not [string]::IsNullOrWhiteSpace([string]$result.fidelity_level) -and
        $null -ne $w -and $null -ne $h -and $w -gt 0 -and $h -gt 0 -and $finiteOrder
    $v2Detail = if ($null -ne $result) {
        "exit=$($sim.ExitCode) ok=$($reply.ok) status=$($result.status) fidelity=$($result.fidelity_level) size=$($result.width)x$($result.height) min/max/mean=$($result.aerial.min)/$($result.aerial.max)/$($result.aerial.mean)"
    } else {
        "exit=$($sim.ExitCode) stdout='$($sim.StdOut.Trim())' stderr='$($sim.StdErr.Trim())'"
    }
    Add-Result 2 'CLI outputs valid aerial image JSON' $v2 $v2Detail

    # ---- 3. Redline #2 from staged test_imaging ---------------------------
    $imgText = $runs['test_imaging'].All
    $rl2 = [regex]::Match($imgText,
        '\[redline #2\]\s+NILS\(defocus=0\)=([-+0-9.eE]+)\s+NILS\(defocus=200nm\)=([-+0-9.eE]+)\s+ratio=([-+0-9.eE]+)')
    $sharp = if ($rl2.Success) { Convert-InvariantDouble $rl2.Groups[1].Value } else { $null }
    $blurred = if ($rl2.Success) { Convert-InvariantDouble $rl2.Groups[2].Value } else { $null }
    $v3 = $runs['test_imaging'].ExitCode -eq 0 -and $imgText -match 'test_imaging ALL PASS' -and
        $rl2.Success -and $null -ne $sharp -and $null -ne $blurred -and
        $sharp -gt 0.0 -and $blurred -gt 0.0 -and $blurred -lt $sharp
    $rl2Detail = if ($rl2.Success) {
        "$($rl2.Value); source=core/tests/test_imaging.cpp::test_defocus_nils() via staged test_imaging.exe"
    } else {
        'source=core/tests/test_imaging.cpp::test_defocus_nils(); [redline #2] line not found'
    }
    Add-Result 3 'redline #2: defocus increases -> NILS decreases' $v3 $rl2Detail

    # ---- 4. Redline #3 from staged test_illumination and test_imaging -----
    $illText = $runs['test_illumination'].All
    $shapeMatches = [regex]::Matches($illText,
        '(?m)^\s*(Circle\s+|Annulus)\s+vs\s+(Annulus|Dipole)\s+different=\d+\s+L1=([-+0-9.eE]+)\s+\|dMx\|=([-+0-9.eE]+)')
    $shapeOk = $shapeMatches.Count -ge 3
    $shapeParts = @()
    foreach ($m in $shapeMatches) {
        $l1 = Convert-InvariantDouble $m.Groups[3].Value
        $dm = Convert-InvariantDouble $m.Groups[4].Value
        if ($null -eq $l1 -or $null -eq $dm -or $l1 -le 0.05 -or $dm -le 0.01) { $shapeOk = $false }
        $shapeParts += "$($m.Groups[1].Value.Trim())->$($m.Groups[2].Value):L1=$($m.Groups[3].Value),|dMx|=$($m.Groups[4].Value)"
    }
    $sig = [regex]::Match($imgText, '\[sigma switch\][^\r\n]*mean L1=([-+0-9.eE]+)')
    $sigL1 = if ($sig.Success) { Convert-InvariantDouble $sig.Groups[1].Value } else { $null }
    $sigOk = $runs['test_imaging'].ExitCode -eq 0 -and $imgText -match 'test_imaging ALL PASS' -and
        $sig.Success -and $null -ne $sigL1 -and $sigL1 -gt 1e-4
    $v4 = $runs['test_illumination'].ExitCode -eq 0 -and
        $illText -match 'test_illumination: all checks passed' -and $shapeOk -and $sigOk
    $v4Detail = "shape pairs: $($shapeParts -join '; '); sigma-switch mean L1=$($sig.Groups[1].Value); source=core/tests/test_illumination.cpp::test_shape_difference() + core/tests/test_imaging.cpp::test_illumination_switch()"
    Add-Result 4 'redline #3: illumination shape/sigma changes imaging' $v4 $v4Detail

    # ---- 5. Numerical comparison framework --------------------------------
    $expectedFiles = @('README.md', 'config_template.json', 'collect_baseline.ps1',
                       'baseline_pr1.json', 'report_template.md')
    $foundFiles = @($expectedFiles | Where-Object { Test-Path -LiteralPath (Join-Path $compareDir $_) -PathType Leaf })
    $baseline = $null
    try { $baseline = (Get-Content -Raw -LiteralPath (Join-Path $compareDir 'baseline_pr1.json') -Encoding UTF8) | ConvertFrom-Json } catch { $baseline = $null }
    $defocusValues = @()
    if ($null -ne $baseline -and $null -ne $baseline.cases) {
        $defocusValues = @($baseline.cases | ForEach-Object { Convert-ToDouble $_.config.defocus_nm } | Sort-Object -Unique)
    }
    $hasThreeDefocus = ($defocusValues -join ',') -eq '0,100,200'
    $templateText = ''
    if (Test-Path -LiteralPath (Join-Path $compareDir 'report_template.md') -PathType Leaf) {
        $templateText = [string](Get-Content -Raw -LiteralPath (Join-Path $compareDir 'report_template.md') -Encoding UTF8)
    }
    $templateLines = @($templateText -split "`r?`n")
    $stdRows = @($templateLines | Where-Object { $_ -match '^\|\s*STD-' })
    $pendingRows = @($stdRows | Where-Object { $_ -match 'pending external run' })
    # ASCII-only source for Windows PowerShell 5.1; build the Chinese header
    # from code points instead of embedding a UTF-8 literal in this .ps1 file.
    $refHeader = [string]::Join('', [char[]](0x53C2, 0x8003, 0x5B9E, 0x73B0, 0x503C,
                                            0xFF08, 0x5F85, 0x586B, 0xFF09))
    $refColumnPending = $templateText.Contains($refHeader) -and $stdRows.Count -gt 0 -and
        $pendingRows.Count -eq $stdRows.Count
    $v5 = $foundFiles.Count -eq $expectedFiles.Count -and $hasThreeDefocus -and $refColumnPending
    Add-Result 5 'numerical comparison framework ready' $v5 `
        "files=$($foundFiles.Count)/$($expectedFiles.Count); baseline defocus=$($defocusValues -join '/') nm; report_template reference column pending=$refColumnPending ($($pendingRows.Count)/$($stdRows.Count) case rows)"

    # ---- Summary ----------------------------------------------------------
    if ($script:failures.Count -gt 0) {
        Write-Host "PR1 ACCEPTANCE: FAIL ($($script:failures -join '; '))"
        exit 1
    }
    Write-Host 'PR1 ACCEPTANCE: PASS'
    exit 0
} catch {
    Write-Host "FAIL. unexpected error: $($_.Exception.Message)"
    Write-Host 'PR1 ACCEPTANCE: FAIL'
    exit 1
}
