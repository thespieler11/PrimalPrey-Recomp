# Check a private Lab snapshot in memory. No save paths, extraction, values in logs or game launch.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [Parameter(Mandatory)][string]$Manifest,
    [Parameter(Mandatory)][string]$ScratchImage
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Get-ReferencedText([int]$Site, [int]$StringVA) {
    if ($ImageBytes[$Site - $ImageBase] -ne 104 -or (Read-ImageWord ($Site + 1)) -ne $StringVA) {
        throw "Unexpected operand at $(Format-ImageVA $Site)"
    }
    Read-ImageString $StringVA
}

$names = @('trophies.txt', 'config.cfg', 'Prefs/DinoPrefs.txt')
foreach ($a in 1..4) {
    foreach ($b in 1..3) { $names += "ep$a$b.dat" }
}
$hashes = Get-Content -Raw -LiteralPath $Manifest | ConvertFrom-Json
$zip = [IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Archive).FullName)
$files = @{}
try {
    foreach ($entry in $zip.Entries) {
        if ($entry.FullName -notin $names) { continue }
        if ($entry.Length -gt 1MB) { throw 'Unexpected save size' }
        $stream = $entry.Open()
        $copy = [IO.MemoryStream]::new()
        try {
            $stream.CopyTo($copy)
            $bytes = $copy.ToArray()
        } finally { $stream.Dispose(); $copy.Dispose() }
        $sha = [Security.Cryptography.SHA256]::Create()
        try { $digest = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '') }
        finally { $sha.Dispose() }
        if ($digest -cne $hashes.($entry.FullName)) { throw 'Save entry hash mismatch' }
        $text = $ByteEncoding.GetString($bytes)
        if ($text -cmatch '[^\x20-\x7e\r\n]|(?<!\r)\n|\r(?!\n)' -or !$text.EndsWith([string][char]10)) {
            throw 'Unexpected text encoding or line endings'
        }
        $files.Add($entry.FullName, $text)
    }
} finally { $zip.Dispose() }
if ($files.Count -ne 15) { throw 'Missing save entries' }

if ((Get-ReferencedText 0x446EE0 0x5F2628) -ine 'config.cfg' -or
    (Get-ReferencedText 0x4CED24 0x5FC558) -ine 'trophies.txt' -or
    (Get-ReferencedText 0x4CEFF2 0x5FC568) -ine 'trophies.txt' -or
    (Get-ReferencedText 0x469695 0x5F4830) -ine 'ep%01d%01d.dat') { throw 'File names changed' }

$marker = Get-ReferencedText 0x469709 0x5F4840
foreach ($name in $names | Where-Object { $_ -like 'ep*' }) {
    if ($files[$name].Length -ne 7 -or $files[$name] -cne ($marker + [char]13 + [char]10)) {
        throw 'Unexpected episode marker'
    }
}

$prefs = $files['Prefs/DinoPrefs.txt']
if ($prefs.Length -ne 68 -or $prefs -cnotmatch '^set \S+ \d+\r\nlayout \S+ \S+:\S+ \S+:\S+\r\n\z') {
    throw 'Review preferences layout'
}
$trophies = $files['trophies.txt']
$rows = $trophies -split '\r\n'
if ($trophies.Length -ne 73 -or $rows.Count -ne 7 -or $rows[0] -cnotmatch '^\d+ \d+ \d+$' -or
    $rows[1] -cnotmatch '^\d+ \S+ \S+( \d+){9}$' -or $rows[3] -or $rows[5] -or $rows[6] -or
    $rows[2] -cne ((Get-ReferencedText 0x4CEAD4 0x5FC540) + ' ') -or
    $rows[4] -cne ((Get-ReferencedText 0x4CEB2B 0x5FC54C) + ' ')) {
    throw 'Review trophy record boundaries'
}

$config = $files['config.cfg']
$sets = $numbers = $binds = $second = $comments = $blanks = 0
foreach ($row in ($config.Substring(0, $config.Length - 2) -split '\r\n')) {
    if (!$row) { $blanks++ }
    elseif ($row.StartsWith('--')) { $comments++ }
    elseif ($row -cmatch '^set\s+[^\s"]+\s+"([^"]*)"\s*$') {
        $sets++
        if ($Matches[1] -cmatch '^[+-]?\d+$') { $numbers++ }
    }
    elseif ($row -cmatch '^bind\s+[^\s"]+\s+"([^"]*)"\s+"([^"]*)"\s*$') {
        $binds++
        if ($Matches[2].Length) { $second++ }
    }
    else { throw 'Unaccounted config row' }
}
if ($config.Length -ne 2981 -or $sets -ne 71 -or $numbers -ne 64 -or $binds -ne 37 -or
    $second -ne 3 -or $comments -ne 5 -or $blanks -ne 10) { throw 'Config totals differ' }
'15 verified archive entries, 12 matching episode markers, 2 preference records, 6 trophy lines'
"config: $sets settings ($numbers integer), $binds bindings ($second nonempty second actions), $comments comments, $blanks blanks"
