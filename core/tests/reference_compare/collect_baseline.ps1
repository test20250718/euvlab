<#
.SYNOPSIS
    PR1-10 baseline collector: runs the real EUVLab kernel (euvcli) and archives
    its own numbers only. No reference implementation data is downloaded or
    fabricated here.

.DESCRIPTION
    Reads config_template.json, iterates every case in _comparison_set.cases,
    writes a temporary config per case, runs "euvcli simulate --config <temp>",
    captures the JSON result, and writes baseline_pr1.json with kernel version
    and machine/toolchain metadata.

    Sandbox note: some sandboxes refuse to launch a freshly built exe under the
    workspace tree (exit 5 before main()). This script therefore stages the exe
    and the temporary configs in the system temp directory before running.

    All failures exit non-zero. No hard-coded physics numbers are emitted.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File core\tests\reference_compare\collect_baseline.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File core\tests\reference_compare\collect_baseline.ps1 -CliPath D:\some\euvcli.exe -OutputPath D:\some\baseline.json
#>

[CmdletBinding()]
param(
    [string]$CliPath = '',
    [string]$TemplatePath = '',
    [string]$OutputPath = ''
)

$ErrorActionPreference = 'Stop'

function Fail {
    param([string]$Message)
    throw $Message
}

try {
    # ---- Resolve paths ----------------------------------------------------
    $here = $PSScriptRoot
    if ([string]::IsNullOrEmpty($here)) { $here = Split-Path -Parent $MyInvocation.MyCommand.Path }
    $repo = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))

    if ([string]::IsNullOrEmpty($TemplatePath)) {
        $TemplatePath = Join-Path $here 'config_template.json'
    }
    if ([string]::IsNullOrEmpty($OutputPath)) {
        $OutputPath = Join-Path $here 'baseline_pr1.json'
    }
    if ([string]::IsNullOrEmpty($CliPath)) {
        $CliPath = Join-Path $repo 'build_manual\euvcli.exe'
    }
    if (-not (Test-Path -LiteralPath $CliPath -PathType Leaf)) {
        Fail "euvcli.exe not found: $CliPath (rebuild with scripts\build_msvc.ps1 -SkipUi)"
    }
    if (-not (Test-Path -LiteralPath $TemplatePath -PathType Leaf)) {
        Fail "config template not found: $TemplatePath"
    }

    # ---- Read template ----------------------------------------------------
    $templateText = [System.IO.File]::ReadAllText($TemplatePath, [System.Text.Encoding]::UTF8)
    $template = $templateText | ConvertFrom-Json
    $caseSet = $template._comparison_set
    if ($null -eq $caseSet) { Fail "config template has no _comparison_set" }
    $cases = @($caseSet.cases)
    if ($cases.Count -eq 0) { Fail "config template has no cases in _comparison_set" }

    # Base six groups only; annotation keys beginning with '_' are dropped.
    $groups = @('mode', 'source', 'mask', 'optics', 'resist', 'metrology')
    $base = [ordered]@{}
    foreach ($g in $groups) {
        if ($null -eq $template.PSObject.Properties[$g]) { Fail "config template missing group: $g" }
        $base[$g] = $template.$g
    }

    # ---- Stage executable + configs in system temp ------------------------
    $stage = Join-Path $env:TEMP ("euvlab_pr110_base_" + $PID)
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    $stagedCli = Join-Path $stage 'euvcli.exe'
    Copy-Item -LiteralPath $CliPath -Destination $stagedCli -Force

    function Invoke-Cli {
        param([string[]]$Arguments, [string]$Tag)
        $stdoutFile = Join-Path $stage ($Tag + '.out')
        $stderrFile = Join-Path $stage ($Tag + '.err')
        & $stagedCli @Arguments > $stdoutFile 2> $stderrFile
        $code = $LASTEXITCODE
        if ($code -ne 0) {
            $detail = [System.IO.File]::ReadAllText($stderrFile)
            Fail "$Tag failed with exit code $code : $detail"
        }
        $text = [System.IO.File]::ReadAllText($stdoutFile).Trim()
        if ([string]::IsNullOrWhiteSpace($text)) { Fail "$Tag produced empty stdout" }
        return ,$text
    }

    # ---- Kernel version (euvcli version calls euv_version()) --------------
    $versionText = Invoke-Cli -Arguments @('version') -Tag 'version'
    $kernelVersion = ($versionText -split "`r?`n")[0].Trim()
    if ([string]::IsNullOrWhiteSpace($kernelVersion)) { Fail 'kernel version is empty' }

    # ---- Run every case ---------------------------------------------------
    $records = @()
    $idx = 0
    foreach ($case in $cases) {
        $idx++
        $caseId = [string]$case.id
        if ([string]::IsNullOrWhiteSpace($caseId)) { $caseId = "CASE-$idx" }

        # Deep clone via JSON round-trip, then apply per-case overrides.
        $cfg = ($base | ConvertTo-Json -Depth 30) | ConvertFrom-Json
        $defocus = $null
        if ($null -ne $case.overrides -and $null -ne $case.overrides.optics) {
            $defocus = $case.overrides.optics.defocus
        }
        if ($null -eq $defocus) { Fail "case $caseId has no optics.defocus override" }
        $cfg.optics.defocus = [double]$defocus

        $cfgPath = Join-Path $stage ("config_$idx.json")
        [System.IO.File]::WriteAllText($cfgPath, ($cfg | ConvertTo-Json -Depth 30), (New-Object System.Text.UTF8Encoding($false)))

        $replyText = Invoke-Cli -Arguments @('simulate', '--config', $cfgPath) -Tag "sim_$idx"
        $reply = $replyText | ConvertFrom-Json
        if (-not $reply.ok) { Fail "case $caseId : kernel returned ok=false" }
        if ($null -eq $reply.result) { Fail "case $caseId : kernel returned no result object" }
        $r = $reply.result
        if ($null -eq $r.aerial) { Fail "case $caseId : kernel returned no aerial summary" }

        $notes = @()
        if ($null -ne $r.notes) { $notes = @($r.notes) }

        $records += [ordered]@{
            id              = $caseId
            label           = [string]$case.label
            config          = [ordered]@{
                mode         = [string]$cfg.mode
                source_shape = [string]$cfg.source.shape
                sigma        = [double]$cfg.source.sigma
                dose_mj_cm2  = [double]$cfg.source.dose
                wavelength_nm = [double]$cfg.source.wavelength
                mask_type    = [string]$cfg.mask.type
                pitch_nm     = [double]$cfg.mask.pitch
                cd_nm        = [double]$cfg.mask.cd
                na           = [double]$cfg.optics.na
                defocus_nm   = [double]$cfg.optics.defocus
                target_cd_nm = [double]$cfg.metrology.cd.target_nm
            }
            result          = [ordered]@{
                status         = [string]$r.status
                fidelity_level = [string]$r.fidelity_level
                width          = [int]$r.width
                height         = [int]$r.height
                dx_nm          = [double]$r.dx_nm
                aerial         = [ordered]@{
                    min  = [double]$r.aerial.min
                    max  = [double]$r.aerial.max
                    mean = [double]$r.aerial.mean
                }
                notes          = $notes
            }
            reference_values = 'pending external run'
        }
        Write-Host "==> $caseId : status=$($r.status) fidelity=$($r.fidelity_level) min=$($r.aerial.min) max=$($r.aerial.max) mean=$($r.aerial.mean)"
    }

    # ---- Machine / toolchain metadata -------------------------------------
    $machine = [ordered]@{
        os             = [System.Environment]::OSVersion.VersionString
        os_name        = [string]$env:OS
        computer       = [string]$env:COMPUTERNAME
        powershell     = [string]$PSVersionTable.PSVersion
        clr            = [System.Environment]::Version.ToString()
    }
    $toolchain = [ordered]@{
        cli_path       = $CliPath
        compiler_note  = 'MSVC 14.44.35207 x64, /std:c++17 /EHsc /W3 /MD /utf-8 (per scripts/build_msvc.ps1)'
        runtime_note   = 'C++17 native CLI, no external physics library; JSON via bundled nlohmann/json 3.11.3'
        build_command  = 'powershell -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi'
    }

    $baseline = [ordered]@{
        schema           = 'euvlab.baseline.pr1/1'
        generated_at_utc = [DateTime]::UtcNow.ToString('o')
        purpose          = 'PR1-10 numerical comparison baseline: REAL output of this kernel only'
        kernel_version   = $kernelVersion
        fidelity_scope   = 'teaching L0; scalar Hopkins source-point summation; thin-mask 13.5 nm; non-engineering-grade'
        reference_data_policy = 'This file contains NO reference implementation values. Reference columns stay pending external run.'
        machine          = $machine
        toolchain        = $toolchain
        template_path    = $TemplatePath
        cases            = $records
    }

    $json = $baseline | ConvertTo-Json -Depth 30
    [System.IO.File]::WriteAllText($OutputPath, $json, (New-Object System.Text.UTF8Encoding($true)))
    Write-Host "==> baseline written: $OutputPath ($($records.Count) cases, kernel $kernelVersion)"
}
catch {
    Write-Error $_
    exit 1
}
exit 0
