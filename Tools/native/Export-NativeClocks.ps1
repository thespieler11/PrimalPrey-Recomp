# Static, build-specific evidence. Does not launch or emulate the program.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ScratchImage, [switch]$Check)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage

$wanted = 'GetTickCount','timeGetTime','GetSystemTime','GetCaretBlinkTime',
          'QueryPerformanceCounter','QueryPerformanceFrequency','GetLocalTime',
          'GetSystemTimeAsFileTime','GetTickCount64','GetMessageTime',
          'rand','srand','time','clock','_ftime','rand_s','RtlRandom','BCryptGenRandom'
$imports = @(Get-NativeImports | Where-Object { $_.Name -cin $wanted })
$code = @($Sections | Where-Object Code)
$regs = 'eax','ecx','edx','ebx','esp','ebp','esi','edi'

# Upper bounds are exclusive and deliberately local to each reviewed load.
# A matching register number establishes a candidate, not a reaching definition.
$windows = @{
    0x4F6D5E = 0x4F6E19; 0x4F6E19 = 0x4F7037; 0x5263EB = 0x526557
    0x569E03 = 0x569EAA; 0x569EAA = 0x569F08; 0x56DB56 = 0x56DB8B
    0x56DF79 = 0x56E1F1; 0x56EBB4 = 0x56EBE6; 0x56EBF4 = 0x56EC26
    0x56EC2B = 0x56EC54; 0x589137 = 0x58919B
}
function New-SourceSite($Entry, [int]$Site, $Kind, [int]$Load = 0, $Register = '') {
    [pscustomobject]@{
        source = $Entry.Name; site_va = Format-ImageVA $Site; kind = $Kind
        iat_va = Format-ImageVA $Entry.VA; load_va = Format-ImageVA $Load; register = $Register
        confidence = if ($Kind -eq 'register candidate') { 'medium' } else { 'high' }
    }
}

$sites = foreach ($entry in $imports) {
    $pattern = Get-WordPattern $entry.VA
    foreach ($section in $code) {
        foreach ($m in [regex]::Matches($section.Text, $pattern)) {
            $site = $section.Start + $m.Index - 2
            $op = $ImageBytes[$site - $ImageBase]
            $mode = $ImageBytes[$site - $ImageBase + 1]
            if ($op -eq 0xFF -and $mode -eq 0x15) {
                New-SourceSite $entry $site 'IAT call'
            } elseif ($op -eq 0xFF -and $mode -eq 0x25) {
                New-SourceSite $entry $site 'IAT jump'
            } elseif ($op -eq 0x8B -and ($mode -band 0xC7) -eq 5 -and $windows.ContainsKey($site)) {
                $reg = ($mode -shr 3) -band 7
                New-SourceSite $entry $site 'IAT load' 0 $regs[$reg]
                $from = $site + 6
                $span = $ImageText.Substring($from - $ImageBase, $windows[$site] - $from)
                $call = '\xFF' + [regex]::Escape([string][char](0xD0 + $reg))
                foreach ($hit in [regex]::Matches($span, $call)) {
                    New-SourceSite $entry ($from + $hit.Index) 'register candidate' $site $regs[$reg]
                }
            } else {
                throw "Unclassified $($entry.Name) operand at $(Format-ImageVA ($site+2))"
            }
        }
    }
}

# Reject two raw matches inside relative call displacements. The other four
# have context from either CPU serialization or the counter pair dispatcher.
$counter = [pscustomobject]@{ Name = 'RDTSC'; VA = 0 }
$embedded = @{ 0x45008D = 0x4031A0; 0x577BEF = 0x59AD02 }
$cycles = foreach ($section in $code) {
    foreach ($m in [regex]::Matches($section.Text, '\x0F\x31')) {
        $site = $section.Start + $m.Index
        $pos = $site - $ImageBase
        if ($embedded.ContainsKey($site)) {
            if ($ImageBytes[$pos - 1] -ne 0xE8 -or
                ($site + 4 + [BitConverter]::ToInt32($ImageBytes, $pos)) -ne $embedded[$site]) {
                throw 'Review call displacement'
            }
            continue
        }
        if ($site -in 0x5B82D0,0x5B82F2) {
            if ([BitConverter]::ToUInt16($ImageBytes, $pos - 2) -ne 0xA20F) { throw 'Expected CPUID' }
        } elseif ($site -eq 0x5BD727) {
            if ((Read-ImageWord 0x5BD730) -ne 0x5BD74E) { throw 'Counter target mismatch' }
        } elseif ($site -eq 0x5BD74E) {
            if ((Read-ImageWord 0x5BD74A) -ne 0x7AEB08) { throw 'Counter dispatch mismatch' }
        } else { throw "Unexpected cycle counter at $site" }
        New-SourceSite $counter $site 'CPU counter'
    }
}
$rows = @(@($sites) + @($cycles) | Sort-Object site_va)
if (@($rows | Where-Object kind -EQ 'IAT load').Count -ne $windows.Count) { throw 'Load census changed' }
if (@($rows.site_va | Sort-Object -Unique).Count -ne $rows.Count) { throw 'Duplicate source address' }
if ($cycles.Count -ne 4 -or $imports.Count -ne 7) { throw 'Source inventory changed' }

# A second count uses whole instructions instead of classifying slot references.
foreach ($entry in $imports) {
    $full = '\xFF\x15' + (Get-WordPattern $entry.VA)
    $direct = @($rows | Where-Object { $_.source -ceq $entry.Name -and $_.kind -eq 'IAT call' })
    if ($direct.Count -ne [regex]::Matches($ImageText, $full).Count) { throw 'Direct call count mismatch' }
}
Write-NativeMap 'CLOCK-RNG.csv' ($rows | ConvertTo-Csv -NoTypeInformation) -Check:$Check
foreach ($group in $rows | Group-Object source) {
    $totals = $group.Group | Group-Object kind | ForEach-Object { "$($_.Name)=$($_.Count)" }
    "$($group.Name) $($totals -join ', ')"
}
