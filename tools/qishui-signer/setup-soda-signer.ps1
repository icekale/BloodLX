param(
    [string]$ConfigDir = (Join-Path $env:APPDATA 'Bloodlx'),
    [string]$NodePath = ''
)

$ErrorActionPreference = 'Stop'

function Set-Prop {
    param($Obj, [string]$Name, $Value)
    if ($Obj.PSObject.Properties.Name -contains $Name) {
        $Obj.$Name = $Value
    } else {
        $Obj | Add-Member -NotePropertyName $Name -NotePropertyValue $Value
    }
}

function Ensure-Prop {
    param($Obj, [string]$Name, $Value)
    if ($Obj.PSObject.Properties.Name -notcontains $Name) {
        $Obj | Add-Member -NotePropertyName $Name -NotePropertyValue $Value
    }
}

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$bridge = Join-Path $root 'mssdk-bridge.mjs'
if (-not (Test-Path -LiteralPath $bridge)) {
    throw "mssdk-bridge.mjs not found next to this script: $bridge"
}
$bridge = (Resolve-Path -LiteralPath $bridge).ProviderPath

$nodeExe = ''
if ($NodePath.Trim()) {
    $nodeExe = (Resolve-Path -LiteralPath $NodePath).ProviderPath
} else {
    $cmd = Get-Command node.exe -ErrorAction SilentlyContinue
    if (-not $cmd) { $cmd = Get-Command node -ErrorAction SilentlyContinue }
    if ($cmd) { $nodeExe = $cmd.Source }
}
if (-not $nodeExe) {
    throw 'Node.js was not found in PATH. Install Node.js 18+ first (https://nodejs.org/), or pass -NodePath "C:\path\to\node.exe".'
}

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $nodeExe
$psi.Arguments = '"' + $bridge + '" --profile'
$psi.UseShellExecute = $false
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
$proc = [System.Diagnostics.Process]::Start($psi)
$stdout = $proc.StandardOutput.ReadToEnd()
$stderr = $proc.StandardError.ReadToEnd()
$proc.WaitForExit(20000) | Out-Null
if (-not $proc.HasExited) {
    $proc.Kill()
    throw 'mssdk-bridge --profile timed out.'
}
if ($proc.ExitCode -ne 0) {
    throw ("mssdk-bridge --profile failed (exit " + $proc.ExitCode + "): " + $stderr + ' ' + $stdout)
}

$profObj = $stdout.Trim() | ConvertFrom-Json
$p = $profObj.profile
if (-not $p) { throw "No profile in bridge output: $stdout" }

if (-not (Test-Path -LiteralPath $ConfigDir)) {
    New-Item -ItemType Directory -Force -Path $ConfigDir | Out-Null
}
$cfgPath = Join-Path $ConfigDir 'soda.json'
$cfg = $null
if (Test-Path -LiteralPath $cfgPath) {
    try { $cfg = (Get-Content -LiteralPath $cfgPath -Raw -Encoding UTF8) | ConvertFrom-Json } catch { $cfg = $null }
}
if (-not $cfg) { $cfg = New-Object PSObject }

Ensure-Prop $cfg 'cookie' ''
Ensure-Prop $cfg 'quality' 'best'
Ensure-Prop $cfg 'signer_url' ''
Ensure-Prop $cfg 'signer_token' ''
Ensure-Prop $cfg 'browser_url' ''
Set-Prop $cfg 'command' $nodeExe
Set-Prop $cfg 'command_args' $bridge
Set-Prop $cfg 'command_timeout_ms' 20000

$app = $null
if ($cfg.PSObject.Properties.Name -contains 'app') { $app = $cfg.app }
if (-not $app) { $app = New-Object PSObject }
Set-Prop $cfg 'app' $app

Set-Prop $app 'device_platform' ([string]$p.device_platform)
Set-Prop $app 'device_type' ([string]$p.device_type)
Set-Prop $app 'version_name' ([string]$p.version_name)
Set-Prop $app 'version_code' ([string]$p.version_code)
Set-Prop $app 'user_agent' ([string]$p.user_agent)
if ([string]$p.device_id) {
    Set-Prop $app 'device_id' ([string]$p.device_id)
    if ([string]$p.iid) { Set-Prop $app 'iid' ([string]$p.iid) }
    Set-Prop $app 'fp' ([string]$p.device_id)
}
Set-Prop $app 'x_helios' ''
Set-Prop $app 'x_medusa' ''

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($cfgPath, ($cfg | ConvertTo-Json -Depth 10), $utf8NoBom)

$hasCookie = [bool]([string]$cfg.cookie)
Write-Host "OK: wrote $cfgPath"
Write-Host "  node:           $nodeExe"
Write-Host "  bridge:         $bridge"
Write-Host "  device_platform: $($p.device_platform)  version_name: $($p.version_name)"
Write-Host "  device_id:      $($app.device_id)"
Write-Host "  logged in cookie kept: $hasCookie"
Write-Host 'Restart BloodLX.exe after this so the new soda.json is picked up.'
