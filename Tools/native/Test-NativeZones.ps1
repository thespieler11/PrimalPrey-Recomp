# Verify the sequential SMAP grammar and compare two PlayerStart axis interpretations.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive, [Parameter(Mandatory)][string]$Manifest,
      [Parameter(Mandatory)][string]$ScratchImage)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage
& "$PSScriptRoot/Test-PlayerStart.ps1" -ScratchImage $ScratchImage
$dispatch = @{
    5 = 0x531C14; 7 = 0x531F64; 10 = 0x5322CF; 12 = 0x532678; 13 = 0x5327A8; 15 = 0x532C56
    16 = 0x532CF7; 18 = 0x53310B; 20 = 0x533220; 21 = 0x5335D3; 22 = 0x5337CD; 23 = 0x533AE3
}
foreach ($type in $dispatch.Keys) {
    if ((Read-ImageWord (0x534904 + 4 * ($type - 1))) -ne $dispatch[$type]) { throw 'SMAP dispatch changed' }
}
foreach ($store in @(@(0x531CC7,0xB0), @(0x531CF0,0xB8), @(0x531D19,0xB4))) {
    $pos = $store[0] - $ImageBase
    if ($ImageBytes[$pos] -ne 0x89 -or $ImageBytes[$pos+1] -ne 0x8C -or $ImageBytes[$pos+2] -ne 0x24 -or
        [BitConverter]::ToUInt32($ImageBytes, $pos+3) -ne $store[1]) { throw 'Type 5 field destination changed' }
}

function Read-MapU16([int]$At) { [BitConverter]::ToUInt16($mapBytes, $At) }
function Read-MapU32([int]$At) { [BitConverter]::ToUInt32($mapBytes, $At) }
function Read-MapFloat([int]$At) { [double][BitConverter]::ToSingle($mapBytes, $At) }

function Find-MapSurface([double]$X, [double]$Y, [double]$Z) {
    $cx = [int][Math]::Floor($X / $step)
    $cz = [int][Math]::Floor($Z / $step)
    if ($cx -lt 0 -or $cx -ge $width -or $cz -lt 0 -or $cz -ge $height) { throw 'Spawn outside map' }
    $list = $cells[$cz * $width + $cx]
    $count = Read-MapU16 $list
    for ($i = 0; $i -lt $count; $i++) {
        $id = Read-MapU32 ($list + 2 + 4*$i)
        $face = $faces[$id]
        $ax,$ay,$az,$bx,$by,$bz,$cx2,$cy,$cz2 = foreach ($corner in 0..2) {
            $vertex = Read-MapU32 ($face + 6 + 7*$corner)
            if ($vertex -ge $vertexCount) { throw 'Unknown spawn vertex' }
            $at = $vertexStart + 24*$vertex
            foreach ($offset in 0,4,8) { Read-MapFloat ($at + $offset) }
        }
        $det = ($bx-$ax)*($cz2-$az) - ($cx2-$ax)*($bz-$az)
        if ([Math]::Abs($det) -lt 1e-12) { continue }
        $u = (($X-$ax)*($cz2-$az) - ($Z-$az)*($cx2-$ax)) / $det
        $v = (($Z-$az)*($bx-$ax) - ($X-$ax)*($bz-$az)) / $det
        if ($u -lt -1e-9 -or $v -lt -1e-9 -or $u+$v -gt 1.000000001) { continue }
        $heightY = $ay + $u*($by-$ay) + $v*($cy-$ay)
        [pscustomobject]@{ Cell = "$cx,$cz"; Face = $id; Code = $mapBytes[$face+1]; Gap = $Y-$heightY }
    }
}

function Test-MapData([string]$Name, [byte[]]$MapBytes) {
    if ([Text.Encoding]::ASCII.GetString($MapBytes,0,4) -cne 'SMAP' -or (Read-MapU16 4) -ne 0x202) {
        throw 'SMAP version'
    }
    $width = Read-MapU32 6
    $height = Read-MapU32 10
    $step = Read-MapFloat 14
    if (!$width -or !$height -or $width*$height -gt 4096 -or $step -le 0 -or
        (Read-MapFloat 18) -or (Read-MapFloat 22) -or (Read-MapFloat 26)) { throw 'SMAP grid' }
    $p = 48
    $tags = Read-MapU32 44
    for ($i = 0; $i -lt $tags; $i++) { $p += 4 + (Read-MapU16 $p) + (Read-MapU16 ($p+2)) }

    $sections = @()
    foreach ($type in 5,7,10,12,13,15,16,18,20,21,22,23) {
        if ((Read-MapU16 $p) -ne $type) { throw "Expected section $type at $p" }
        $sections += "$type@$p"
        $length = Read-MapU32 ($p+2)
        $p += 6
        $end = $p + $length
        switch ($type) {
            5 {
                $actors = Read-MapU32 $p
                $p += 4
                $end += 4
                if ($actors -ne 28 -or (Read-MapU16 $p) -ne 11 -or
                    [Text.Encoding]::ASCII.GetString($MapBytes,$p+2,11) -cne 'PlayerStart') { throw 'Spawn record' }
                $first = $p + 13
                $starts = 0
                for ($i = 0; $i -lt $actors; $i++) {
                    $len = Read-MapU16 $p
                    $label = [Text.Encoding]::ASCII.GetString($MapBytes,$p+2,$len)
                    if ($label.Contains('PlayerStart')) { $starts++ }
                    $p += 2 + $len
                    foreach ($off in 12,16,20) {
                        $value = Read-MapFloat ($p+$off)
                        if ([double]::IsNaN($value) -or [Math]::Abs($value) -ge 1e8) { throw 'Type 5 numeric field' }
                    }
                    $p += 53
                }
                if ($starts -ne 1 -or !(Read-MapFloat ($first+8)) -or (Read-MapFloat ($first+16)) -or
                    !(Read-MapFloat ($first+20))) { throw 'PlayerStart fields or count changed' }
            }
            7 {
                $n = Read-MapU32 $p
                $p += 4
                $end += 11*$n
                for ($i = 0; $i -lt $n; $i++) { $p += 46 + (Read-MapU16 ($p+4)) }
            }
            10 {
                $areas = Read-MapU32 $p
                $p += 4
                for ($i = 0; $i -lt $areas; $i++) {
                    $p += 2 + (Read-MapU16 $p)
                    $n = Read-MapU16 $p
                    $p += 2
                    for ($j = 0; $j -lt $n; $j++) { $p += 4 + (Read-MapU16 $p) + (Read-MapU16 ($p+2)) }
                    $p += 10 + 8*(Read-MapU16 ($p+8))
                }
            }
            12 {
                $choices = 0
                for ($table = 0; $table -lt 2; $table++) {
                    $n = Read-MapU32 $p
                    $choices += $n
                    $p += 4
                    for ($i = 0; $i -lt $n; $i++) { $p += 2 + (Read-MapU16 $p) }
                }
            }
            13 {
                $placements = Read-MapU32 $p
                $p += 4
                for ($i = 0; $i -lt $placements; $i++) {
                    for ($k = 0; $k -lt 10; $k++) {
                        if ((Read-MapU16 ($p+17+2*$k)) -ge $choices) { throw 'Unknown placement choice' }
                    }
                    $p += 97 + 8*(Read-MapU16 ($p+95))
                }
            }
            15 {
                $textures = Read-MapU16 $p
                $p += 2
                $end -= 2
                for ($i = 0; $i -lt $textures; $i++) { $p += 2 + (Read-MapU16 $p) }
            }
            16 {
                $vertexCount = Read-MapU32 $p
                $vertexStart = $p + 4
                $p = $vertexStart + 24*$vertexCount
            }
            18 {
                if ((Read-MapU32 $p) -ne $width*$height) { throw 'Grid list count' }
                $p += 4
                $cells = [int[]]::new($width*$height)
                $links = 0
                for ($x = 0; $x -lt $width; $x++) {
                    for ($z = 0; $z -lt $height; $z++) {
                        $cells[$z*$width+$x] = $p
                        $count = [BitConverter]::ToUInt16($MapBytes,$p)
                        $links += $count
                        $p += 2 + 4*$count
                    }
                }
            }
            { $_ -in 20,21 } { $p = $end } # Bounded opaque records.
            22 {
                if ($length -or (Read-MapU32 $p)) { throw 'Nonempty type 22' }
                $end += 4
                $p += 4
            }
            23 {
                $faceCount = Read-MapU32 $p
                $p += 4
                $faces = [int[]]::new($faceCount)
                $layers = 0
                for ($i = 0; $i -lt $faceCount; $i++) {
                    if ([BitConverter]::ToUInt32($MapBytes,$p+2) -ne 3) { throw 'Expected triangles' }
                    $faces[$i] = $p
                    $count = $MapBytes[$p+27]
                    $layers += $count
                    $p += 28 + 29*$count
                }
                $end -= 2*$layers
            }
        }
        if ($p -ne $end) { throw "Section $type ends at $p instead of $end" }
    }
    if ($p+1 -ne $MapBytes.Length -or $MapBytes[$p] -ne 2) { throw 'Unexpected map trailer' }
    $x0,$x1,$x2 = foreach ($off in 0,4,8) { Read-MapFloat ($first+$off) }
    $stored = @(Find-MapSurface $x0 $x1 $x2)
    $xyz = @(Find-MapSurface $x0 $x2 $x1)
    if ($xyz.Count -ne 1 -or $xyz[0].Code -ne 7 -or !$stored.Count) { throw 'Review surface intersections' }
    $other = ($stored | Measure-Object Gap -Minimum).Minimum
    $face = $faces[$xyz[0].Face]
    $ids = @(0..2 | ForEach-Object { Read-MapU32 ($face + 6 + 7*$_) })
    $neighbors = @(for ($edge = 0; $edge -lt 3; $edge++) {
        $left = $vertexStart + 24*$ids[$edge]
        $right = $vertexStart + 24*$ids[(($edge + 1) % 3)]
        $mx,$my,$mz = foreach ($off in 0,4,8) {
            ((Read-MapFloat ($left+$off)) + (Read-MapFloat ($right+$off))) / 2
        }
        $hits = @(Find-MapSurface $mx $my $mz | Where-Object { $_.Code -eq 7 -and [Math]::Abs($_.Gap) -lt 1e-7 })
        if ($hits.Count -ne 2 -or $xyz[0].Face -notin $hits.Face) { throw 'Discontinuous spawn edge' }
        $next = ($hits | Where-Object Face -NE $xyz[0].Face).Face
        $shared = @(0..2 | ForEach-Object { Read-MapU32 ($faces[$next] + 6 + 7*$_) } | Where-Object { $_ -in $ids })
        if ($shared.Count -ne 2) { throw 'Neighbor does not share two vertices' }
        $next
    })
    if (@($neighbors | Sort-Object -Unique).Count -ne 3) { throw 'Repeated neighbor' }
    "$Name bytes=$($p+1) vertices=$vertexCount links=$links faces=$faceCount layers=$layers"
    "PlayerStart matches=$starts actorY=nonzero parserField14=zero parserField18=nonzero"
    $sections -join ' '
    'cell={0} face={1} Y gap={2:F6} raw-order nearest gap={3:F6}' -f $xyz[0].Cell,$xyz[0].Face,$xyz[0].Gap,$other
    "Shared edge neighbors $($neighbors -join ',')"
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$hashes = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
$zip = [IO.Compression.ZipFile]::OpenRead((Get-Item -LiteralPath $Archive).FullName)
try {
    $maps = @($zip.Entries | Where-Object Name -like '*.zon')
    if ($maps.Count -ne 3) { throw 'Map inventory changed' }
    foreach ($entry in $maps) {
        if ($entry.Length -gt 6MB) { throw 'Unexpected map size' }
        $stream = $entry.Open()
        $memory = [IO.MemoryStream]::new()
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            $stream.CopyTo($memory)
            $payload = $memory.ToArray()
            $hash = [BitConverter]::ToString($sha.ComputeHash($payload)).Replace('-', '')
            if ($hash -cne $hashes.($entry.FullName)) { throw 'Map hash mismatch' }
            Test-MapData $entry.Name $payload
        } finally {
            $sha.Dispose()
            $memory.Dispose()
            $stream.Dispose()
        }
    }
} finally { $zip.Dispose() }
