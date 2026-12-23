# Independent format census, no extraction, no asset or save writes.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive, [Parameter(Mandatory)][string]$Manifest,
      [switch]$ReportUnknown)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression.FileSystem
$hashes = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json

function Read-CheckedEntry($Entry) {
    if ($Entry.Name -notmatch '\.(sss|wav)$' -or $Entry.Length -gt 16MB) { throw 'Unexpected entry' }
    $stream = $Entry.Open()
    $memory = [IO.MemoryStream]::new()
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $stream.CopyTo($memory)
        $bytes = $memory.ToArray()
        $hash = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '')
        if ($hash -cne $hashes.($Entry.FullName)) { throw "Hash mismatch in $($Entry.Name)" }
        return ,$bytes
    } finally {
        $stream.Dispose()
        $memory.Dispose()
        $sha.Dispose()
    }
}

function Read-WaveSummary([byte[]]$Bytes) {
    $ascii = [Text.Encoding]::ASCII
    if ($Bytes.Length -lt 12 -or $ascii.GetString($Bytes, 0, 4) -cne 'RIFF' -or
        $ascii.GetString($Bytes, 8, 4) -cne 'WAVE' -or [BitConverter]::ToUInt32($Bytes, 4) + 8 -ne $Bytes.Length) {
        throw 'RIFF size or type mismatch'
    }
    $chunks = @{}
    $pos = 12
    while ($pos -lt $Bytes.Length) {
        if ($pos + 8 -gt $Bytes.Length) { throw 'Truncated RIFF chunk header' }
        $id = $ascii.GetString($Bytes, $pos, 4)
        $length = [BitConverter]::ToUInt32($Bytes, $pos + 4)
        $start = $pos + 8
        $pos = $start + $length + ($length % 2)
        if ($pos -gt $Bytes.Length -or $id -cnotin 'fmt ','data','LIST','fact','acid') {
            throw "Review RIFF chunk $id"
        }
        $chunks.Add($id, [pscustomobject]@{ Start = $start; Size = $length })
    }
    $fmt = $chunks['fmt ']
    $size = $chunks['data'].Size
    if ($fmt.Size -lt 16 -or !$size) { throw 'Missing WAVE data or short fmt' }
    $tag = [BitConverter]::ToUInt16($Bytes, $fmt.Start)
    $channels = [BitConverter]::ToUInt16($Bytes, $fmt.Start + 2)
    $rate = [BitConverter]::ToUInt32($Bytes, $fmt.Start + 4)
    $byteRate = [BitConverter]::ToUInt32($Bytes, $fmt.Start + 8)
    $block = [BitConverter]::ToUInt16($Bytes, $fmt.Start + 12)
    $bits = [BitConverter]::ToUInt16($Bytes, $fmt.Start + 14)
    if ($channels -ne 1 -or !$block -or !$byteRate -or $size % $block) { throw 'Unexpected channel or block layout' }
    $padding = 0
    if ($tag -eq 1) {
        if ($fmt.Size -ne 16 -or $bits -ne 16 -or $block -ne 2 -or $rate -notin 22050,44100 -or
            $byteRate -ne 2 * $rate -or $chunks.ContainsKey('fact')) {
            throw 'Unexpected PCM layout'
        }
        $frames = $size / $block
    } elseif ($tag -eq 2) {
        if ($fmt.Size -ne 50 -or $bits -ne 4 -or $block -ne 512 -or $rate -ne 22050 -or
            [BitConverter]::ToUInt16($Bytes, $fmt.Start + 16) -ne 32 -or
            [BitConverter]::ToUInt16($Bytes, $fmt.Start + 18) -ne 1012 -or
            [BitConverter]::ToUInt16($Bytes, $fmt.Start + 20) -ne 7 -or $chunks['fact'].Size -ne 4) {
            throw 'Unexpected Microsoft ADPCM layout'
        }
        $frames = [BitConverter]::ToUInt32($Bytes, $chunks['fact'].Start)
        $padding = $size / $block * 1012 - $frames
        if ($padding -lt 0 -or $padding -ge 1012) { throw 'Invalid last block frame count' }
    } else { throw "Unexpected WAVE format $tag" }
    $infoEntries = $oddEntries = $outerPad = 0
    if ($chunks.ContainsKey('LIST')) {
        $p = $chunks.LIST.Start
        $end = $p + $chunks.LIST.Size
        if ($end - $p -lt 4 -or $ascii.GetString($Bytes, $p, 4) -cne 'INFO') { throw 'Unexpected LIST type' }
        $p += 4
        while ($p -lt $end) {
            if ($end - $p -lt 8) { throw 'Short INFO header' }
            $n = [BitConverter]::ToUInt32($Bytes, $p + 4)
            $p += 8
            if ($n -gt $end - $p) { throw 'Short INFO payload' }
            $p += $n
            if ($n % 2) {
                $oddEntries++
                if ($p -lt $end) { $p++ } else { $outerPad++ }
            }
            $infoEntries++
        }
    }
    if ($chunks.ContainsKey('acid') -and $chunks.acid.Size -ne 24) { throw 'Unexpected acid size' }
    [pscustomobject]@{
        Tag = $tag; Rate = $rate; Bytes = $size; Frames = $frames; Padding = $padding
        Info = $chunks.ContainsKey('LIST'); Acid = $chunks.ContainsKey('acid')
        Entries = $infoEntries; Odd = $oddEntries; Outer = $outerPad; ByteRate = $byteRate
    }
}

$zip = [IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Archive).FullName)
$stems = @{}
$scripts = @{}
try {
    $audio = @(foreach ($entry in $zip.Entries) {
        if ($entry.Name -like '*.wav') {
            $stems.Add([IO.Path]::GetFileNameWithoutExtension($entry.Name), $true)
            Read-WaveSummary (Read-CheckedEntry $entry)
        } elseif ($entry.Name -like '*.sss') {
            $raw = Read-CheckedEntry $entry
            $scripts.Add($entry.Name, [Text.Encoding]::GetEncoding(28591).GetString($raw))
        }
    })
} finally { $zip.Dispose() }

# A separate line grammar, independent of the C++ token reader. Only the
# measured warning locations are accepted. The diagnostic reports no body text.
$known = '^(?:herdsize|timeofday|carnivore|size|numneed|footprintscale|deathdropsounddelay|loopsound|footsound0[0-3]|splashsound0[01]|sound(?:0[0-9]|10))$'
$keys = @{}
$unknown = @{}
$sound = @{}
$warnings = [Collections.Generic.List[string]]::new()
$bytes = $objects = $assignments = $unmapped = $pairs = $silent = $named = 0
$events = $unresolved = $emptyLoops = $namedLoops = 0
foreach ($name in $scripts.Keys | Sort-Object) {
    $text = $scripts[$name]
    if ($text -match '[^\x00-\x7F]|\r(?!\n)|(?<!\r)\n' -or !$text.EndsWith([char]10)) {
        throw "Unexpected encoding or line endings in $name"
    }
    $bytes += $text.Length
    $state = 'outside'
    $line = 0
    $count = $fields = 0
    foreach ($record in ($text -split '\r\n')) {
        $line++
        if ($record -match '^\s*(?://.*)?$') { continue }
        if ($state -eq 'outside' -and $record -match '^\s*object\s+[\w:]+\s*(?://.*)?$') {
            $state = 'opening'
            $count++
            $seen = @{}
        } elseif ($state -eq 'opening' -and $record -match '^\s*\{\s*(?://.*)?$') {
            $state = 'inside'
        } elseif ($state -eq 'inside' -and $record -match '^\s*\}\s*(?://.*)?$') {
            $state = 'outside'
        } elseif ($state -eq 'inside' -and
            $record -match '^\s*set\s+([\w-]+)\s+("[^"]*"|[^\s"/]+|"[^"]*$)\s*(?://.*)?$') {
            $key = $Matches[1]
            $value = $Matches[2]
            $fields++
            $keys[$key] = $true
            if ($seen.ContainsKey($key)) { $warnings.Add("$name $line duplicate $($seen[$key])") }
            else { $seen[$key] = $line }
            if ($value.StartsWith('"') -and !$value.EndsWith('"')) { $warnings.Add("$name $line quote") }
            if ($key -notmatch $known) {
                $unknown[$key] = 1 + [int]$unknown[$key]
                $unmapped++
            }
            if ($value -match '^"\d+:\d+"$') { $pairs++ }
            if ($key -match '^(?:foot|splash)sound\d\d$') {
                $stem = $value.Trim('"')
                if ($stem -eq 'none') { $silent++ }
                elseif ($stems.ContainsKey($stem)) { $sound[$stem] = $true; $named++ }
                else { throw "Missing WAVE stem in $name line $line" }
            } elseif ($key -eq 'LoopSound') {
                $stem = ($value.Trim('"') -split ':')[-1]
                if (!$stem) { $emptyLoops++ }
                elseif ($stems.ContainsKey($stem)) { $namedLoops++ }
                else { throw 'Unresolved loop stem' }
            } elseif ($key -match '^sound\d\d$') {
                $events++
                $stem = ($value.Trim('"') -split ':')[-1].TrimEnd(']')
                if (!$stems.ContainsKey($stem)) { $unresolved++ }
            }
        } else { throw "Review $name line $line in state $state" }
    }
    if ($state -ne 'outside') { throw "Unfinished $name" }
    $objects += $count
    $assignments += $fields
    "$name objects=$count fields=$fields"
}
if ($scripts.Count -ne 14 -or $bytes -ne 125494 -or $objects -ne 83 -or $assignments -ne 1851 -or
    $keys.Count -ne 500 -or $pairs -ne 43 -or $unmapped -ne 1692 -or $unknown.Count -ne 475 -or
    ($warnings -join '|') -cne 'Dinosaurs.sss 931 duplicate 929|Missions.sss 565 duplicate 533|Missions.sss 703 quote') {
    throw 'Unexpected SSS inventory'
}
if ($audio.Count -ne 118 -or $named -ne 44 -or $silent -ne 4 -or $sound.Count -ne 10 -or
    $namedLoops -ne 1 -or $emptyLoops -ne 1 -or $events -ne 22 -or $unresolved -ne 22) {
    throw 'Unexpected audio inventory'
}
"SSS bytes=$bytes objects=$objects fields=$assignments keys=$($keys.Count) pairs=$pairs unmodeled=$unmapped/$($unknown.Count)"
$warnings
foreach ($group in $audio | Group-Object Tag,Rate) {
    $payload = ($group.Group | Measure-Object Bytes -Sum).Sum
    $samples = ($group.Group | Measure-Object Frames -Sum).Sum
    "WAVE tag,Hz=$($group.Name) files=$($group.Count) payload=$payload frames=$samples"
}
$tail = $audio | Where-Object Tag -EQ 2 | Measure-Object Padding -Sum -Minimum -Maximum
if (($audio | Measure-Object Entries -Sum).Sum -ne 291 -or ($audio | Measure-Object Odd -Sum).Sum -ne 194 -or
    ($audio | Measure-Object Outer -Sum).Sum -or @($audio | Where-Object { $_.Tag -eq 2 -and $_.ByteRate -ne 11155 }).Count) {
    throw 'WAVE metadata layout changed'
}
"INFO fields=$(($audio | Measure-Object Entries -Sum).Sum) odd=$(($audio | Measure-Object Odd -Sum).Sum) outerPad=$(($audio | Measure-Object Outer -Sum).Sum)"
"ADPCM byte rates=$(($audio | Where-Object Tag -EQ 2 | Select-Object -ExpandProperty ByteRate -Unique) -join ',')"
"WAVE INFO=$(@($audio | Where-Object Info).Count) acid=$(@($audio | Where-Object Acid).Count) frame padding=$($tail.Sum) range=$($tail.Minimum)..$($tail.Maximum)"
"Foot/splash matched=$named unique=$($sound.Count) none=$silent"
"Loops matched=$namedLoops empty=$emptyLoops event suffixes unresolved=$unresolved/$events"
if ($ReportUnknown) {
    foreach ($key in $unknown.Keys | Sort-Object) { "$key $($unknown[$key])" }
}
