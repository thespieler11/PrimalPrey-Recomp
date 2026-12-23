# File comparisons only. No builds, emulation or process launches.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ScratchImage)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
& "$PSScriptRoot/Export-NativeSymbols.ps1" -ScratchImage $ScratchImage -Check
& "$PSScriptRoot/Export-NativeClocks.ps1" -ScratchImage $ScratchImage -Check
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage
$docs = Join-Path $PSScriptRoot '../../Docs/native'
$symbols = Import-Csv -LiteralPath "$docs/SYMBOLS.csv"
$clock = Import-Csv -LiteralPath "$docs/CLOCK-RNG.csv"

# Walk backwards from possible first code slots, independent of the emitter's
# forward hierarchy traversal. Include all initialized data, not just .rdata.
$pairs = @{}
$pattern = '(?s)(?=..[\x5C-\x5E]\x00..[\x40-\x5B]\x00)'
foreach ($m in [regex]::Matches($ImageText, $pattern)) {
    $slot = $ImageBase + $m.Index + 4
    if ($slot % 4 -or $slot -lt 0x5C0000) { continue }
    $col = Read-ImageWord ($slot - 4)
    if ($col -ge 0x5ED000 -or (Read-ImageWord $col)) { continue }
    $td = Read-ImageWord ($col + 12)
    if ($td -lt 0x5ED000 -or $td -gt 0x60EFFF -or (Read-ImageWord $td) -ne 0x5C8AEC) { continue }
    $pairs.Add((Format-ImageVA $slot), (Format-ImageVA $td))
}
$tables = @($symbols | Where-Object vtable_va)
if ($pairs.Count -ne 329 -or $pairs.Count -ne $tables.Count) { throw 'Table census mismatch' }
foreach ($r in $tables) {
    if ($pairs[$r.vtable_va] -cne $r.type_va) { throw "Table or type mismatch for $($r.name)" }
}
$labels = @($symbols | Where-Object name_va)
$references = 0
foreach ($r in $labels) {
    $at = [Convert]::ToInt32($r.name_va, 16)
    if ($ImageText.Substring($at - $ImageBase, $r.name.Length) -cne $r.name) { throw 'Wrong label VA' }
    if (!$r.push_va) { continue }
    foreach ($push in ($r.push_va -split '\|')) {
        $site = [Convert]::ToInt32($push, 16)
        if ($ImageBytes[$site - $ImageBase] -ne 104 -or
            (Format-ImageVA (Read-ImageWord ($site + 1))) -cne $r.string_va) { throw 'Wrong literal reference' }
        $references++
    }
}

# Cross-check the five clock/seed pairs and the sixth independent seed site.
$seed = @($clock | Where-Object { $_.source -ceq 'srand' -and $_.kind -eq 'IAT call' })
$time = @($clock | Where-Object { $_.source -ceq 'time' -and $_.kind -eq 'IAT call' })
if ($seed.Count -ne 6 -or $time.Count -ne 5) { throw 'Review seed inventory' }
$stackCheck = Get-NativeImports | Where-Object Name -CEQ '_chkesp'
if ($stackCheck.VA -ne 0x5C07F8 -or $stackCheck.Library -ine 'MSVCRT.dll' -or
    [BitConverter]::ToUInt16($ImageBytes,0x59B008-$ImageBase) -ne 0x25FF -or
    (Read-ImageWord 0x59B00A) -ne $stackCheck.VA) { throw 'Intervening clock helper changed' }
for ($i = 0; $i -lt $time.Count; $i++) {
    $at = [Convert]::ToInt32($time[$i].site_va, 16)
    $pos = $at - $ImageBase
    if ([BitConverter]::ToUInt16($ImageBytes,$pos-2) -ne 0x6A -or
        $seed[$i].site_va -ne (Format-ImageVA ($at + 19)) -or $ImageBytes[$pos + 11] -ne 0xE8 -or
        $at + 16 + [BitConverter]::ToInt32($ImageBytes, $pos + 12) -ne 0x59B008 -or
        $ImageBytes[$pos + 18] -ne 0x50) { throw 'Clock and seed pair mismatch' }
}
if ($seed[5].site_va -ne '004F6CE9' -or $ImageBytes[0x4F6CDA - $ImageBase] -ne 0x52) {
    throw 'Sixth seed site mismatch'
}
if ((Read-ImageWord 0x45D4E9) -ne 0x5C0084 -or (Read-ImageWord 0x45D51D) -ne 0x70EDC0 -or
    (Read-ImageWord 0x45D527) -ne 1000 -or $ImageBytes[0x45D52B - $ImageBase] -ne 0x76 -or
    (Read-ImageWord 0x45D552) -ne 100 -or (Read-ImageWord 0x45D567) -ne 0x70EDC0) {
    throw 'Tick operands changed'
}
"Checked $($pairs.Count) table pairs, $($labels.Count) labels, $references literal references, 6 seed paths and tick operands"

# Narrow independent check of the first call after each named IAT load.
# Only accept the operations observed on these short fall-through paths.
# Stop at the first call to avoid assuming anything about register preservation.
$registers = @{ ebx = 3; ebp = 5; esi = 6 }
$groups = @($clock | Where-Object kind -EQ 'register candidate' | Group-Object load_va)
if ($groups.Count -ne 11) { throw 'Register load count' }
$conditional = 0
foreach ($group in $groups) {
    $first = $group.Group[0]
    $reg = $registers[$first.register]
    $start = [Convert]::ToInt32($first.load_va,16)
    $call = [Convert]::ToInt32($first.site_va,16)
    $iat = [Convert]::ToInt32($first.iat_va,16)
    $p = $start - $ImageBase
    if ($null -eq $reg -or $ImageBytes[$p] -ne 0x8B -or $ImageBytes[$p+1] -ne 5+8*$reg -or
        (Read-ImageWord ($start+2)) -ne $iat -or $call-$start -gt 34) { throw "Load $start" }
    $p += 6
    while ($p -lt $call-$ImageBase) {
        $op = $ImageBytes[$p]
        if ($op -in 0x55,0x56,0x57,0x40) { $p++; continue } # pushes or inc eax
        if ($op -eq 0x75 -and $p+$ImageBase -eq 0x589146) {
            $conditional++
            $p += 2
            continue
        }
        if ($op -notin 0x33,0x84,0x88,0x89,0x8A,0x8B,0xC7,0xD8,0xD9) { throw "Review path $start" }
        $mode = $ImageBytes[$p+1]
        $dst = ($mode -shr 3) -band 7
        $mem = $mode -band 7
        $form = $mode -shr 6
        if (($op -in 0x33,0x8B -and $dst -eq $reg) -or
            ($op -eq 0x8A -and ($dst -band 3) -eq $reg)) { throw "Redefinition after $start" }
        if ($form -eq 3 -and $op -notin 0x33,0x84,0x8A,0x8B) { throw 'Unexpected register destination' }
        $p += 2
        if ($form -ne 3 -and $mem -eq 4) {
            $mem = $ImageBytes[$p] -band 7
            $p++
        }
        if ($form -eq 1) { $p++ }
        if ($form -eq 2 -or ($form -eq 0 -and $mem -eq 5)) { $p += 4 }
        if ($op -eq 0xC7) { $p += 4 }
    }
    if ($p -ne $call-$ImageBase -or $ImageBytes[$p] -ne 0xFF -or $ImageBytes[$p+1] -ne 0xD0+$reg) {
        throw "First call boundary or target mismatch $call"
    }
}
if ($conditional -ne 1) { throw 'First-call branch count changed' }
'First register calls: 10 straight paths and 1 conditional fall-through. MSVCRT _chkesp import matched.'

# Reject drift between the two consumers of this build's clock windows.
$checkSource = Get-Content -Raw -LiteralPath "$PSScriptRoot/check_clocks.py"
$exportSource = Get-Content -Raw -LiteralPath "$PSScriptRoot/Export-NativeClocks.ps1"
$windowPattern = '(0x[0-9A-F]{6})\s*[:=]\s*(0x[0-9A-F]{6})'
$windows = [regex]::Matches($checkSource, $windowPattern)
if ($windows.Count -ne 11 -or $checkSource -cnotmatch 'EXPECTED_CANDIDATE_COUNT = 26\b') {
    throw 'Clock verification bounds changed'
}
foreach ($match in $windows) {
    $low = $match.Groups[1].Value
    $high = $match.Groups[2].Value
    if (!$exportSource.Contains("$low = $high") -or (Format-ImageVA ([int]$low)) -notin $groups.Name) {
        throw "Clock window mismatch $low"
    }
}
'Checked 11 shared clock-window declarations against the CSV load groups'

# Confirm that the oracle's declarations point at the same setup assignments
# and callee-cleanup boundaries as the pinned image, without executing either.
$source = Get-Content -LiteralPath "$PSScriptRoot/oracle.py" -Raw
$decl = 'Helper\("(\w+)", (0x[0-9A-F]+), (0x[0-9A-F]+), (0x[0-9A-F]+), (0x[0-9A-F]+),'
$helpers = [regex]::Matches($source, $decl)
if ($helpers.Count -ne 3) { throw 'Expected three helper declarations' }
foreach ($m in $helpers) {
    $start, $end, $setup, $cell = 2..5 | ForEach-Object { [int]$m.Groups[$_].Value }
    if ($ImageBytes[$setup - $ImageBase] -ne 0xB8 -or $ImageBytes[$setup - $ImageBase + 5] -ne 0xA3 -or
        (Read-ImageWord ($setup + 1)) -ne $start -or (Read-ImageWord ($setup + 6)) -ne $cell -or
        $ImageBytes[$end - $ImageBase - 3] -ne 0xC2 -or
        [BitConverter]::ToUInt16($ImageBytes, $end - $ImageBase - 2) -ne 4) {
        throw "Review dispatch assignment or return for $($m.Groups[1].Value)"
    }
}
"Checked three oracle dispatch assignments and returns (static only)"
