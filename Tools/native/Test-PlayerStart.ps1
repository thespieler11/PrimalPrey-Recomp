# Operand checks only. No attempt to run the original or read a live map.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ScratchImage)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/NativeImage.ps1"
Read-NativeImage $ScratchImage

function Confirm-Field([int]$VA, [int]$Expected) {
    if ($ImageBytes[$VA-$ImageBase] -ne $Expected) { throw "Field mismatch $(Format-ImageVA $VA)" }
}
function Confirm-Operand([int]$VA, [int]$Expected) {
    if ((Read-ImageWord $VA) -ne $Expected) { throw "Operand mismatch $(Format-ImageVA $VA)" }
}
function Confirm-Target([int]$Site, [int]$Target) {
    Confirm-Field $Site 0xE8
    if ($Site+5+[BitConverter]::ToInt32($ImageBytes,$Site-$ImageBase+1) -ne $Target) {
        throw "Call mismatch $(Format-ImageVA $Site)"
    }
}

# Type 5. Compare stack destinations against the outgoing record after a
# 0x30-byte stack adjustment. The two array append calls use the same helper.
Confirm-Operand 0x534914 0x531C14
Confirm-Field 0x531E97 0x30
Confirm-Target 0x531F39 0x514250
Confirm-Target 0x4F3D1D 0x514330
Confirm-Target 0x4F3D85 0x514250
Confirm-Operand 0x4F3D81 0xF8
$stores = @(0x531CC7,0x531CF0,0x531D19,0x531D42,0x531D6B,0x531D94)
$fields = @(4,12,8,16,20,24)
for ($i=0; $i -lt $stores.Count; $i++) {
    $f = $fields[$i]
    $index = $f/4 - 1
    Confirm-Field $stores[$i] 0x89
    Confirm-Operand ($stores[$i]+3) (0xAC+$f)
    $outgoing = 0x531EBC + 10*$index
    Confirm-Field $outgoing 0x8B
    Confirm-Operand ($outgoing+3) (0xDC+$f)
    Confirm-Field ($outgoing+7) 0x89
    Confirm-Field ($outgoing+9) $f
    # The parser's copy loop transfers each of these six words at the same offset.
    $pair = 0x4F3D35 + 6*$index
    Confirm-Field $pair 0x8B
    Confirm-Field ($pair+2) $f
    Confirm-Field ($pair+3) 0x89
    Confirm-Field ($pair+5) $f
}

# SD3D6Parser actor count and indexed accessor. The stride is 3 * 16.
Confirm-Operand (0x5C4AE4+0x144) 0x4DF710
Confirm-Operand (0x5C4AE4+0x148) 0x4DF720
Confirm-Operand 0x4DF713 0x100
Confirm-Operand 0x4DF743 0xFC
Confirm-Field 0x4DF749 0x40
Confirm-Field 0x4DF74C 4
Confirm-Target 0x47AFE5 0x478E06
Confirm-Operand 0x478E5C 0x144
Confirm-Operand 0x478E9C 0x148
Confirm-Field 0x478EB6 0x68
Confirm-Operand 0x478EB7 0x5F5CB0
if ((Read-ImageString 0x5F5CB0) -cne 'PlayerStart') { throw 'Unexpected actor label' }
Confirm-Target 0x478EBE 0x573EC0
$imports = Get-NativeImports
Confirm-Operand 0x573EE3 ($imports | Where-Object Name -CEQ strstr).VA
Confirm-Field 0x478ECD 0x1C
Confirm-Target 0x478EE6 0x4791A0
Confirm-Operand 0x4791F1 0x5C2928

# The vector setter at 00408BF0 copies three 32-bit arguments to offsets
# 0/4/8. At the first call, the middle value is an immediate zero.
foreach ($site in 0x478F20,0x478F3F) { Confirm-Target $site 0x408BF0 }
Confirm-Field 0x408C03 8
Confirm-Field 0x408C0B 12
Confirm-Field 0x408C0E 4
Confirm-Field 0x408C14 16
Confirm-Field 0x408C17 8
Confirm-Field 0x478F0F 0x0C
Confirm-Field 0x478F18 4
Confirm-Field 0x478F1F 4
foreach ($push in 0x478F11,0x478F25,0x478F37) {
    Confirm-Field $push 0x6A
    Confirm-Field ($push+1) 0
}
Confirm-Field 0x478F2C 0x14
Confirm-Operand 0x478F2F 0x5C2920
$factor = [BitConverter]::ToSingle($ImageBytes,0x5C2920-$ImageBase)
if ($factor -ne [float](180/[Math]::PI)) { throw 'Unexpected angular conversion' }
Confirm-Field 0x478F3E 0x10
Confirm-Target 0x478F4B 0x479310

# Selection has a rand fallback. Check the destination getters separately
# from the vector assignment so a caller's later height policy stays open.
Confirm-Target 0x472C81 0x478F8D
Confirm-Operand 0x478FEC ($imports | Where-Object Name -CEQ rand).VA
Confirm-Target 0x47902D 0x408E10
Confirm-Target 0x479043 0x4168E0
Confirm-Field 0x408E23 0x28
Confirm-Field 0x4168F3 0x4C
Confirm-Field 0x479028 4
Confirm-Field 0x47903E 0x10
foreach ($site in 0x479034,0x47904A) { Confirm-Target $site 0x408C60 }
'PlayerStart: six type-5 transfers, two vectors, literal zero Y, angle factor and two destination offsets matched.'
