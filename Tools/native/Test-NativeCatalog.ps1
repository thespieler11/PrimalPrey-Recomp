# Sequential read-only check for the archived 1.0.0.1 catalogue.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive, [Parameter(Mandatory)][string]$Manifest)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression.FileSystem
$hashes = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
$zip = [IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Archive).FullName)
$copy = [IO.MemoryStream]::new()
try {
    $entry = $zip.Entries | Where-Object Name -IEQ 'Dino.cat'
    if ($entry.Length -ne 83523) { throw 'Unexpected catalogue size' }
    $stream = $entry.Open()
    try { $stream.CopyTo($copy) } finally { $stream.Dispose() }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $digest = [BitConverter]::ToString($sha.ComputeHash($copy.ToArray())).Replace('-', '') }
    finally { $sha.Dispose() }
    if ($digest -cne $hashes.($entry.FullName)) { throw 'Catalogue hash mismatch' }
    $wave = @{}
    foreach ($file in $zip.Entries | Where-Object Name -like '*.wav') {
        $wave.Add([IO.Path]::GetFileNameWithoutExtension($file.Name), $true)
    }
} finally { $zip.Dispose() }

$copy.Position = 0
$reader = [IO.BinaryReader]::new($copy)
$schema = @{ SCatalogItem = 3; STextureData = 1; SFileFinder = 1; SModelFrame = 1; SFrame = 3 }
$ids = [Collections.Generic.List[object]]::new()
$ids.Add($null) # Index zero is not a class or an object.
$classes = @{}
$items = [Collections.Generic.List[object]]::new()
$links = [Collections.Generic.List[object]]::new()
$create = [Collections.Generic.List[object]]::new()

function Read-CatalogBytes([int]$Count) {
    $result = $reader.ReadBytes($Count)
    if ($result.Length -ne $Count) { throw 'Catalogue truncated' }
    return ,$result
}

function Read-CatalogString {
    $length = $reader.ReadByte()
    if ($length -eq 255) { throw 'Review extended string length' }
    $value = [Text.Encoding]::GetEncoding(28591).GetString((Read-CatalogBytes $length))
    if ($value -cmatch '[^\x20-\x7e]') { throw "Unexpected text near $($copy.Position)" }
    $value
}

function Read-CatalogObject([string]$Expected, [int]$Depth) {
    if ($Depth -gt 8) { throw 'Unexpected catalogue nesting' }
    $offset = $copy.Position
    $tag = $reader.ReadUInt16()
    if ($tag -eq 65535) {
        $version = $reader.ReadUInt16()
        $length = $reader.ReadUInt16()
        $name = [Text.Encoding]::ASCII.GetString((Read-CatalogBytes $length))
        if ($name -cne $Expected -or $version -ne $schema[$name]) { throw "Unexpected class at $offset" }
        $classes.Add($name, $ids.Count)
        $ids.Add($name)
    } elseif ($tag -band 0x8000) {
        if (($tag -band 0x7FFF) -ne $classes[$Expected]) { throw "Class ID at $offset" }
    } else {
        if (!$tag -or $tag -ge $ids.Count -or $ids[$tag] -is [string] -or
            $ids[$tag].Class -cne $Expected) { throw "Invalid reference at $offset" }
        return $ids[$tag]
    }

    # Both a first-use class descriptor and every new instance take positions
    # in the shared index. Register the instance before reading its children.
    $obj = [pscustomobject]@{
        ID = $ids.Count; Class = $Expected; Offset = $offset; Kind = 0; Level = $Depth
        First = ''; Second = ''; ChildCount = 0; References = @(); Distances = ''
    }
    $ids.Add($obj)
    $create.Add($obj)
    switch ($Expected) {
        'STextureData' {
            $obj.First = Read-CatalogString
            [void](Read-CatalogBytes 16)
        }
        'SFileFinder' {
            $obj.First = Read-CatalogString
            $obj.Second = Read-CatalogString
            [void](Read-CatalogBytes 12)
        }
        'SModelFrame' {
            $obj.First = Read-CatalogString
            $obj.Second = Read-CatalogString
            [void](Read-CatalogBytes 22)
        }
        'SFrame' {
            [void](Read-CatalogBytes 4)
            $obj.First = Read-CatalogString
            [void](Read-CatalogBytes 51)
        }
        'SCatalogItem' {
            $items.Add($obj)
            if ($reader.ReadUInt32()) { throw "Item lead at $offset" }
            $obj.Kind = $reader.ReadUInt32()
            $obj.First = Read-CatalogString
            $obj.Second = Read-CatalogString
            [void](Read-CatalogString)
            $reserved = Read-CatalogBytes 14
            if ($reserved -ne 0) { throw "Unexpected common bytes at $offset" }
            if ($obj.Kind -in 3,19,20,22,24) {
                if ($reader.ReadUInt32() -ne 1) { throw "Item variant at $offset" }
            }
            switch ($obj.Kind) {
                { $_ -in 1,2 } { [void](Read-CatalogBytes 2) }
                3 {
                    [void](Read-CatalogString)
                    [void](Read-CatalogBytes 32)
                    $obj.ChildCount = $reader.ReadUInt16()
                    for ($i = 0; $i -lt $obj.ChildCount; $i++) {
                        [void](Read-CatalogObject SFrame ($Depth + 1))
                    }
                }
                17 {
                    [void](Read-CatalogString)
                    [void](Read-CatalogBytes 6)
                }
                19 {
                    [void](Read-CatalogString)
                    [void](Read-CatalogBytes 19)
                    $obj.ChildCount = $reader.ReadUInt16()
                    for ($i = 0; $i -lt $obj.ChildCount; $i++) {
                        [void](Read-CatalogObject SModelFrame ($Depth + 1))
                    }
                }
                20 {
                    [void](Read-CatalogBytes 44)
                    $obj.Distances = "$($reader.ReadSingle())/$($reader.ReadSingle())"
                    $obj.ChildCount = $reader.ReadUInt16()
                    $obj.References = @(for ($i = 0; $i -lt $obj.ChildCount; $i++) { Read-CatalogString })
                    [void](Read-CatalogBytes 2)
                }
                22 {
                    [void](Read-CatalogBytes 4)
                    $obj.ChildCount = $reader.ReadUInt16()
                    for ($i = 0; $i -lt $obj.ChildCount; $i++) {
                        [void](Read-CatalogObject SFileFinder ($Depth + 1))
                    }
                    [void](Read-CatalogBytes 2)
                }
                24 {
                    $obj.ChildCount = $reader.ReadUInt16()
                    for ($i = 0; $i -lt $obj.ChildCount; $i++) {
                        [void](Read-CatalogObject STextureData ($Depth + 1))
                    }
                    $tags = $reader.ReadUInt32()
                    if ($tags -gt 1) { throw 'Unexpected texture suffix' }
                    [void](Read-CatalogBytes (6 + 16 * $tags))
                }
                default { throw "Unexpected item kind at $offset" }
            }

            $count = $reader.ReadUInt16()
            for ($i = 0; $i -lt $count; $i++) {
                $to = Read-CatalogObject SCatalogItem ($Depth + 1)
                $links.Add([pscustomobject]@{ From = $obj; To = $to; Pair = "$($obj.Kind)/$($to.Kind)" })
            }
        }
    }
    return $obj
}

try {
    [void](Read-CatalogBytes 4)
    if ($reader.ReadUInt32() -ne 2 -or $reader.ReadByte()) { throw 'Catalogue version' }
    [void](Read-CatalogString)
    [void](Read-CatalogString)
    [void](Read-CatalogString)
    if ($reader.ReadUInt16()) { throw 'Catalogue list prefix' }
    $total = $reader.ReadUInt16()
    $roots = @(for ($i = 0; $i -lt $total; $i++) { Read-CatalogObject SCatalogItem 0 })
    if ($copy.Position -ne $copy.Length) { throw "Trailing bytes at $($copy.Position)" }
    $unique = @($roots.ID | Sort-Object -Unique)
    if ($total -ne 643 -or $unique.Count -ne $total -or $items.Count -ne $total -or
        $classes.Count -ne 5 -or $create.Count -ne 1018 -or $links.Count -ne 213) {
        throw 'Catalogue root coverage mismatch'
    }
    "Catalogue bytes=$($copy.Position) roots=$total classes=$($classes.Count) objects=$($create.Count) links=$($links.Count)"
    foreach ($g in $create | Group-Object Class) { "$($g.Name) id=$($classes[$g.Name]) entries=$($g.Count)" }
    foreach ($g in $items | Group-Object Kind) { "Kind $($g.Name) entries=$($g.Count)" }
    foreach ($g in $links | Group-Object Pair) { "Link $($g.Name) count=$($g.Count)" }
    foreach ($kind in 2,20) {
        $hits = @($items | Where-Object { $_.Kind -eq $kind -and $wave.ContainsKey($_.Second) })
        "WAVE stem kind=$kind hits=$($hits.Count) unique=$(@($hits.Second | Sort-Object -Unique).Count)"
    }
    foreach ($link in $links | Where-Object { $_.From.Kind -eq 20 }) {
        $text = $link.From.References[0]
        if ($link.To.Kind -ne 2 -or $text.IndexOf($link.To.First, [StringComparison]::OrdinalIgnoreCase) -lt 0 -or
            $text.IndexOf($link.To.Second, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
            throw "Audio reference mismatch at $($link.From.Offset)"
        }
    }
    "Nested items=$(@($items | Where-Object Level -GT 0).Count)"
    "Kind 20 final float pairs=$(@($items | Where-Object Kind -EQ 20 | Group-Object Distances).Count)"
} finally {
    $reader.Dispose()
    $copy.Dispose()
}
