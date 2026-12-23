# Produce symbol metadata only. No game files, code bytes or log messages are exported.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ScratchImage, [switch]$Check)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage

$data = $Sections | Where-Object Name -CEQ '.data'
$ro = $Sections | Where-Object Name -CEQ '.rdata'
$code = @($Sections | Where-Object Code)
$types = @{}
$names = @{}
$counts = @{ Class = 0; Struct = 0; Nested = 0; Template = 0 }
$pointerCount = 0
# The engine notes identify the parser type descriptor independently of the scan.
$typeInfo = Read-ImageWord 0x5ED6A8
foreach ($m in [regex]::Matches($data.Text, (Get-WordPattern $typeInfo))) {
    $td = $data.Start + $m.Index
    $raw = Read-ImageString ($td + 8)
    if (($td % 4) -or (Read-ImageWord ($td + 4))) { throw "Unexpected type header at $td" }
    if ($raw.StartsWith('.P')) { $pointerCount++; continue }
    if ($raw -cnotmatch '^\.\?A([VU])([!-~]+)@@$') { throw "Unknown descriptor at $td" }
    $kind = if ($Matches[1] -eq 'U') { 'Struct' } else { 'Class' }
    $name = $Matches[2]
    if ($name.StartsWith('?$')) {
        # Keep the encoded specialization, including its closing delimiters.
        $kind = 'Template'
        $name = $raw
    } elseif ($name.Contains('@')) {
        $kind = 'Nested'
        # Suppress an anonymous scope containing a source path.
        $parts = ($name -replace '@\?%.*$', '@(local)') -split '@'
        [array]::Reverse($parts)
        $name = $parts -join '::'
    }
    if ($name -match '[\\/]') { throw 'Unexpected path in type' }
    $counts[$kind]++
    $types.Add($td, [pscustomobject]@{
        Name = $name; Kind = $kind; TD = $td; Locator = 0; Hierarchy = 0; Table = 0; Parent = 0
        Chain = @(); InBaseList = $false
    })
    $names.Add($name, $td)
}
$allTags = [regex]::Matches($ImageText, '\.\?A[VU][!-~]{1,250}?@@\x00')
if ($allTags.Count -ne $types.Count) { throw 'Type tag and header inventories disagree' }
foreach ($m in $allTags) {
    if (!$types.ContainsKey($ImageBase + $m.Index - 8)) { throw 'Unaccounted type tag' }
}

# This pinned build has absolute 32-bit pointers. Index aligned references into
# .rdata, then follow locator -> hierarchy -> base array -> base descriptors.
$refs = @{}
$locators = @{}
foreach ($m in [regex]::Matches($ro.Text, '(?s)(?=..[\x5C-\x5E]\x00)')) {
    if ($m.Index % 4) { continue }
    $site = $ro.Start + $m.Index
    $ptr = [int](Read-ImageWord $site)
    if ($ptr -ge $ro.End) { continue }
    if (!$refs.ContainsKey($ptr)) { $refs[$ptr] = [Collections.Generic.List[int]]::new() }
    $refs[$ptr].Add($site)
    # A hierarchy pointer is the fifth word of the complete object locator.
    if ($m.Index -lt 16) { continue }
    $td = Read-ImageWord ($site - 4)
    if ($td -gt [int]::MaxValue -or !$types.ContainsKey([int]$td)) { continue }
    $col = $site - 16
    if ((Read-ImageWord $col) -or (Read-ImageWord $ptr)) { continue }
    if ((Read-ImageWord ($col + 4)) -or (Read-ImageWord ($col + 8)) -or (Read-ImageWord ($ptr + 4))) {
        throw "Unexpected secondary, virtual or multiple inheritance at $col"
    }
    $type = $types[[int]$td]
    if ($type.Locator) { throw "Duplicate locator for $($type.Name)" }
    $type.Locator = $col
    $type.Hierarchy = $ptr
    $locators.Add($col, $type)
}
foreach ($type in $locators.Values) {
    $sites = @($refs[$type.Locator])
    if ($sites.Count -ne 1) { throw "Ambiguous table at $($type.Locator)" }
    $type.Table = $sites[0] + 4
    $first = Read-ImageWord $type.Table
    if (!($code | Where-Object { $first -ge $_.Start -and $first -lt $_.End })) {
        throw "Non-code table entry at $($type.Table)"
    }
    $count = Read-ImageWord ($type.Hierarchy + 8)
    $list = Read-ImageWord ($type.Hierarchy + 12)
    if (!$count -or $count -gt 64 -or $list -lt $ro.Start -or $list + 4*$count -gt $ro.End) {
        throw 'Invalid base list'
    }
    $type.Chain = @(for ($i = 0; $i -lt $count; $i++) {
        $bcd = Read-ImageWord ($list + $i*4)
        if ($bcd -lt $ro.Start -or $bcd + 24 -gt $ro.End) { throw 'Invalid base descriptor' }
        $id = [int](Read-ImageWord $bcd)
        if (!$types.ContainsKey($id) -or (Read-ImageWord ($bcd + 4)) -ne $count - 1 - $i) {
            throw "Unexpected hierarchy at $bcd"
        }
        $types[$id].InBaseList = $true
        $id
    })
    if ($type.Chain[0] -ne $type.TD) { throw 'Hierarchy root mismatch' }
    for ($i = 1; $i -lt $count; $i++) {
        $child = $types[$type.Chain[$i - 1]]
        $parent = $type.Chain[$i]
        if ($child.Parent -and $child.Parent -ne $parent) { throw 'Conflicting parent' }
        $child.Parent = $parent
    }
}
# Cross-check unrelated slots against the engine lane's saved frame analysis.
foreach ($anchor in @(
    @('SD3D6Parser', 0x5C4AE4, 0x50, 0x4DD8C0),
    @('SD3D6Parser', 0x5C4AE4, 0x28C, 0x512570),
    @('CTex2XAARen', 0x5C56A4, 0x28, 0x529933)
)) {
    $table = $types[$names[$anchor[0]]].Table
    if ($table -ne $anchor[1] -or (Read-ImageWord ($table + $anchor[2])) -ne $anchor[3]) {
        throw "Table cross-check failed for $($anchor[0])"
    }
}

$ordered = @($types.Values | Sort-Object TD)
$symbols = foreach ($type in $ordered) {
    [pscustomobject]@{
        kind = $type.Kind; name = $type.Name; source = 'RTTI'; confidence = 'high'
        type_va = Format-ImageVA $type.TD; locator_va = Format-ImageVA $type.Locator
        hierarchy_va = Format-ImageVA $type.Hierarchy; vtable_va = Format-ImageVA $type.Table
        base_type_va = Format-ImageVA $type.Parent; string_va = ''; name_va = ''; push_va = ''
    }
}
# Only candidate PUSH imm32 references, never inferred function boundaries.
$pushes = @{}
foreach ($section in $code) {
    foreach ($m in [regex]::Matches($section.Text, '(?s)(?=\x68..[\x5E-\x60]\x00)')) {
        $site = $section.Start + $m.Index
        $ptr = [int](Read-ImageWord ($site + 1))
        $pushes[$ptr] = @($pushes[$ptr]) + (Format-ImageVA $site)
    }
}
# A space or line break may precede the bracket. Exclude progress labels and
# format specifiers. Keep the start of the literal distinct from the name.
$pattern = '(?<=\x00|\[)[A-Za-z_][A-Za-z_0-9]*::~?[A-Za-z_][A-Za-z_0-9]*'
$methods = foreach ($m in [regex]::Matches($data.Text, $pattern)) {
    $nameVA = $data.Start + $m.Index
    $start = $nameVA
    while ($start % 4) { $start-- }
    if ($nameVA -ne $start -and $data.Text[$m.Index-1] -ne '[') { throw 'Unaligned label' }
    if ($nameVA -gt $start + 1 -and $ImageText.Substring($start - $ImageBase, $nameVA - $start - 1) -match '\S') {
        throw 'Unexpected label prefix'
    }
    [pscustomobject]@{
        kind = 'MethodLabel'; name = $m.Value; source = 'log string'; confidence = 'medium'
        type_va = ''; locator_va = ''; hierarchy_va = ''; vtable_va = ''; base_type_va = ''
        string_va = Format-ImageVA $start; name_va = Format-ImageVA $nameVA
        push_va = ($pushes[$start] | Where-Object { $_ }) -join '|'
    }
}
$rows = @($symbols) + @($methods)
Write-NativeMap 'SYMBOLS.csv' ($rows | ConvertTo-Csv -NoTypeInformation) -Check:$Check

$missing = @($ordered | Where-Object { !$_.Table })
$baseOnly = @($missing | Where-Object InBaseList)
$focus = 'SApplicationFrame','SMsgHandler','SParser','SMesh','SModelFrame','SAnimation','STextureData',
         'SD3D6Parser','CTex2XAARen','SMapDH3','SZoneActor','SActorWorldUpdater','SClientPhysics',
         'SAnimalWorld','SDinosaurBrain','SDXSound','SSoundEmitter'
$unique = @($methods.name | Sort-Object -CaseSensitive -Unique)
$withRef = @($methods | Where-Object push_va)
$report = @(
    '# Native type and virtual table inventory'
    ''
    'Generated by [Export-NativeSymbols.ps1](../../Tools/native/Export-NativeSymbols.ps1) from the SHA-256 pinned 1.0.0.1 PE32. All addresses are preferred VAs at image base 00400000.'
    ''
    '## Coverage'
    ''
    "The two type scans agree on $($types.Count) descriptors. These include $($counts.Class) simple class names, $($counts.Struct) simple struct, $($counts.Nested) scoped names and $($counts.Template) template specializations. The inventory excludes $pointerCount pointer descriptors."
    ''
    "The scan linked $($locators.Count) complete object locators to distinct types and local tables. Of $($missing.Count) descriptors without a linked table, $($baseOnly.Count) occur in another hierarchy. Blank addresses in [SYMBOLS.csv](SYMBOLS.csv) mean no local match. No external vtable address is assumed."
    ''
    "The CSV also records $($methods.Count) occurrences of $($unique.Count) distinct method labels. Of these, $($withRef.Count) have a candidate PUSH of the aligned literal address in a code section. The push_va column gives those instruction candidates, separated by a vertical bar. Names alone do not establish function entries, class membership or executed paths."
    ''
    '## Initial systems'
    ''
    'The base chain runs from immediate parent outward. The full CSV gives the parent descriptor VA for all recovered edges, including base-only types.'
    ''
    '| Type | Type descriptor | Locator | Hierarchy | First slot VA | Base chain |'
    '| --- | --- | --- | --- | --- | --- |'
    foreach ($name in $focus) {
        $type = $types[$names[$name]]
        $parents = @($type.Chain | Select-Object -Skip 1 | ForEach-Object { $types[$_].Name })
        '| {0} | {1} | {2} | {3} | {4} | {5} |' -f $name, (Format-ImageVA $type.TD),
            (Format-ImageVA $type.Locator), (Format-ImageVA $type.Hierarchy),
            (Format-ImageVA $type.Table), ($parents -join ' / ')
    }
    ''
    '## Checks and boundaries'
    ''
    "The parser descriptor at 005ED6A8 supplies the type_info table address $(Format-ImageVA $typeInfo). Each matching data header has a zero spare word. A separate scan of class and struct tags agrees on every descriptor address. Encoded template names retain their delimiters. An anonymous scope is displayed as (local) to omit a source path."
    ''
    'Every linked table has one aligned locator reference in .rdata and a first entry in executable code. All matched locators have zero offsets. Each hierarchy has zero flags, the expected root and descending contained-base counts. Parent edges agree across shared chains. These checks are specific to this image. They do not establish table lengths or rule out stripped types.'
    ''
    'Checks against [engine findings](../../AGENT_COMMS/lanes/engine-findings.md) use byte offsets. SD3D6Parser +50 points to 004DD8C0 and +28C to 00512570. CTex2XAARen +28 points to 00529933. The checks read file values only.'
    ''
    'Method label extraction takes an ASCII identifier pair at string start or immediately after an opening bracket in .data. The string VA includes any leading space or newline in the aligned word. Formatted names and free-standing progress labels are outside this rule.'
)
Write-NativeMap 'VTABLES.md' $report -Check:$Check
"types=$($types.Count) tables=$($locators.Count) unlinked=$($missing.Count) labels=$($methods.Count) distinct=$($unique.Count) anchors=3"
