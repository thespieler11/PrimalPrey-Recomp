# EVE only. Each diagnostic is a new process. No Steam or game configuration.
param([ValidateSet('default', 'sdl', 'eve-default', 'eve-sdl')][string]$Variant = 'eve-sdl')
$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot "build\$Variant"
$audit = Join-Path $build 'Release\host_route_audit.exe'
$root = Join-Path $build ("remap-" + [guid]::NewGuid().ToString('N'))
$sources = @('XInput_synthetic')
if ($Variant.EndsWith('sdl')) { $sources += 'SDL_virtual' }

function Invoke-ProfileDiagnostic([string]$Mode) {
    $state = powershell -File C:\Users\clint\codex-mgr\unity-lock.ps1 -Action check -Lane controls
    if ($LASTEXITCODE -ne 0 -or $state -ne 'NOT_GAMING') { throw "$state" }
    $lines = @(& $audit $Mode $root)
    if ($LASTEXITCODE -ne 0 -or $lines.Count -ne $sources.Count) { throw "Unexpected result for $Mode" }
    foreach ($source in $sources) {
        if (!($lines -like "$source $Mode generation 1,*")) { throw "Missing $source result for $Mode" }
    }
    return $lines
}

function Get-DiagnosticProfileHash {
    $hashes = foreach ($source in $sources) {
        (Get-FileHash -LiteralPath (Join-Path $root "$source\pad-profile-1\controls.txt")).Hash
    }
    $unique = @($hashes | Select-Object -Unique)
    if ($unique.Count -ne 1) { throw 'The controller backends saved different settings' }
    return $unique[0]
}

$result = @(Invoke-ProfileDiagnostic '--save')
$hash = Get-DiagnosticProfileHash
$result += Invoke-ProfileDiagnostic '--reload'
if ((Get-DiagnosticProfileHash) -ne $hash) { throw 'Reload changed saved settings' }

# Leave an unpublished generation next to each valid save. Preserve both.
foreach ($source in $sources) {
    $pending = Join-Path $root "$source\pad-profile-2"
    New-Item -ItemType Directory -Path $pending | Out-Null
    Set-Content -LiteralPath (Join-Path $pending 'controls.partial') -Encoding ascii -Value 'PP-Controller 4'
}
$result += Invoke-ProfileDiagnostic '--recover'
if ((Get-DiagnosticProfileHash) -ne $hash) { throw 'Recovery changed saved settings' }
foreach ($source in $sources) {
    $player = Join-Path $root $source
    if (!(Test-Path -LiteralPath (Join-Path $player 'pad-profile-2\controls.partial')) -or
        (Test-Path -LiteralPath (Join-Path $player 'pad-profile-2\controls.txt')) -or
        @(Get-ChildItem -LiteralPath $player -Directory).Count -ne 2) {
        throw 'Unexpected profile publication during recovery'
    }
}
$result += "Preserved generation 1 SHA-256 $hash"
$result | Set-Content -LiteralPath (Join-Path $root 'diagnostic.txt') -Encoding ascii
$result
Write-Output "Diagnostic folder $root"
