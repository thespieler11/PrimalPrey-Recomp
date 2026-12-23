# Compare the archived animal tuning grammar to consumers in the pinned image.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive, [Parameter(Mandatory)][string]$Manifest,
      [Parameter(Mandatory)][string]$ScratchImage)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage
Add-Type -AssemblyName System.IO.Compression.FileSystem
$hashes = Get-Content -Raw -LiteralPath $Manifest | ConvertFrom-Json
$zip = [IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Archive).FullName)
try {
    $entry = $zip.Entries | Where-Object Name -IEQ 'Dinosaurs.sss'
    if (!$entry -or $entry.Length -gt 1MB) { throw 'Unexpected animal script' }
    $stream = $entry.Open()
    $memory = [IO.MemoryStream]::new()
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $stream.CopyTo($memory)
        $bytes = $memory.ToArray()
        $hash = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '')
        if ($hash -cne $hashes.($entry.FullName)) { throw 'Animal script hash mismatch' }
    } finally { $sha.Dispose(); $memory.Dispose(); $stream.Dispose() }
} finally { $zip.Dispose() }

# Count, literal push, literal VA. For the four speed/turn fields also
# check the shared getter slot and the destination offset independently.
$fields = @{
    WalkSpeed = @(10,0x41996B,0x5EDFC0,0x28)
    RunSpeed = @(10,0x419999,0x5EDFCC,0x24)
    WalkTurnRate = @(10,0x4199C7,0x5EDFD8,0x30)
    RunTurnRate = @(10,0x4199F5,0x5EDFE8,0x2C)
    FlightHeight = @(2,0x449E21,0x5F29EC)
    TreeColDistance = @(7,0x449EE1,0x5F2A10)
    Weight = @(10,0x449F41,0x5F2A20)
    Size = @(11,0x449F63,0x5F2A28)
    FootPrintScale = @(10,0x449DFF,0x5F29DC)
    HerdRadius = @(3,0x451E4A,0x5F31E8)
}
$counts = @{}
$used = @{}
$lists = [Collections.Generic.List[object]]::new()
$object = $scalar = $list = $parts = $duplicates = 0
foreach ($row in ([Text.Encoding]::ASCII.GetString($bytes) -split '\r\n')) {
    if ($row -match '^\s*object\s+') { $object++; continue }
    if ($row -notmatch '^\s*set\s+([\w-]+)\s+("[^"]*"|[^\s"/]+)') { continue }
    $key = $Matches[1]
    $value = $Matches[2].Trim('"')
    if (!$fields.ContainsKey($key)) { continue }
    if (!$used.ContainsKey($object)) { $used[$object] = @{} }
    if ($used[$object].ContainsKey($key)) {
        if ($key -ine 'Size') { throw 'Unexpected duplicate tuning key' }
        $duplicates++
    }
    $used[$object][$key] = $true
    $counts[$key] = 1 + [int]$counts[$key]
    if ($key -in 'Weight','Size','FootPrintScale','HerdRadius') {
        if ($value -notmatch '^\d+(:\d+){7}$') { throw 'Unexpected tuning list' }
        foreach ($v in $value.Split(':')) {
            if ([long]$v -gt [int]::MaxValue) { throw 'Tuning integer overflow' }
            $parts++
        }
        $lists.Add([int[]]$value.Split(':'))
        $list++
    } else {
        if ($value -notmatch '^\d+(\.\d+)?$') { throw 'Unexpected tuning scalar' }
        $scalar++
    }
}
if ($object -ne 12 -or $used.Count -ne 10 -or $scalar -ne 49 -or $list -ne 34 -or
    $parts -ne 272 -or $duplicates -ne 1) { throw 'Unexpected tuning inventory' }
foreach ($key in $fields.Keys) {
    $spec = $fields[$key]
    $at = $spec[1]
    $pos = $at-$ImageBase
    if ($counts[$key] -ne $spec[0] -or $ImageBytes[$pos] -ne 0x68 -or
        (Read-ImageWord ($at+1)) -ne $spec[2] -or (Read-ImageString $spec[2]) -ine $key) {
        throw "Unexpected lookup $key"
    }
    if ($spec.Count -eq 4 -and ($ImageBytes[$pos+25] -ne 0xFF -or $ImageBytes[$pos+27] -ne 0x58 -or
        $ImageBytes[$pos+41] -ne 0xD9 -or $ImageBytes[$pos+43] -ne $spec[3])) {
        throw "Unexpected getter or store $key"
    }
}
if ($ImageBytes[0x451E66-$ImageBase] -ne 0x68 -or (Read-ImageWord 0x451E67) -ne 0x5F31F4 -or
    (Read-ImageString 0x5F31F4) -ine 'FlightHeight') { throw 'Additional flight lookup changed' }
foreach ($site in 0x449E0A,0x449F4C,0x449F6E,0x451E58,0x449E30,0x449EF0,0x451E78,0x44E8CF) {
    $expected = if ($site -eq 0x44E8CF) { 0x451350 }
        elseif ($site -in 0x449E30,0x449EF0,0x451E78) { 0x44EBEA } else { 0x44E875 }
    if ($ImageBytes[$site-$ImageBase] -ne 0xE8 -or
        $site+5+[BitConverter]::ToInt32($ImageBytes,$site+1-$ImageBase) -ne $expected) {
        throw "Unexpected tuning call at $(Format-ImageVA $site)"
    }
}
foreach ($site in 0x449E0F,0x449F76) {
    if ([BitConverter]::ToUInt16($ImageBytes,$site-$ImageBase) -ne 0x35D8 -or
        (Read-ImageWord ($site+2)) -ne 0x5C1F64 -or [BitConverter]::ToSingle($ImageBytes,0x5C1F64-$ImageBase) -ne 100) {
        throw 'Expected scale divisor'
    }
}

# Ten static token/conversion sites. Two alternative paths consume pair two.
$imports = Get-NativeImports
$split = ($imports | Where-Object Name -CEQ strtok).VA
$number = ($imports | Where-Object Name -CEQ atof).VA
$sites = @(0x44E986,0x44E9B8,0x44E9F6,0x44EA28,0x44EA59,0x44EA8B,0x44EACA,0x44EAFC,0x44EB3A,0x44EB6C)
$stores = @(0x44E9A9,0x44E9DB,0x44EA19,0x44EA4B,0x44EA7C,0x44EAAE,0x44EAED,0x44EB1F,0x44EB5D,0x44EB8F)
$destinations = @(-276,-16,-276,-16,-288,-288,-276,-16,-276,-16)
for ($i=0; $i -lt $sites.Count; $i++) {
    $site = $sites[$i]
    $operand = if ($i) { $site-6 } else { $site-11 }
    $separator = Read-ImageWord $operand
    if ((Read-ImageWord ($site+2)) -ne $split -or (Read-ImageWord ($site+21)) -ne $number -or
        $separator -ne 0x5F2CEC+4*$i -or (Read-ImageString $separator) -cne ':') {
        throw "Unexpected numeric conversion $(Format-ImageVA $site)"
    }
    $store = $stores[$i]-$ImageBase
    $local = if ($ImageBytes[$store+1] -eq 0x5D) { $ImageBytes[$store+2]-256 }
        elseif ($ImageBytes[$store+1] -eq 0x9D) { [BitConverter]::ToInt32($ImageBytes,$store+2) }
        else { throw 'Unexpected conversion destination' }
    if ($ImageBytes[$store] -ne 0xD9 -or $local -ne $destinations[$i]) { throw 'Unexpected pair store' }
}
foreach ($branch in @(@(0x44E9EB,0x44EA50),@(0x44EB2F,0x44EB92))) {
    $at = $branch[0]
    if ((Read-ImageWord ($at-5)) -ne 0x1C0 -or $ImageBytes[$at-1-$ImageBase] -ne 0 -or
        $ImageBytes[$at-$ImageBase] -ne 0x75 -or $at+2+$ImageBytes[$at+1-$ImageBase] -ne $branch[1]) {
        throw 'Unexpected pair selector'
    }
}
if ($ImageBytes[0x44EABA-$ImageBase] -ne 18 -or
    $ImageBytes[0x44EA4E-$ImageBase] -ne 0xEB -or 0x44EA50+$ImageBytes[0x44EA4F-$ImageBase] -ne 0x44EAB4 -or
    [BitConverter]::ToUInt16($ImageBytes,0x44EABB-$ImageBase) -ne 0x8E0F -or
    0x44EAC1+(Read-ImageWord 0x44EABD) -ne 0x44EB92 -or
    (Read-ImageWord 0x44EBA3) -ne 0x1D4) { throw 'Unexpected threshold or interpolation field' }
foreach ($op in @(@(0x44EB92,0x45D9),@(0x44EB95,0xA5D8),@(0x44EBA1,0x8AD8),@(0x44EBA7,0x85D8))) {
    if ([BitConverter]::ToUInt16($ImageBytes,$op[0]-$ImageBase) -ne $op[1]) { throw 'Unexpected interpolation operation' }
}
# Compare the sequential store model to a pair index calculation. This
# checks the translation of the branches, without executing game or C++ code.
$cases = 0
$lists.Add([int[]]@(1,5,20,12,30,42,47,67))
foreach ($selector in 18,19) {
    foreach ($field in 0,1,-1) {
        $writes = @(0,1)
        if (!$field) { $writes += @(2,3) } else { $writes += @(4,5) }
        if ($selector -gt $ImageBytes[0x44EABA-$ImageBase]) {
            $writes += @(6,7)
            if (!$field) { $writes += @(8,9) }
        }
        $index = 4*[int]($selector -gt 18) + 2*[int]($field -eq 0)
        foreach ($values in $lists) {
            $locals = @{}
            $cursor = 0
            foreach ($write in $writes) {
                $locals[$destinations[$write]] = [float]$values[$cursor++]
            }
            $a = [double]$locals[-276]
            $b = [double]$locals[-16]
            if ($a -ne [float]$values[$index] -or $b -ne [float]$values[$index+1]) { throw 'Pair index mismatch' }
            foreach ($factor in 0,0.25,1,1.5) {
                $value = [float]($a + ($b-$a)*$factor)
                if ($value -ne [float]((1-$factor)*$a + $factor*$b)) { throw 'Interpolation mismatch' }
                $cases++
            }
        }
    }
}
if ($cases -ne 840) { throw 'Motion case count changed' }
"Pair model checks=$cases including one synthetic list, before C++ parity"
"Motion objects=$($used.Count)/$object scalars=$scalar lists=$list components=$parts repeated keys=$duplicates"
'Eleven key references, ten token sites, four getter destinations, pair selectors, scale divisors and interpolation operands matched.'
