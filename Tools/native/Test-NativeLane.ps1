# Reproduce the pp-native static checks without starting a build, player or emulator.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [Parameter(Mandatory)][string]$Manifest,
    [Parameter(Mandatory)][string]$ScratchImage,
    [string]$SdkUm
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$corpus = @{ Archive = $Archive; Manifest = $Manifest }
$render = @{ ScratchImage = $ScratchImage; Check = $true }
if ($SdkUm) { $render.SdkUm = $SdkUm }

# A syntax error in a later check must not leave a partial run looking complete.
$scripts = @(Get-ChildItem -LiteralPath $PSScriptRoot -File -Filter '*.ps1')
foreach ($file in $scripts) {
    $errors = $tokens = $null
    [void][Management.Automation.Language.Parser]::ParseFile($file.FullName, [ref]$tokens, [ref]$errors)
    if ($errors.Count) { throw "PowerShell syntax error in $($file.Name)" }
}
"Parsed $($scripts.Count) PowerShell files"
& "$PSScriptRoot/Test-NativeEvidence.ps1" -ScratchImage $ScratchImage
& "$PSScriptRoot/Export-NativeRenderer.ps1" @render
& "$PSScriptRoot/Test-NativeSaves.ps1" @corpus -ScratchImage $ScratchImage
& "$PSScriptRoot/Test-NativeCorpus.ps1" @corpus
& "$PSScriptRoot/Test-NativeMotion.ps1" @corpus -ScratchImage $ScratchImage
& "$PSScriptRoot/Test-NativeCatalog.ps1" @corpus
& "$PSScriptRoot/Test-NativeZones.ps1" @corpus -ScratchImage $ScratchImage
'Static checks complete. C++, Python, emulation and runtime results are separate.'
