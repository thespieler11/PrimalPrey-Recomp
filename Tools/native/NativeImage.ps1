# Read-only PE32 facts for the private 1.0.0.1 image. Dot-source in a script scope.
# ISO-8859-1 preserves one character per byte, including NUL, for positional searches.
function Read-NativeImage([string]$ScratchImage) {
    if ([IO.Path]::GetExtension($ScratchImage) -ine '.bin') {
        throw 'Supply the private scratch .bin copy, never a live executable.'
    }
    $file = Get-Item -LiteralPath $ScratchImage -ErrorAction Stop
    if ($file.Length -gt 4MB) { throw 'Unexpected image size' }
    $raw = [IO.File]::ReadAllBytes($file.FullName)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = [BitConverter]::ToString($sha.ComputeHash($raw)).Replace('-', '') }
    finally { $sha.Dispose() }
    if ($hash -cne '4FE6AEB880F424BA67B0A06DFE65E13BC359B21D5F4B3F549CFB9642BB1B6278') {
        throw 'Expected the unmodified 1.0.0.1 scratch image'
    }

    $pe = [BitConverter]::ToInt32($raw, 60)
    $optional = $pe + 24
    $script:ImageBase = [BitConverter]::ToInt32($raw, $optional + 28)
    if ([BitConverter]::ToUInt32($raw, $pe) -ne 0x4550 -or
        [BitConverter]::ToUInt16($raw, $pe + 4) -ne 0x14C -or
        [BitConverter]::ToUInt16($raw, $optional) -ne 0x10B -or $ImageBase -ne 0x400000) {
        throw 'Expected x86 PE32 at 00400000'
    }
    $script:ImportVA = $ImageBase + [BitConverter]::ToInt32($raw, $optional + 104)
    $count = [BitConverter]::ToUInt16($raw, $pe + 6)
    $first = $optional + [BitConverter]::ToUInt16($raw, $pe + 20)
    $script:ByteEncoding = [Text.Encoding]::GetEncoding(28591)
    $script:ImageBytes = [byte[]]::new([BitConverter]::ToInt32($raw, $optional + 56))
    $script:Sections = foreach ($index in 0..($count-1)) {
        $h = $first + 40 * $index
        $rva = [BitConverter]::ToInt32($raw, $h + 12)
        $size = [BitConverter]::ToInt32($raw, $h + 16)
        $start = [BitConverter]::ToInt32($raw, $h + 20)
        [Buffer]::BlockCopy($raw, $start, $ImageBytes, $rva, $size)
        $n = [Math]::Min($size, [BitConverter]::ToInt32($raw, $h + 8))
        [pscustomobject]@{
            Name = $ByteEncoding.GetString($raw, $h, 8).TrimEnd([char]0)
            Start = $ImageBase + $rva
            End = $ImageBase + $rva + $n
            Code = [bool]([BitConverter]::ToUInt32($raw, $h + 36) -band 0x20000000)
            Text = $ByteEncoding.GetString($raw, $start, $n)
        }
    }
    $script:ImageText = $ByteEncoding.GetString($ImageBytes)
}

function Read-ImageWord([int]$VA) {
    [BitConverter]::ToUInt32($ImageBytes, $VA - $ImageBase)
}

function Read-ImageString([int]$VA) {
    $start = $VA - $ImageBase
    $end = $ImageText.IndexOf([char]0, $start)
    if ($end -lt 0 -or $end - $start -gt 1024) { throw 'Invalid symbol length' }
    $ImageText.Substring($start, $end - $start)
}

function Format-ImageVA([int]$VA) {
    if ($VA) { '{0:X8}' -f $VA } else { '' }
}

function Get-WordPattern([int]$Value) {
    [regex]::Escape($ByteEncoding.GetString([BitConverter]::GetBytes($Value)))
}

function Get-NativeImports {
    for ($d = $ImportVA; (Read-ImageWord ($d + 12)); $d += 20) {
        $dll = Read-ImageString ($ImageBase + (Read-ImageWord ($d + 12)))
        $iat = $ImageBase + (Read-ImageWord ($d + 16))
        $lookup = $ImageBase + (Read-ImageWord $d)
        if ($lookup -eq $ImageBase) { $lookup = $iat }
        for ($offset = 0; $entry = Read-ImageWord ($lookup + $offset); $offset += 4) {
            if ($entry -gt [int]::MaxValue) { continue } # Ordinals have no local names.
            [pscustomobject]@{
                Library = $dll
                Name = Read-ImageString ($ImageBase + $entry + 2)
                VA = $iat + $offset
            }
        }
    }
}

function Write-NativeMap([string]$Name, [string[]]$Lines, [switch]$Check) {
    $path = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "../../Docs/native/$Name"))
    $text = ($Lines -join [char]10) + [char]10
    if ($Check) {
        if ([IO.File]::ReadAllText($path).Replace(([string][char]13 + [char]10), [string][char]10) -cne $text) {
            throw "Stale map: $Name"
        }
    } else {
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
        [IO.File]::WriteAllText($path, $text, [Text.UTF8Encoding]::new($false))
    }
}
